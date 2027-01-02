// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "jvp.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/stream_constructs.h"
#include "camel/runtime/terminal_readers.h"
#include "reinterp_walk.h"

#include "camel/graph/graph_view.h"

#include "camel/runtime/node_operator_view.h"
#include "lift.h"
#include "loop_pairs.h"
#include "node_order.h"
#include "operand_direction.h"

#include "camel/core/operator.h"
#include "first_with_as_param_operator.h"
#include "law_readings.h"
#include "lifted_operator.h"
#include "named_refusals.h"
#include "refusal_readings.h"
#include "rule_expand.h"
#include "rule_types.h"
#include "split_internal.h"
#include "tail_loop.h"
#include "transpose_operator.h"

#include "camel/core/derivative.h"
#include "camel/core/forward.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/resolver.h"

#include "camel/runtime/draft.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/type.h"

#include "camel/core/operator_names.h"
#include "camel/runtime/env_table.h"
#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::StreamType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

namespace {

/// The construct a jvp lift refuses when a capture of the closure it lifts is itself a lifted
/// closure (`RefusalCause::Callee`). The site that writes it and the nesting that carries the
/// refusal up (`carryNestedRefusal`) name it from here, so the carried stop still knows which
/// refusal it is when the lift borrows the place of the node that handed the function in.
constexpr std::string_view kLiftedClosureCaptureConstruct =
    "a capture whose value is itself a lifted closure";

/// One ordinary operand and nothing else, for running a primal operator kernel on the code a
/// lift reads at construction (`first_with_as_param`): the kernel takes that function as its one
/// ordinary argument and no `with` argument.
class SplitOneOperandView final : public ArgsView {
  public:
    SplitOneOperandView(slot_t operand, camel::core::type::Type *operandType)
        : operand_(operand), type_(operandType) {
        setResultType(operandType);
    }
    size_t size() const override { return 1; }
    slot_t slot(size_t index) const override { return operand_; }
    void setSlot(size_t index, slot_t value) override { operand_ = value; }
    camel::core::type::TypeCode code(size_t index) const override {
        return type_ != nullptr ? type_->code() : camel::core::type::TypeCode::Function;
    }
    camel::core::type::Type *type(size_t index) const override { return type_; }

  private:
    slot_t operand_;
    camel::core::type::Type *type_;
};

/// Specializes the calls of `function` that pass a known function value, and lifts the copy it
/// made (`buildJvpGraph` for the top-level function, `liftedCalleeFor` for a callee's body whose
/// own known calls must be bound before the lift reads them). Defined after `liftGraph`.
std::optional<JvpGraph> specializeKnownFunctionCallsBeforeLift(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family, bool movingCaptures,
    uint32_t movingWith, const std::function<JvpGraph(const ::Function *)> &liftPrepared);

/// A run of node ids as a list the walk can keep: the frozen graph hands out spans, and the lists
/// this walk builds are appended to (the lifted copies of a node's inputs, a fill's members).
inline std::vector<gc_node_ref_t> idListOf(std::span<const gc_node_ref_t> ids) {
    return std::vector<gc_node_ref_t>(ids.begin(), ids.end());
}

/// The record of node `ref`, nullptr when the graph has no node there or the place is a tombstone.
/// A walk that reads a graph skips a dead place exactly as it skips a place the graph never had.
inline const rt::GCNode *nodeOf(const camel::runtime::GCGraph &graph, gc_node_ref_t ref) {
    const rt::GCNode *node = graph.node(ref);
    return node != nullptr && node->kind != rt::GCNodeKind::Dead ? node : nullptr;
}

/// The payload of node `ref` read as `Body`, nullptr when it has none.
///
/// `nodeBodyAs` asserts that the node carries a payload, and this walk asks a node of any kind; the
/// guard is here because the kinds it meets are the graph's (a DATA node has bytes only when it is
/// a constant, and a PORT has none at all).
template <typename Body>
const Body *nodeBodyOrNull(const camel::runtime::GCGraph &graph, gc_node_ref_t ref) {
    const rt::GCNode *node = graph.node(ref);
    return node != nullptr && node->hasPayload() ? graph.nodeBodyAs<Body>(ref) : nullptr;
}

/// Whether a value of this type holds a direction in its parts while having no tangent space of
/// its own: a `hasPartialTangent` aggregate (a weight beside a counter), or an array whose
/// elements are such values. An array is not an aggregate (`derivative.cpp#isAggregate` is the
/// tuple and the struct) and its tangent is its element's, so the answer for an array is the
/// element's answer, all the way down.
bool carriesAPartialTangent(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (camel::core::hasPartialTangent(type)) {
        return true;
    }
    return type->code() == camel::core::type::TypeCode::Array &&
           carriesAPartialTangent(
               static_cast<const camel::core::type::ArrayType *>(type)->elemType());
}

/// The type of the lifted *pair* of a value: `(v, dv)`, written at the value's own type, because
/// the tangent of a value is a value of its own type wherever `tangentSpaceOf` answers `Self`. Null
/// when the value has no pair this transform can write.
///
/// The question is `tangentSpaceOf`'s (design principles 12.1: what a value's tangent is belongs to
/// its type), and the answer is the value's own type -- so `jvp` of an `f32` function is pairs of
/// `f32`, not of `float`. One member of the floating family written down as if it were the family
/// is the mistake this avoids: the rule instance comes out as `mul_tangent<float>` around `f32`
/// values and the pass gives up on the edge. A second question -- *is the value a floating
/// scalar* -- is that mistake in another form: a tuple and an array of floats are `Self` too, so
/// asking it keeps a loop whose state is an aggregate from being lifted at all (`skip=body`), a
/// value the language takes and the derivative of which `tangentSpaceOf` has already named. So one
/// question is asked here, and what a *reader* of a pair can do with an aggregate pair is the
/// reader's question, asked where the pair is read -- not a second gate at the door.
///
/// A value that has no tangent space of its own and a gradient of its own type all the same
/// (`hasPartialTangent`) has a pair too: its gradient keeps every member in its own place and a
/// discrete member's is the zero of its own type, so the pair is `(value, gradient)` and the two
/// halves are the same type. That is the answer the lifted signature already declares
/// (`liftedShapeOf`, which asks `gradientTypeOf`), the answer `split` gives a parameter's tangent
/// slot, and the answer `transpose` keeps a cotangent in
/// (`transpose/walkmachinery.cpp#aggregateCotangentTypeOf`); this is the walk asking the same
/// question. An array of such values pairs with an array of its own type, for the same reason a
/// number's tangent is a number: a tangent has the shape of the value it differentiates. A bare
/// discrete value -- an `int`, a `bool` -- still has none, and neither has an array of them: it
/// holds no member that moves.
camel::core::type::TupleType *pairTypeOf(camel::core::type::Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(type);
    if (space.kind != camel::core::TangentSpaceKind::Self || space.space != type) {
        if (!carriesAPartialTangent(type)) {
            return nullptr;
        }
        camel::core::type::Type *const gradient = camel::core::gradientTypeOf(type);
        if (gradient == nullptr) {
            return nullptr;
        }
        return camel::core::type::TupleType::create(
            std::vector<camel::core::type::Type *>{type, gradient});
    }
    return camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{type, type});
}

/// How the lift carries a value of `type` through a body, asked of a type and of nothing else.
///   * `Pair`: the value has a tangent space of its own (`pairTypeOf`), or it is an aggregate whose
///     members all have one -- the lift is the pair `(value, tangent)` of the whole
///     (`liftedShapeOf`).
///   * `Members`: an aggregate of which some members have a tangent space and some have none (a
///     counter beside a sum, an integer array beside a weight). It has no tangent as a whole and a
///     tangent all the same (`hasPartialTangent`): the lift is the tuple of its members' lifts, a
///     pair for each member that has one and the value itself for the others, and the answer of a
///     function is the pair of the whole again, written from the members at the exit.
///   * `Plain`: no member has a tangent space; the value is carried as it is.
/// Every place that writes or reads a lifted aggregate asks this one function.
enum class Carriage { Plain, Pair, Members };

Carriage carriageOf(camel::core::type::Type *type) {
    using camel::core::type::TypeCode;
    if (type == nullptr) {
        return Carriage::Plain;
    }
    if (carriesAPartialTangent(type)) {
        // A value whose members move while the value itself has no tangent space of its own is
        // carried member by member -- that is what a loop hands around and what a fill writes --
        // and an array of one is carried that way element by element. That it also has a pair at
        // the boundary (`pairTypeOf` answers its gradient of its own type too) is the boundary's
        // answer: nothing inside the graph writes that pair, so nothing inside may read it.
        return Carriage::Members;
    }
    if (pairTypeOf(type) != nullptr) {
        return Carriage::Pair;
    }
    if (type->code() != TypeCode::Tuple && type->code() != TypeCode::Struct) {
        return Carriage::Plain;
    }
    const size_t count = camel::core::aggregateSize(type);
    size_t paired      = 0;
    for (size_t j = 0; j < count; ++j) {
        if (pairTypeOf(camel::core::aggregateElement(type, j)) != nullptr) {
            ++paired;
        }
    }
    if (paired == 0) {
        return Carriage::Plain;
    }
    return paired == count ? Carriage::Pair : Carriage::Members;
}


/// The empty tuple `()`, which is the tangent space of a parameter that has none
/// (`Tangent<int> = ()`, `stdlib/types.cml`). It is **the** empty tuple type and not a second one:
/// `TupleType::create()` (`src/kernel/core/type/composite/tuple.cpp#TupleType::create`) is the
/// zero-argument form of the interning constructor, so every place that writes `()` -- this one,
/// `split`'s empty closure, `vmap`, `typecall` -- gets the same object back. A helper rather than a
/// bare call so that the reason a signature has an empty slot at all is written where the slot is
/// made.
camel::core::type::Type *emptyTupleType() { return camel::core::type::TupleType::create(); }

/// Whether the tangent the lift is about to hand a rule is a **structurally** zero one: the zero
/// the lift itself wrote for a value that cannot move (`zeroMade`), or the constant zero of the
/// tangent's own space, written in this graph -- `d(float(n))` for a constant `int` `n` is `0.0`, a
/// literal of that law, so an exponent spelled `2` rather than `2.0` has a zero tangent too.
///
/// **Which types have such a constant is the tangent space's answer** (`zeroTangentConstantOf`,
/// `camel/core/derivative.h`), not a list written here: a tangent space states its zero as a
/// constant when the zero is one value -- every float width the registry knows, `f64` and `f32` as
/// well as `bf16` and `f16` -- and as an operator when it is made from a value (an array's
/// `:tangent/zeros_arr`, which is a zero `zeroMade` holds and this function does not have to
/// recognise by value). Naming only the widths that happened to be written down here is what made
/// this question half a question: a `bf16` or `f16` constant's zero is the same fact as a `float`
/// one's, and it fell through to `false` (design principles 12.1: the tangent space is settled type
/// by type, so a type the registry answers for is not this transform's to re-list).
///
/// A value a *program* computed is not one, even when it happens to be `0.0`. The distinction is
/// what "structural" means: a structural zero is known before anything runs, because a
/// constant has no tangent, and that is what lets the rule expansion drop the term it multiplies
/// (`rule_expand.cpp#expandRuleRightSide`) instead of computing it and multiplying by zero.
bool isStructuralZeroTangent(
    const camel::graph::GraphView &draft, const std::unordered_set<gc_node_ref_t> &zeroMade,
    gc_node_ref_t ref) {
    if (ref == rt::kInvalidNodeRef) {
        return false;
    }
    if (zeroMade.count(ref) != 0) {
        return true;
    }
    // The reading is the face's: a DATA node of a constant, `constantOf` answering the word the
    // graph keeps for it -- the same `staticSlots[-dataIndex]` this asked for before, with the
    // indexing (`dataIndex`, the static area) left to the adapter that stores it.
    const camel::core::type::Type *type = draft.typeOf(ref);
    if (draft.kindOf(ref) != camel::graph::NodeKind::Data || type == nullptr) {
        return false;
    }
    const std::optional<slot_t> zero =
        camel::core::zeroTangentConstantOf(const_cast<camel::core::type::Type *>(type));
    if (!zero.has_value()) {
        return false;
    }
    const std::optional<slot_t> constant = draft.constantOf(ref);
    if (!constant.has_value()) {
        return false;
    }
    // The constant *is* the zero its space registers, bit for bit: `-0.0` is a different constant
    // from the `0.0` the registry states, and nothing in this transform writes one (a lift writes
    // `zeroTangentConstantOf`, a law writes its own literal).
    return *constant == *zero;
}

/// The tangent of one primitive: the rule `stdlib/rulesets/jvp.cml` files for its operator, applied
/// to the operands' values and their tangents.
///
/// The rule is read from the family's index every time it is asked for (camel/core/forward.h):
/// remove `jvp_div` from the ruleset and the next question has no answer, which is what a transform
/// must see. There is no table here -- a second writing of the four laws in C++ was the thing this
/// kernel started with and the thing that had to go, because two tables that can disagree is worse
/// than one that is missing.
///
/// A rule is a rewrite, and its right side is a function of the tangents. `reinterp` applies it
/// *at the match site*: the one lambda layer is expanded here, so what stands where the operator
/// stood is a direct call to the named rule function -- `mul_tangent(x, w, dx, dw)`, with the
/// operands the rule captured as the first ports and the tangents after them. The alternative --
/// calling the right side and calling what it answers -- is what a rule rewritten as a *runtime*
/// call produces: a closure-valued node and a call that answers with a closure, neither of which
/// belongs in a graph the transform builds at compile time.
///
/// Whether a tangent is **structurally** zero -- the other question a lift asks before it chooses a
/// rule -- is `isStructuralZeroTangent` above: the rule expansion is handed that answer, and a term
/// whose tangent has a structural zero is omitted there rather than computed and multiplied by
/// zero.

gc_node_ref_t buildRuleTangent(
    camel::core::context::Context &context, camel::runtime::GraphDraftGroup &group,
    camel::runtime::GraphTransaction &transaction, const camel::core::RuleFamily &family,
    std::string_view uri, const std::vector<gc_node_ref_t> &values,
    const std::vector<gc_node_ref_t> &tangents, camel::core::type::Type *elementType,
    const std::vector<camel::core::type::Type *> &portTypes, size_t dataOperandCount,
    std::string &ruleName, std::string &why,
    const std::unordered_set<gc_node_ref_t> *structurallyZero = nullptr,
    std::vector<std::string> *omitted                         = nullptr,
    const std::vector<std::optional<slot_t>> *portValues      = nullptr,
    HelperVariantCache *variants                              = nullptr) {
    // The candidates, in the order the family filed them. A key can hold several rules -- one
    // spelling names several operators (`float(x: float)` and `float(x: int)` are both `float` at
    // one operand) -- and the type decides: the instance is asked for at the type the *operand* is
    // made of (`rule_types.h` answers that question for both transforms; writing
    // `Type::Float64()` here was the review's P1-9), and a rule whose condition does not hold there
    // is skipped rather than applied. The last refusal is reported, so a caller that tried
    // everything says the closest thing to why.
    // The question carries the node's own operand count (`dataOperandCount`): an operator can spell
    // one key at one count and another key at another (`:op/idx_arr` is `index_into(x, i)` at two
    // operands and `index_into_axis(x, i, at)` at three), and the count is what tells the two
    // apart. It is the node's data operands, not the law's ports: a law may take more ports than
    // the node has operands (the extents a transpose law is handed), and those extra ports are not
    // operands.
    const auto candidates = family.rulesOf(std::string(uri), dataOperandCount);
    if (candidates.empty()) {
        const auto match = family.ruleOf(std::string(uri), dataOperandCount);
        if (!match.has_value()) {
            why = "the operator has no forward rule bound at all";
        } else if (match->status == camel::core::RuleLookup::NoSuchFamily) {
            why = std::format("no ruleset module is loaded (import {})", family.name());
        } else {
            why = "the ruleset holds no rule for this operator and operand count";
        }
        return rt::kInvalidNodeRef;
    }
    // Which of the key's laws answers these operands is one question, asked in one place
    // (`rule_expand.cpp#chooseRuleAmong`); `jvp` is one of the three families that ask it, and the
    // words a refusal is written with are the only part that is this family's own.
    const RuleChoice choice = chooseRuleAmong(
        context,
        group.program(),
        candidates,
        std::vector<camel::core::type::Type *>{elementType},
        portTypes,
        dataOperandCount,
        RuleChoiceWords{"rule", "arguments"},
        nullptr,
        portValues);
    if (!choice.found()) {
        why = choice.why;
        return rt::kInvalidNodeRef;
    }
    ruleName = choice.rule.name;
    return expandRuleRightSide(
        group,
        transaction,
        *choice.instance,
        [&values](size_t slot) {
            return slot < values.size() ? values[slot] : rt::kInvalidNodeRef;
        },
        tangents,
        why,
        kWholeAnswer,
        structurallyZero,
        omitted,
        nullptr,
        variants);
}

} // namespace

// The signature law and the `Lift<T>` readings live in `lift_shape.cpp`, which includes no compiler
// header: `foldLoopOf` reaches them through `split.cpp`, and `onnx` links that chain in a static
// closure without `jvp.cpp`.

namespace {

/// The one field walk the two questions below ask, with a predicate for the leaf: a type is
/// asked the predicate once and its members once. A recursive type names itself in its own
/// field types (`type List = enum { Nil, Cons(int, List) }`,
/// `type Node = { value: int, children: Node[] }`): a walk that followed those fields without
/// remembering the types it had visited never ended. The visited set is by type identity -- a
/// recursive field carries the interned instance it is a part of -- so the walk ends at the
/// first revisit; what it answers is over every type it reaches, and it adds no depth bound.
/// A type is a leaf when the predicate says so; otherwise its members are the tuple's or
/// struct's fields, an array's element type, and a complete enum's variant field types (a
/// pending one has a hole and no fields to read yet).
template <typename Leaf>
bool holdsInType(Type *type, const Leaf &leaf, std::unordered_set<const Type *> &visited) {
    if (type == nullptr || !visited.insert(type).second) {
        return false;
    }
    if (leaf(type)) {
        return true;
    }
    switch (type->code()) {
    case camel::core::type::TypeCode::Tuple:
    case camel::core::type::TypeCode::Struct: {
        const size_t count = camel::core::aggregateSize(type);
        for (size_t i = 0; i < count; ++i) {
            if (holdsInType(camel::core::aggregateElement(type, i), leaf, visited)) {
                return true;
            }
        }
        return false;
    }
    case camel::core::type::TypeCode::Array:
        return holdsInType(static_cast<ArrayType *>(type)->elemType(), leaf, visited);
    default:
        break;
    }
    if (const auto *enumType = camel::core::type::asEnumType(type);
        enumType != nullptr && enumType->complete() && !enumType->pending()) {
        for (const camel::core::type::EnumVariant &variant : enumType->variants()) {
            for (Type *field : variant.fieldTypes) {
                if (holdsInType(field, leaf, visited)) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace

/// Whether `type` is a function or an aggregate that holds one in one of its members.
bool holdsAFunction(Type *type) {
    std::unordered_set<const Type *> visited;
    return holdsInType(
        type,
        [](Type *leaf) { return leaf->code() == camel::core::type::TypeCode::Function; },
        visited);
}

/// Whether a value of `type` holds something a direction can flow through: a type with a tangent
/// space, or a tuple, struct, array or enum (a nullable, a fallible) that holds one. A value of
/// such a type whose type has no tangent space *as a whole* is not a discrete value: copying it
/// with no tangent would drop the direction without a word.
bool holdsADifferentiable(Type *type) {
    std::unordered_set<const Type *> visited;
    return holdsInType(
        type,
        [](Type *leaf) { return camel::core::tangentSpaceOf(leaf).hasSpace(); },
        visited);
}

namespace {

/// What a lift hands on to the lifts it starts: the session the members live in, the callee graphs
/// already lifted, so that a function called twice is lifted once (key: the original graph's id),
/// and the ruleset family every question of the lift is filed in.
struct LiftState : WalkState {
    LiftState(
        const camel::core::context::context_ptr_t &contextOf,
        camel::runtime::GraphBuildSession &sessionOf, std::ostream &stream,
        const camel::core::RuleFamily &familyOf)
        : WalkState{contextOf, sessionOf, stream, {}, {}, {}, {}, familyOf} {}
    /// The stub of each function declared with `#vjp(rule)` this build lifted a call of, keyed by
    /// the original graph's id (`reverseStubOf`).
    std::unordered_map<uint32_t, camel::runtime::GraphId> reverseStubs;
    /// The programs that hold the loop forms tail-recursive functions were lifted from
    /// (`tail_loop.h`): the lift reads their graphs until it ends.
    std::vector<camel::runtime::ProgramHold> loopForms;
    /// The programs that hold the copies a callee's known function-value calls were specialized
    /// into (`specializeKnownFunctionCallsBeforeLift`): the lift reads their graphs until it ends.
    std::vector<camel::runtime::ProgramHold> calleeSpecializations;
    /// The semantic bodies of the program's `#impl` functions by the kernel they implement, read
    /// once
    /// (`implBodiesOf`): a call of such a function is one OPER of its kernel, and its derivative is
    /// the body's (design principles 8.8).
    std::unordered_map<std::string, std::vector<const camel::runtime::GCGraph *>> implByKernel;
    bool implBuilt = false;
};

/// The closure a lift makes over a **function value the body computed**: the captures are the
/// values that function closes over, which move here (the leaves of the lifted graph that computes
/// it), not the function value itself. A function place has no direction of its own
/// (`liftTangentOf` is the empty tangent): a closure that closed over the function value would hand
/// the cut an empty direction slot for a value that depends on a moving capture. With the captures
/// laid out as the values themselves, the capture table and the cut's parameter table carry every
/// direction (`liftedCaptureLayoutOf`), and the lifted code rebuilds the function value from them.
/// The description is the lifting graph's own: the closure slots (the values, then their
/// directions), the nodes of the rebuild and where the code's captures take them.
struct FlattenedClosure {
    /// The graph the rebuild's nodes stand in (the lift that made the closure).
    camel::runtime::GraphId parent = camel::runtime::kInvalidGraphId;
    /// The lifted code's capture ports, in the code's capture order.
    size_t captureCount = 0;
    /// The closure slots, in the order the lifted code's closure tuple holds them: the value slots
    /// (one per value the capture table closes over), then the direction of each. `slotValues`
    /// names the parent's node per value slot, `slotDirections` the parent's node per direction.
    std::vector<gc_node_ref_t> slotValues;
    std::vector<gc_node_ref_t> slotDirections;
    /// Per value slot: the source type it is the lift of (the port's own type when it is a lifted
    /// self, `liftedCaptureLayoutOf`), the port type the lifted code takes, and the direction's
    /// port type.
    std::vector<camel::core::type::Type *> slotSourceTypes;
    std::vector<camel::core::type::Type *> slotValueTypes;
    std::vector<camel::core::type::Type *> slotDirectionTypes;
    /// Per capture of the code: the first value slot it takes, how many it takes, and the parent
    /// node of its lifted value when that value is rebuilt from the slots (invalid when the
    /// capture is one value slot of its own).
    std::vector<size_t> captureSlot;
    std::vector<size_t> captureSlots;
    std::vector<gc_node_ref_t> captureRebuilt;
    /// The parent's nodes the rebuild reads, parents before children.
    std::vector<gc_node_ref_t> dag;
};

/// The full content of a flattened closure, as the key of its lift states it: the parent graph,
/// the capture count, the value slots and their directions, the capture slots, the captures the
/// rebuild restores and the rebuild's dag -- every item in order, not a count of them. Two lifts
/// are one graph only when this text is equal; nothing is hashed to a shorter id.
std::string flattenedClosureKeyOf(const FlattenedClosure &flatten) {
    std::string key;
    const auto append = [&key](uint64_t value) {
        key += '|';
        key += std::to_string(value);
    };
    key += "|flatten";
    append(rt::toValue(flatten.parent));
    append(flatten.captureCount);
    key += "|values";
    for (const gc_node_ref_t slot : flatten.slotValues) {
        append(static_cast<uint64_t>(slot));
    }
    key += "|directions";
    for (const gc_node_ref_t slot : flatten.slotDirections) {
        append(static_cast<uint64_t>(slot));
    }
    key += "|capture-slots";
    for (const size_t slot : flatten.captureSlot) {
        append(slot);
    }
    for (const size_t slots : flatten.captureSlots) {
        append(slots);
    }
    key += "|rebuilt";
    for (const gc_node_ref_t rebuilt : flatten.captureRebuilt) {
        append(static_cast<uint64_t>(rebuilt));
    }
    key += "|dag";
    for (const gc_node_ref_t node : flatten.dag) {
        append(static_cast<uint64_t>(node));
    }
    return key;
}

/// The bodies of the program's `#impl` functions by kernel URI. A body that is built on its own
/// kernel (the scalar `exp` at `float` is `T(exp_kernel(x))`, and the kernel of that instance is
/// the `math:exp_d` the body calls) has no meaning beyond the atom: the kernel is the primitive
/// there and keeps its rule, and expanding such a call would expand the body's own call again.
const std::unordered_map<std::string, std::vector<const camel::runtime::GCGraph *>> &
implBodiesOf(LiftState &state) {
    if (state.implBuilt) {
        return state.implByKernel;
    }
    state.implBuilt           = true;
    const auto callsItsKernel = [](const camel::runtime::GCGraph &body, const std::string &uri) {
        const auto &view = body.view();
        for (const camel::graph::NodeRef id : view.nodes()) {
            if (view.kindOf(id) == camel::graph::NodeKind::Oper &&
                camel::core::OperatorTable::instance().uri(view.operatorOf(id)) == uri) {
                return true;
            }
        }
        return false;
    };
    for (const camel::runtime::GCGraph *body : state.program()->implBodies()) {
        const std::string &uri = body->implKernelUri();
        if (!uri.empty() && !callsItsKernel(*body, uri)) {
            state.implByKernel[uri].push_back(body);
        }
    }
    return state.implByKernel;
}

/// The type a capture has in a lifted graph: its own lifted self (`liftedValueTypeOf`). A capture
/// is a value copied from the closure the lift was handed, not a value this layer made: a
/// function capture is lifted here whoever made the value it holds, so a capture whose source type
/// already names a `Jvp` application (the closure of a lifted value) is lifted again -- the type
/// the law answers for it is the next lift's closure. A function of no ordinary parameter has no
/// lifted self and keeps its own type.
camel::core::type::Type *liftedCaptureTypeOf(camel::core::type::Type *type) {
    return liftedValueTypeOf(type);
}

/// The closure layout of a lifted graph: each capture at its lifted value type (a function capture
/// is its lifted self, `liftedValueTypeOf`, the value the lift closes it over), then -- when the
/// captures move (`kMovingCaptures`, `lift.h`) -- the **direction** of **every** capture, in the
/// same order, typed by the **parameter law** (`lift.h#liftTangentOf`): the capture's tangent space
/// where it has one, its own type for a discrete value (`int` at zero), and the empty tuple where
/// the user's gradient has no place (`string`, a function). Every capture has a slot whether or not
/// it has a tangent space: the closure then halves into values and directions by position exactly
/// as a lifted signature's parameters do, and the reader of a direction is the parameter-law
/// reader (`valuePortsOf`, `liftedParametersOf`, `splitHalvesWith`). One definition, read by the
/// closure's type, the closure ports a lift declares and the closure a lift fills.
const camel::core::type::TupleType *
liftedCaptureLayoutOf(const camel::core::type::TupleType *closure, bool capturesMove) {
    if (closure == nullptr) {
        return nullptr;
    }
    std::vector<camel::core::type::Type *> members;
    members.reserve(closure->size() * 2);
    bool lifted = false;
    for (size_t i = 0; i < closure->size(); ++i) {
        camel::core::type::Type *const member = liftedCaptureTypeOf(closure->typeAt(i));
        lifted                                = lifted || member != closure->typeAt(i);
        members.push_back(member);
    }
    const size_t captures = members.size();
    if (capturesMove) {
        for (size_t i = 0; i < captures; ++i) {
            camel::core::type::Type *const direction = liftTangentOf(closure->typeAt(i));
            if (direction == nullptr) {
                return nullptr;
            }
            members.push_back(direction);
        }
    }
    return !lifted && members.size() == captures ? closure
                                                 : camel::core::type::TupleType::create(members);
}

/// The captures a lifted closure holds, as nodes: the lifted value of each capture, then -- when
/// the captures move (`liftedCaptureLayoutOf`) -- the direction of **every** capture in the same
/// order. `directionOf(i)` answers capture `i`'s direction node; nothing answers an empty list when
/// it cannot build one, because a closure whose type has a direction slot and whose bind has no
/// node there is a closure whose layout is a lie. One function builds both ends of every lifted
/// closure, so the layout its type states and the captures its bind holds cannot drift apart.
template <typename DirectionOf>
std::optional<std::vector<gc_node_ref_t>> liftedClosureCaptureNodesOf(
    const std::vector<gc_node_ref_t> &valueNodes, bool capturesMove, DirectionOf directionOf) {
    std::vector<gc_node_ref_t> nodes = valueNodes;
    if (!capturesMove) {
        return nodes;
    }
    nodes.reserve(valueNodes.size() * 2);
    for (size_t i = 0; i < valueNodes.size(); ++i) {
        const gc_node_ref_t direction = directionOf(i);
        if (direction == rt::kInvalidNodeRef) {
            return std::nullopt;
        }
        nodes.push_back(direction);
    }
    return nodes;
}

/// The identity of the function values a closure carries: the code graph of each function member,
/// then what its own function members carry. A lift reads the code of the function values a closure
/// holds, so the same code graph closed over a different function member is a different lift; this
/// is what a lift's cache key adds beyond the code graph's own id.
std::string closureFingerprintOf(const ::Function *function, int depth = 0) {
    std::string out;
    if (function == nullptr || depth > 8) {
        return out;
    }
    const ::Tuple *slots   = function->tuple();
    const TupleType *types = function->tupleType();
    if (slots == nullptr || types == nullptr) {
        return out;
    }
    for (size_t i = 0; i < types->size() && i < slots->size(); ++i) {
        const Type *memberType = types->typeAt(i);
        if (memberType == nullptr || memberType->code() != TypeCode::Function) {
            continue;
        }
        const ::Function *member = slots->get<::Function *>(i);
        out += member != nullptr && member->graph() != nullptr
                   ? std::to_string(rt::toValue(member->graph()->id()))
                   : std::string("0");
        out += "(";
        out += closureFingerprintOf(member, depth + 1);
        out += ");";
    }
    return out;
}

/// The build stopped and the graph is dropped, but what an inner refusal already **named** stays.
///
/// A refusal is dropped only where nothing was said: an empty `JvpGraph` prints the bare
/// `jvp has no forward transform for this function`, which is true of every refusal and therefore
/// says nothing about this one. When a callee's lift (or a primitive's missing rule) already wrote
/// down the place and the sentence, those are what the reader needs, so they survive the outer
/// `fail` that ends this graph. Which graphs fail does not change here -- only what the kernel can
/// say about one that already failed.
bool fail(JvpGraph &refusal) {
    refusal.graph = nullptr;
    return false;
}

bool fail(JvpGraph &refusal, JvpGraph &&why) {
    refusal = std::move(why);
    return false;
}

bool liftGraph(
    LiftState &state, const camel::runtime::GCGraph &function, std::string_view name,
    camel::runtime::GraphId source, camel::runtime::GraphId member, std::ostream &os,
    JvpGraph &refusal, uint32_t movingWith = 0, bool helpersInlined = false,
    const ::Function *closure = nullptr, const ::Function *codeValue = nullptr,
    bool answersInlined = false, const FlattenedClosure *flatten = nullptr);

bool liftDeclaredReverse(
    LiftState &state, const camel::runtime::GCGraph &function, camel::runtime::GraphId self,
    camel::runtime::GraphId member, std::ostream &os, JvpGraph &refusal);

} // namespace

namespace {

/// Whether `jvp(f)`'s answer at the boundary a source program writes is a layer of its own: `f` has
/// a function parameter, so the lifted code's value place for it is the lifted closure while a
/// source call hands a plain function, and the layer is needed to lift that argument once. A
/// function of no function parameter needs no layer: its lifted code is its answer as it stands.
/// A function with a `with` or a capture is not answered by a layer (the layer carries neither).
bool boundaryLayerNeeded(const camel::runtime::GCGraph &function) {
    const FunctionType *const type = function.funcType();
    return type != nullptr && liftValuesAreFunctions(const_cast<FunctionType *>(type)) &&
           type->withTypesCount() == 0 &&
           function.view().ports(camel::graph::PortGroup::Capture).empty();
}

/// The boundary layer of `jvp(f)` (nested-transforms 2.5): a graph typed `Jvp<F>` whose value
/// places are the source's own, so a source program calls it with the values it holds. Each
/// function argument is lifted once at the entry (`jvp` of the port, typed the lifted closure the
/// lifted code's value place names), and the lifted graph `member` -- a member of the same build --
/// is called with the lifted values and the tangents; the layer answers that call's answer. The
/// layer is the one place a function is lifted on its way into lifted code: lifted code passes
/// lifted closures directly and has no judgement about a value it is handed.
camel::runtime::GraphId buildBoundaryLayer(
    camel::runtime::GraphBuildSession &session, const camel::runtime::GCGraph &function,
    camel::runtime::GraphId member, std::string_view name) {
    FunctionType *const sourceType   = function.funcType();
    FunctionType *const boundaryType = jvpBoundarySignature(sourceType);
    FunctionType *const liftedType   = liftSignature(sourceType);
    const std::string layerName      = "jvp_boundary_of_" + std::string(name);
    const camel::runtime::GraphId layer = session.declare(layerName, nullptr);
    auto &draft                         = session.create(layer).edit();
    draft.setFuncType(boundaryType);
    draft.setDeclarationFacts(function.declarationFacts());
    const size_t places = liftedType->normTypesCount() / 2;
    std::vector<gc_node_ref_t> ports;
    ports.reserve(boundaryType->normTypesCount());
    for (size_t i = 0; i < boundaryType->normTypesCount(); ++i) {
        Type *const type         = const_cast<Type *>(boundaryType->normTypeAt(i));
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        ports.push_back(port);
    }
    std::vector<gc_node_ref_t> arguments;
    arguments.reserve(liftedType->normTypesCount());
    for (size_t i = 0; i < places; ++i) {
        const Type *const placeType = boundaryType->normTypeAt(i);
        Type *const liftedPlaceType = const_cast<Type *>(liftedType->normTypeAt(i));
        // A function place with no lifted self keeps the source's type in lifted code and is
        // handed on as it stands; only a place whose lifted self differs is lifted here.
        if (placeType != nullptr && placeType->code() == TypeCode::Function &&
            !placeType->equals(liftedPlaceType)) {
            const gc_node_ref_t lifted =
                draft.addOperNode(liftedPlaceType, nullptr, "transforms:jvp");
            draft.setNormInputs(lifted, std::span<const gc_node_ref_t>(&ports[i], 1));
            arguments.push_back(lifted);
        } else {
            arguments.push_back(ports[i]);
        }
    }
    for (size_t i = places; i < liftedType->normTypesCount(); ++i) {
        arguments.push_back(ports[i]);
    }
    Type *const answerType = const_cast<Type *>(liftedType->exitType());
    const gc_node_ref_t call =
        draft.addFuncNode(member, answerType, 0, draft.allocateRuntimeSlot(answerType));
    draft.setNormInputs(call, arguments);
    draft.addDependency(member);
    draft.setExitNode(call);
    return layer;
}

/// Whether a lifted graph over `function` closes over function values the closure the caller holds
/// does not carry at the lifted form: a capture whose lifted self (`liftedCaptureTypeOf`) is a
/// different type from the capture's own, or any capture when the captures move (`kMovingCaptures`:
/// the lifted closure's tuple carries the captures' directions beside them). The value a caller
/// holds is closed over the source closure at the source types, so the lifted graph cannot be the
/// answer as it stands: the layer below lifts the closure's function values once on the way in.
bool closureLayerNeeded(const camel::runtime::GCGraph &function, uint32_t movingWith) {
    const std::vector<gc_node_ref_t> captures =
        function.view().ports(camel::graph::PortGroup::Capture);
    if (captures.empty()) {
        return false;
    }
    if ((movingWith & kMovingCaptures) != 0) {
        return true;
    }
    for (const gc_node_ref_t capture : captures) {
        const rt::GCNode *const face = nodeOf(function, capture);
        camel::core::type::Type *const type =
            face != nullptr ? const_cast<camel::core::type::Type *>(face->dataType()) : nullptr;
        if (type != nullptr && liftedCaptureTypeOf(type) != type) {
            return true;
        }
    }
    return false;
}

/// The layer that answers `jvp(f)` for a function whose closure carries function values (or whose
/// captures move): typed the answer's signature, closed over the source closure's captures at the
/// source types, it lifts each function-valued capture once (`transforms:jvp`, typed the lifted
/// self the lifted graph's capture port names), binds the lifted graph `member` over the lifted
/// captures, and calls the bound closure with the lifted arguments. It is the one place a closure's
/// function values enter lifted code lifted: lifted code holds only lifted closures
/// (nested-transforms 2.5). The lifted form (`boundary` false) is the lifted self a lifted value
/// place names: its closure is that lifted closure's layout and travels as it stands.
camel::runtime::GraphId buildClosureLayer(
    camel::runtime::GraphBuildSession &session, const camel::runtime::GCGraph &function,
    camel::runtime::GraphId member, std::string_view name, bool boundary, uint32_t movingWith) {
    FunctionType *const sourceType = function.funcType();
    FunctionType *const liftedType = liftSignature(sourceType, movingWith);
    FunctionType *const answerType = boundary ? jvpBoundarySignature(sourceType) : liftedType;
    if (liftedType == nullptr || answerType == nullptr) {
        return rt::kInvalidGraphId;
    }
    const bool capturesMove = (movingWith & kMovingCaptures) != 0;
    const std::string layerName =
        std::string(boundary ? "jvp_boundary_of_" : "jvp_closure_of_") + std::string(name);
    const camel::runtime::GraphId layer = session.declare(layerName, nullptr);
    auto &draft                         = session.create(layer).edit();
    draft.setFuncType(answerType);
    draft.setDeclarationFacts(function.declarationFacts());
    const std::vector<gc_node_ref_t> captures =
        function.view().ports(camel::graph::PortGroup::Capture);
    const camel::core::type::TupleType *const closureType = function.closureType();
    const camel::core::type::TupleType *const layout =
        capturesMove && closureType != nullptr ? liftedCaptureLayoutOf(closureType, true) : nullptr;
    std::vector<gc_node_ref_t> closurePorts;
    closurePorts.reserve(captures.size() * 2);
    for (size_t i = 0; i < captures.size(); ++i) {
        const rt::GCNode *const face = nodeOf(function, captures[i]);
        camel::core::type::Type *type =
            face != nullptr ? const_cast<camel::core::type::Type *>(face->dataType()) : nullptr;
        if (type == nullptr) {
            return rt::kInvalidGraphId;
        }
        if (capturesMove) {
            if (layout == nullptr || i >= layout->size()) {
                return rt::kInvalidGraphId;
            }
            type = const_cast<camel::core::type::Type *>(layout->typeAt(i));
        }
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendClosureNode(port);
        closurePorts.push_back(port);
    }
    if (capturesMove) {
        // Every capture has a direction slot (`liftedCaptureLayoutOf`), typed by the parameter
        // law: the tangent space where it has one, the value's own type where it is discrete, and
        // the empty tuple where it has no gradient. The direction nodes follow the closed values in
        // the same order, so the closure halves into values and directions by position.
        for (size_t i = 0; i < captures.size(); ++i) {
            if (layout == nullptr || captures.size() + i >= layout->size()) {
                return rt::kInvalidGraphId;
            }
            camel::core::type::Type *const direction =
                const_cast<camel::core::type::Type *>(layout->typeAt(captures.size() + i));
            const gc_node_ref_t port =
                draft.addPortNode(direction, draft.allocateRuntimeSlot(direction));
            draft.appendClosureNode(port);
            closurePorts.push_back(port);
        }
    }
    // The closure ports keep the source's capture names: this layer is the closure the lifted
    // value carries, and a later lift that refuses one of its captures names it by the name its
    // source had (`guard_capture_closure`: `g`), not by its port number.
    draft.setCaptureNames(function.captureNames());
    // What `member` is bound over: the closure layout its lift declares -- the lifted captures the
    // layer lifted, or, in the lifted form, the lifted closure's own layout.
    std::vector<gc_node_ref_t> bound;
    if (capturesMove) {
        bound = closurePorts;
    } else {
        bound.reserve(captures.size());
        for (size_t i = 0; i < captures.size() && i < closurePorts.size(); ++i) {
            const rt::GCNode *const face = nodeOf(function, captures[i]);
            camel::core::type::Type *const type =
                face != nullptr ? const_cast<camel::core::type::Type *>(face->dataType()) : nullptr;
            camel::core::type::Type *const lifted = liftedCaptureTypeOf(type);
            if (type == nullptr || lifted == nullptr || lifted == type) {
                bound.push_back(closurePorts[i]);
                continue;
            }
            const gc_node_ref_t made = draft.addOperNode(lifted, nullptr, "transforms:jvp");
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(&closurePorts[i], 1));
            bound.push_back(made);
        }
    }
    std::vector<gc_node_ref_t> ports;
    ports.reserve(answerType->normTypesCount());
    for (size_t i = 0; i < answerType->normTypesCount(); ++i) {
        camel::core::type::Type *const type =
            const_cast<camel::core::type::Type *>(answerType->normTypeAt(i));
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        ports.push_back(port);
    }
    std::vector<gc_node_ref_t> withPorts;
    for (size_t i = 0; i < answerType->withTypesCount(); ++i) {
        camel::core::type::Type *const type =
            const_cast<camel::core::type::Type *>(answerType->withTypeAt(i));
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendWithPort(port);
        withPorts.push_back(port);
    }
    // The arguments of the call: a function-typed value place of the boundary is lifted once here,
    // typed the lifted self the lifted graph's port names; the tangents, the non-function values
    // and every argument of the lifted form (the caller passes lifted closures) travel as they are.
    const size_t values = liftedType->normTypesCount() / 2;
    std::vector<gc_node_ref_t> arguments;
    arguments.reserve(liftedType->normTypesCount());
    for (size_t i = 0; i < values && i < ports.size(); ++i) {
        camel::core::type::Type *const place =
            const_cast<camel::core::type::Type *>(answerType->normTypeAt(i));
        camel::core::type::Type *const liftedPl =
            const_cast<camel::core::type::Type *>(liftedType->normTypeAt(i));
        if (boundary && place != nullptr && liftedPl != nullptr &&
            place->code() == camel::core::type::TypeCode::Function && !place->equals(liftedPl)) {
            const gc_node_ref_t made = draft.addOperNode(liftedPl, nullptr, "transforms:jvp");
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(&ports[i], 1));
            arguments.push_back(made);
        } else {
            arguments.push_back(ports[i]);
        }
    }
    for (size_t i = values; i < liftedType->normTypesCount() && i < ports.size(); ++i) {
        arguments.push_back(ports[i]);
    }
    const gc_node_ref_t bind = draft.addBindNode(member, liftedType, bound);
    draft.addDependency(member);
    camel::core::type::Type *const answerValue =
        const_cast<camel::core::type::Type *>(liftedType->exitType());
    const gc_node_ref_t call = draft.addCallNode(answerValue);
    draft.setNormInputs(call, arguments);
    std::vector<gc_node_ref_t> callWith;
    callWith.reserve(1 + withPorts.size());
    callWith.push_back(bind);
    callWith.insert(callWith.end(), withPorts.begin(), withPorts.end());
    draft.setWithInputs(call, callWith);
    draft.setExitNode(call);
    return layer;
}

/// Whether `function` answers a closure whose captures move; defined with the movement walk below.
bool answerClosureMoves(const rt::GCGraph &function);

} // namespace

/// The build itself, for a caller that has already decided which program the lift's graphs go into:
/// the session's. `session` is where the lifted graphs are made and the program its graphs belong
/// to (`session.program()`), and `family` is the rule set whose laws the lift asks.
JvpGraph buildJvpGraphInSession(
    const camel::core::context::context_ptr_t &context, camel::runtime::GraphBuildSession &session,
    const camel::runtime::GCGraph &function, std::string_view name, camel::runtime::GraphId self,
    std::ostream &os, uint32_t movingWith, const camel::core::RuleFamily &family,
    const ::Function *closure = nullptr, bool boundary = false) {
    // The shapes the forward transform refuses by name before the walk reaches a primitive it has
    // no rule for: `each arrived`, a `->first` read and a stream (`named_refusals.h`). A stream
    // still delivered by its own construct, or a loop/EACH whose iteration space is a stream, is
    // refused at its producer with the limit of what `opt::fuse` removes and the route a
    // derivative can read named (`named_refusals.cpp`): the entry does not run the pass, and a
    // loop whose delivered sequence is read only by terminal readers is not such a construct --
    // its rounds reach the cut as the final state, which the lift's loop-value rule reads.
    if (const auto named = firstNamedRefusal(
            function,
            session.program(),
            &context->factsStore(),
            StreamQuestion::Derivative);
        named.has_value()) {
        return JvpGraph{camel::runtime::ProgramHold{}, nullptr, *named};
    }
    // The signature this build answers with is the lift for **this** moving set, not the one of
    // `jvp(f)` alone: `Jvp<F, m>` (declared `with` parameters moving) and `Jvp<F>` with the
    // captures moving (`kMovingCaptures`) are both lifts the operator hands out, and a function of
    // no ordinary parameter has one of its own only in those two readings. `liftGraph` asks the
    // same question again and answers the refusal with its own place and sentence when it is
    // refused there.
    if (liftSignature(function.funcType(), movingWith, answerClosureMoves(function)) == nullptr) {
        os << "REINTERP jvp function=" << name
           << " skip=" << refusalCauseName(RefusalCause::Signature) << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Signature));
        return JvpGraph{};
    }
    const GraphId member = session.declare("jvp_of_" + std::string(name), nullptr);
    // The lifted graph runs the source's code -- it answers the primal alongside the tangent -- so
    // it carries the source's body tags: placement is a fact of the body region
    // (`#on(tiles::gpu(0))` written on the function, which the back end reads from region 0), and a
    // lift of a device function is device code. This is the rule the pullback follows
    // (`autodiff/pullback.cpp`, `Engine::build`: "A pullback carries its function's body tags, so a
    // backward of a device function is device code"); without it the cut of a device function's
    // lift (`split_of_jvp_of_*`) is a host graph, and `tiles::compile` then lowers the primal as a
    // device body while its derivative is built at run time, where the pass has already turned that
    // body into device blocks.
    const camel::core::attr::AttrSetId bodyTags =
        function.region(0) != nullptr ? function.region(0)->attrs : camel::core::attr::kNoAttrs;
    LiftState state(context, session, os, family);
    JvpGraph refusal;
    // The graph being lifted is the one its own calls name: filed under its key before the body is
    // read, so a call of the function inside it is a call of this member and not a second lift.
    const bool filedSelf = rt::isValid(self);
    if (filedSelf) {
        state.callees.emplace(calleeKey(self, movingWith), member);
    }
    // A function that declares `#vjp(rule)` has the derivative its rule gives, wherever it is
    // differentiated: as a callee (`reverseStubOf`) and as the function asked for, which is lifted
    // to the same pair of calls. Its body is never differentiated in its place.
    const bool declaresReverse = function.declaredRule("vjp").has_value();
    if (!(declaresReverse ? liftDeclaredReverse(state, function, self, member, os, refusal)
                          : liftGraph(
                                state,
                                function,
                                name,
                                self,
                                member,
                                os,
                                refusal,
                                movingWith,
                                false,
                                closure,
                                nullptr))) {
        return refusal;
    }
    // The lift's region 0 exists now that its body is built, so the body tags recorded above are
    // written where the back end reads them (see the hand-over at the reservation).
    if (bodyTags != camel::core::attr::kNoAttrs) {
        session.create(member).edit().setRegionAttrs(0, bodyTags);
    }
    // The count the "one graph per callee" rule is read from: the callee graphs this lift made, in
    // the order they were first called. A function called twice is one entry.
    os << "REINTERP jvp callees=" << (state.callees.size() - (filedSelf ? 1 : 0)) << '\n';
    // A boundary `jvp(f)` of a function with a function parameter answers a layer that lifts each
    // function argument once; the lifted graph stays a member of this build, and the layer calls
    // it. A closure whose captures carry function values (or move) answers a layer of the same
    // kind closed over the source closure: it lifts the closure's function values once on the way
    // in and binds the lifted graph over the lifted captures.
    const GraphId answer =
        boundary && boundaryLayerNeeded(function)
            ? buildBoundaryLayer(session, function, member, name)
            : (closureLayerNeeded(function, movingWith)
                   ? buildClosureLayer(session, function, member, name, boundary, movingWith)
                   : member);
    session.commit();
    const auto *made = session.graph(answer);
    return JvpGraph{
        camel::runtime::ProgramHold(*context, session.program()),
        const_cast<camel::runtime::GCGraph *>(made),
        WalkStop{}};
}

namespace {

/// The stub a call of a function declared with `#vjp(rule)` is lifted to: the declaration gives the
/// reverse directly, so the body is not differentiated, and the call's tangent is a call of the
/// stub.
///
///     value   = f(x..)                 the original function, called as written
///     tangent = stub(x.., dx..)        a linear function of the directions `dx..`
///
/// The stub's other arguments `x..` are plain values. It has no forward: its body raises a named
/// fault, because a rule that is given only in reverse cannot be run forward, and a forward-only
/// use that reaches it must fail rather than answer a number. What the stub stands for is its rule,
/// and `transpose` reads that from the stub: a call of a function that declares `#vjp(rule)` and is
/// given tangents is the call of the rule, so the stub's body is never opened
/// (`transpose/reverse_rule.cpp`). The stub declares the same `#vjp` fact its function does and
/// keeps the rule in its reference table, so what is read is the declaration, not the function's
/// name.
///
/// One stub per annotated function: it is built the first time a call of the function is lifted and
/// the later calls name it (`LiftState::reverseStubs`). Answers the stub, or nothing and says why
/// in `refusal` when the declaration cannot be read this way.
std::optional<GraphId> reverseStubOf(
    LiftState &state, const camel::runtime::GCGraph &callee, GraphId calleeId,
    camel::source::origin_id_t origin, std::ostream &os, JvpGraph &refusal) {
    if (const auto known = state.reverseStubs.find(rt::toValue(calleeId));
        known != state.reverseStubs.end()) {
        return known->second;
    }
    const auto refuseWith = [&](std::string why) -> std::optional<GraphId> {
        JvpGraph refused;
        refused.stop.origin    = origin;
        refused.stop.construct = "a call of a function declared with `#vjp(rule)`";
        refused.stop.why       = std::move(why);
        os << "REINTERP jvp function=" << callee.name()
           << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
        noteRefusal(RefusalReading("jvp", callee.name(), RefusalCause::Callee));
        fail(refusal, std::move(refused));
        return std::nullopt;
    };
    const std::optional<GraphId> rule = callee.declaredRule("vjp");
    FunctionType *calleeType          = callee.funcType();
    if (!rule.has_value() || calleeType == nullptr) {
        return refuseWith(
            std::format("`{}` declares no `#vjp` rule that names a function", callee.name()));
    }
    // The rule is called with the ordinary parameters and a cotangent and nothing else, so a
    // function that reads more than its parameters, or a rule that does, has no call to write.
    const auto readsItsScope = [](const camel::runtime::GCGraph &graph) {
        return graph.funcType() == nullptr || graph.funcType()->withTypesCount() != 0 ||
               !graph.view().ports(camel::graph::PortGroup::Context).empty() ||
               !graph.view().ports(camel::graph::PortGroup::Capture).empty();
    };
    if (readsItsScope(callee)) {
        return refuseWith(
            std::format(
                "`{}` takes `with` values or reads values of the scope it is written in, and the "
                "rule "
                "`#vjp` names is given the ordinary parameters only",
                callee.name()));
    }
    const camel::runtime::GCGraph *ruleGraph = state.program()->graph(*rule);
    if (ruleGraph == nullptr || readsItsScope(*ruleGraph)) {
        return refuseWith(
            std::format(
                "the rule of `{}` takes `with` values or reads values of the scope it is written "
                "in; "
                "a rule is a function of the program and is called with the parameters and a "
                "cotangent "
                "only",
                callee.name()));
    }
    FunctionType *signature  = liftSignature(calleeType);
    const LiftedShape answer = liftedShapeOf(calleeType->exitType());
    if (signature == nullptr || !answer.pair || answer.type == nullptr) {
        return refuseWith(
            std::format(
                "`{}` answers a value the reverse rule has no cotangent for",
                callee.name()));
    }
    // The rule is given the parameters and the cotangent of the result, and answers the gradient of
    // each parameter that has a tangent space, in the order they stand: the gradient itself for
    // one, a tuple of them for several. A gradient is the type of the value it belongs to (an
    // array's element type is the array's), so a rule that answers another one is refused here,
    // and the reverse transform is never handed a number of the wrong type to read as the
    // derivative.
    const FunctionType *ruleType = ruleGraph->funcType();
    std::vector<Type *> gradients;
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        if (camel::core::tangentSpaceOf(calleeType->normTypeAt(i)).hasSpace()) {
            gradients.push_back(camel::core::gradientTypeOf(calleeType->normTypeAt(i)));
        }
    }
    const auto *ruleAnswers =
        ruleType->exitType() != nullptr &&
                ruleType->exitType()->code() == camel::core::type::TypeCode::Tuple
            ? static_cast<const TupleType *>(ruleType->exitType())
            : nullptr;
    if (ruleType->normTypesCount() != calleeType->normTypesCount() + 1 || gradients.empty() ||
        (gradients.size() > 1 &&
         (ruleAnswers == nullptr || ruleAnswers->size() != gradients.size()))) {
        return refuseWith(
            std::format(
                "the rule of `{}` does not take the {} parameter(s) and a cotangent, or does not "
                "answer "
                "one gradient for each parameter that has a tangent space",
                callee.name(),
                calleeType->normTypesCount()));
    }
    for (size_t i = 0; i < gradients.size(); ++i) {
        Type *given  = gradients.size() == 1 ? ruleType->exitType()
                                             : const_cast<Type *>(ruleAnswers->typeAt(i));
        Type *wanted = gradients[i];
        if (given != nullptr && wanted != nullptr && given->code() == wanted->code() &&
            given->code() == camel::core::type::TypeCode::Array) {
            given  = static_cast<ArrayType *>(given)->elemType();
            wanted = static_cast<ArrayType *>(wanted)->elemType();
        }
        if (given == nullptr || wanted == nullptr || !given->equals(wanted)) {
            return refuseWith(
                std::format(
                    "the rule of `{}` answers a gradient of type `{}` where the value's is `{}`: a "
                    "gradient has the type of the value it belongs to",
                    callee.name(),
                    given != nullptr ? given->toString() : "?",
                    wanted != nullptr ? wanted->toString() : "?"));
        }
    }
    // The stub takes what the lifted callee would: the values, then their directions. Its own
    // `F` is those value parameters with the tangent type as its exit and no captures, and its
    // type is a `JvpTangent<F, T>` application, so a call reader takes the value segment from `F`
    // and the tangent arguments from `T`; the application's exit is the tangent. A direction is
    // the lifted callee's slot type (`liftTangentOf`), which is where a caller's tangent for that
    // parameter is written.
    Type *const tangentType = static_cast<TupleType *>(answer.type)->typeAt(1);
    std::vector<Type *> directions;
    directions.reserve(calleeType->normTypesCount());
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        directions.push_back(liftTangentOf(calleeType->normTypeAt(i)));
    }
    Type *const directionTuple = camel::core::type::TupleType::create(directions);
    camel::core::type::param_vec_t stubValues;
    stubValues.reserve(calleeType->normTypesCount());
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        stubValues.emplace_back(calleeType->normTypeAt(i), false);
    }
    FunctionType *const stubProjection =
        FunctionType::create(camel::core::type::param_vec_t{}, stubValues, tangentType);
    FunctionType *const stubType = jvpTangentSignature(stubProjection, directionTuple);
    if (stubType == nullptr) {
        return refuseWith("the stub has no lifted signature");
    }
    const GraphId stub =
        state.session.declare("vjp_stub_of_" + std::string(callee.name()), nullptr);
    auto &draft = state.session.create(stub).edit();
    draft.setFuncType(stubType);
    for (size_t i = 0; i < stubType->normTypesCount(); ++i) {
        Type *const type = stubType->normTypeAt(i);
        draft.appendNormPort(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
    }
    const auto text = [&draft](const std::string &value) {
        return draft.materializeStaticValue(
            camel::core::rtdata::toSlot<::String *>(::String::from(value, mm::autoSpace())),
            Type::String());
    };
    const std::array<gc_node_ref_t, 2> said{
        text("VjpHasNoForward"),
        text(
            std::format(
                "`{}` declares only a reverse rule (`#vjp`), which has no forward: its derivative "
                "can be taken in reverse mode, and a forward-mode use of it has no answer",
                callee.name()))};
    const gc_node_ref_t fault =
        draft.addOperNode(Type::Never(), nullptr, camel::core::kFailOperatorUri);
    draft.setNormInputs(fault, said);
    draft.setExitNode(fault);
    draft.setOutputNode(fault);
    draft.setReturnNode(fault, rt::GCReturnKind::Self);
    draft.setDeclarationFacts(callee.declarationFacts());
    draft.addRuleGraphRef(*rule);
    state.reverseStubs.emplace(rt::toValue(calleeId), stub);
    return stub;
}

/// The lift of a function that declares `#vjp(rule)`, asked for as the function to differentiate:
/// the pair of calls a call of it is lifted to, as a graph of its own.
///
///     jvp_of_f(x.., dx..) => (f(x..), stub(x.., dx..))
///
/// The stub is the one `reverseStubOf` makes for a call, so the function has one derivative
/// wherever it is differentiated.
bool liftDeclaredReverse(
    LiftState &state, const camel::runtime::GCGraph &function, GraphId self, GraphId member,
    std::ostream &os, JvpGraph &refusal) {
    if (!rt::isValid(self)) {
        JvpGraph refused;
        refused.stop.construct = "a function declared with `#vjp(rule)`";
        refused.stop.why       = std::format(
            "`{}` is differentiated by its rule, and the graph it is called through is not known "
            "here",
            function.name());
        return fail(refusal, std::move(refused));
    }
    const std::optional<GraphId> stub =
        reverseStubOf(state, function, self, camel::source::kInvalidOriginId, os, refusal);
    if (!stub.has_value()) {
        return false;
    }
    FunctionType *signature  = liftSignature(function.funcType());
    const LiftedShape answer = liftedShapeOf(function.funcType()->exitType());
    rt::GraphTransaction &transaction = state.session.create(member);
    auto &draft                       = transaction.edit();
    draft.setFuncType(signature);
    std::vector<gc_node_ref_t> ports;
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        Type *const type         = signature->normTypeAt(i);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        ports.push_back(port);
    }
    const size_t values   = function.funcType()->normTypesCount();
    Type *const valueType = function.funcType()->exitType();
    const gc_node_ref_t value =
        draft.addFuncNode(self, valueType, 0, draft.allocateRuntimeSlot(valueType));
    draft.setNormInputs(value, std::span<const gc_node_ref_t>(ports.data(), values));
    draft.addDependency(self);
    Type *const tangentType       = static_cast<TupleType *>(answer.type)->typeAt(1);
    const gc_node_ref_t direction =
        draft.addFuncNode(*stub, tangentType, 0, draft.allocateRuntimeSlot(tangentType));
    draft.setNormInputs(direction, ports);
    draft.addDependency(*stub);
    const std::array<gc_node_ref_t, 2> halves{value, direction};
    const gc_node_ref_t pair = fillTuple(draft, answer.type, halves);
    draft.setExitNode(pair);
    draft.setOutputNode(pair);
    draft.setReturnNode(pair, rt::GCReturnKind::Self);
    os << "REINTERP jvp function=" << function.name() << " graph=" << rt::toValue(member)
       << " source=reverse-rule stub=" << rt::toValue(*stub) << '\n';
    return true;
}

} // namespace

namespace {

/// Whether an operator wrapper graph is a transform whose call this lift must leave in place
/// (`transforms::jvp<F>`'s body is the `transforms:reinterp` reading of `F`).
bool liftLeavesTransformWrapper(const camel::runtime::GCGraph &graph);

std::vector<bool> movingValuesOf(
    const rt::GCGraph &function, const std::function<bool(gc_node_ref_t)> &portMoves = {});

/// Whether `function` answers a closure whose captures move. The judgment is `movingValuesOf`'s:
/// a bind node moves when one of the values it closes over moves, and the answer closure of a call
/// is a value the caller can carry a direction for exactly when its own captures do.
bool answerClosureMoves(const rt::GCGraph &function);

struct MovingClosureCode {
    GraphId lifted;
    const camel::core::type::TupleType *closure;
};

/// The lift of one function. What the walk knows is the members; the lambdas the walk used to
/// carry are methods.
struct JvpLift {
    LiftState &state;
    const camel::runtime::GCGraph &function;
    std::string_view name;
    camel::runtime::GraphId source;
    camel::runtime::GraphId member;
    std::ostream &os;
    JvpGraph &refusal;
    uint32_t movingWith;
    FunctionType *const sourceType;
    FunctionType *signature;
    const camel::core::context::context_ptr_t &context;
    /// The function value whose code this graph is, when the lift is of a captured function value's
    /// code built by the run time in another program: the value names the program this graph's own
    /// references (a callee graph, a closed-over function value code) resolve in. Null for the
    /// graph the lift started in.
    const ::Function *codeValue = nullptr;
    /// The closure layout this lift was made with when the lift is of a code a closure was made
    /// over with its captures flattened (`FlattenedClosure`): the lifted code's capture ports are
    /// the slots named there instead of the source code's captures, and the capture the closure
    /// closed over is rebuilt from them in this graph. Null for every other lift.
    const FlattenedClosure *flatten = nullptr;
    /// The program this graph's references resolve in: where its own references resolve. The build
    /// one (the rule family) is the session's program; the two differ for the lift of a captured
    /// function value code, which the run time built in another program: the value that code
    /// belongs to names it.
    const camel::runtime::Program *programOfGraph() const {
        if (codeValue != nullptr && codeValue->graph() != nullptr && context != nullptr) {
            if (const camel::runtime::Program *owner =
                    camel::core::context::ContextRuntimeFacts(*context)
                        .programOfRuntimeGraphForFacts(*codeValue->graph(), codeValue->envTable());
                owner != nullptr) {
                return owner;
            }
        }
        return session.program();
    }
    camel::runtime::GraphBuildSession &session;
    camel::runtime::GraphTransaction &transaction;
    WalkStore store;
    std::vector<gc_node_ref_t> &copyOf;
    std::vector<bool> &copied;
    std::vector<gc_node_ref_t> &valueOf;
    std::vector<gc_node_ref_t> &tangentOf;

    /// The closure table of the function value this lift was handed, when it has one: the values
    /// the lifted code closes over, member by member in the order the graph's capture ports list
    /// them (the lifted graph carries the same captures, then their directions when the closure
    /// moves). A captured function value names its code graph here -- the value the lift received
    /// is the answer, and nothing is chased into a caller's source. Empty when the lift has no
    /// closure value (a graph lifted from a free function, a rule's right side).
    const ::Tuple *closureSlots   = nullptr;
    const TupleType *closureTypes = nullptr;
    /// The graph's capture ports in the same order, and where each sits in the closure table.
    std::vector<gc_node_ref_t> captureRefs;
    std::unordered_map<gc_node_ref_t, size_t> captureIndexOf;

    /// A loop this lift rebuilt as a terminal-record loop: the node's value is the pair
    /// `(terminal state, delivered rounds)` the run time keeps, not the sequence of the rounds'
    /// states. The terminal state is the lift of the loop's state(s), one pair per state that has
    /// a tangent.
    struct TerminalLoop {
        gc_node_ref_t record   = rt::kInvalidNodeRef;
        Type *terminalType     = nullptr;
        size_t stateCount      = 0;
        size_t collectionCount = 0;
        size_t sequenceStart   = 0;
        size_t sequenceEnd     = 0;
    };
    std::unordered_map<gc_node_ref_t, TerminalLoop> terminalLoops;
    std::optional<rt::terminal_readers_detail::SequenceFactReader> sequenceFacts;

    std::unordered_map<const Type *, TupleType *> pairTypes;
    TupleType *pairOf(Type *type) {
        if (type == nullptr) {
            return nullptr;
        }
        const auto at = pairTypes.find(type);
        if (at != pairTypes.end()) {
            return at->second;
        }
        TupleType *made = pairTypeOf(type);
        pairTypes.emplace(type, made);
        return made;
    }
    /// The pair a body writes for a value it carries as one -- the question every site *inside* the
    /// graph asks. Null where the value is carried member by member (`mixedMemberTypeOf`), even
    /// though the boundary's `pairOf` answers a pair for it: the pair of the whole is written where
    /// a function hands a value out or takes one in, and nowhere inside a body.
    TupleType *interiorPairOf(Type *type) {
        return mixedMemberTypeOf(type) != nullptr ? nullptr : pairOf(type);
    }
    Type *valueTypeOf(gc_node_ref_t ref) {
        if (ref >= function.nodeCount()) {
            return nullptr;
        }
        const rt::GCNode *node = nodeOf(function, ref);
        return node != nullptr ? node->dataType() : nullptr;
    }
    Type *liftedLoopValueType(
        Type *valueType, size_t collectionCount, size_t stateCount, bool liftCollections = false) {
        if (valueType == nullptr || stateCount == 0) {
            return nullptr;
        }
        if (stateCount == 1 && collectionCount == 0) {
            TupleType *whole = interiorPairOf(valueType);
            return whole != nullptr ? static_cast<Type *>(whole) : valueType;
        }
        if (valueType->code() != camel::core::type::TypeCode::Tuple) {
            return nullptr;
        }
        const auto *tuple  = static_cast<const TupleType *>(valueType);
        const size_t parts = tuple->size();
        if (parts != stateCount + collectionCount) {
            return nullptr;
        }
        std::vector<Type *> lifted;
        lifted.reserve(parts);
        for (size_t j = 0; j < stateCount; ++j) {
            Type *stateType      = tuple->typeAt(j);
            TupleType *statePair = interiorPairOf(stateType);
            lifted.push_back(statePair != nullptr ? static_cast<Type *>(statePair) : stateType);
        }
        for (size_t c = stateCount; c < parts; ++c) {
            lifted.push_back(tuple->typeAt(c));
        }
        // A collection slot whose values move collects their tangents beside them, in slots of its
        // own after the values': the loop then hands its reader the array of values and the array
        // of their tangents, and a read of one member reads the same place of each.
        if (liftCollections) {
            for (size_t c = stateCount; c < parts; ++c) {
                TupleType *collected = pairOf(tuple->typeAt(c));
                if (collected == nullptr) {
                    return nullptr;
                }
                lifted.push_back(collected->typeAt(1));
            }
        }
        return TupleType::create(std::move(lifted));
    }
    Type *mixedMemberTypeOf(Type *valueType) {
        if (valueType == nullptr) {
            return nullptr;
        }
        const camel::core::type::TypeCode code = valueType->code();
        if (code != camel::core::type::TypeCode::Tuple &&
            code != camel::core::type::TypeCode::Struct) {
            return nullptr;
        }
        // Only an aggregate carried member by member has a lifted type of its own: a pair is the
        // pair of the whole (`liftedShapeOf`) and a plain value is the value it is, and answering
        // a tuple of pairs for either would be a second, disagreeing reading of a type the law
        // already answers.
        if (carriageOf(valueType) != Carriage::Members) {
            return nullptr;
        }
        const size_t count = camel::core::aggregateSize(valueType);
        std::vector<Type *> lifted;
        lifted.reserve(count);
        for (size_t j = 0; j < count; ++j) {
            Type *memberType      = camel::core::aggregateElement(valueType, j);
            TupleType *memberPair = interiorPairOf(memberType);
            lifted.push_back(memberPair != nullptr ? static_cast<Type *>(memberPair) : memberType);
        }
        return TupleType::create(std::move(lifted));
    }
    size_t loopStateCountOf(gc_node_ref_t loopRef, const rt::GCLoopBody &body) {
        for (uint32_t region = 1; region < function.regionCount(); ++region) {
            const rt::GCRegion *part = function.region(region);
            if (part == nullptr || part->kind != rt::GCRegionKind::LoopBody ||
                part->owner != loopRef) {
                continue;
            }
            const size_t ports  = function.regionPorts(region).size();
            const bool iterable = camel::core::loopHasIterable(body.kind);
            return ports > 0 && iterable ? ports - 1 : ports;
        }
        return 0;
    }
    bool
    loopLiftsCollections(gc_node_ref_t loopRef, const rt::GCLoopBody &body, size_t stateCount) {
        const rt::GCNode *loopNode = nodeOf(function, loopRef);
        if (loopNode == nullptr || body.collectionCount == 0 || stateCount == 0 ||
            loopNode->dataType() == nullptr ||
            loopNode->dataType()->code() != camel::core::type::TypeCode::Tuple) {
            return false;
        }
        const auto *whole = static_cast<const TupleType *>(loopNode->dataType());
        if (whole->size() != stateCount + body.collectionCount) {
            return false;
        }
        for (size_t c = stateCount; c < whole->size(); ++c) {
            Type *const collected = const_cast<Type *>(whole->typeAt(c));
            if (carriesAPartialTangent(collected)) {
                // A collection whose element the lift carries member by member would need a tape
                // holding that element's members; the tape this lift writes holds a value and the
                // tangent of the whole beside it. Left unlifted, the loop keeps the value it has
                // rather than gaining a slot nothing writes.
                return false;
            }
            if (pairOf(collected) == nullptr) {
                return false;
            }
        }
        return true;
    }
    size_t copiedKinds = 0;
    size_t seenKinds   = 0;
    std::vector<std::string> usedRules;
    std::unordered_map<const Type *, gc_node_ref_t> zeroConstants;
    std::unordered_set<gc_node_ref_t> zeroMade;
    /// The zero of a value of `type` with no value at hand: the constant the type states
    /// (`zeroTangentConstantOf`), a static array of zeros for an array of floating scalars, and a
    /// construction of the members' zeros for a value that has no tangent space of its own and a
    /// gradient of its own type all the same (an aggregate with a differentiable member,
    /// `hasPartialTangent`, or one of discrete scalars only, `isDiscreteScalarAggregate`) -- every
    /// member in its own place, a discrete member's the zero of its own type (design principles
    /// 12.1). Null when this transform cannot write the zero, which the caller reads as "this
    /// value has no zero here".
    gc_node_ref_t zeroConstantFor(Type *type, const ::Array *shapeOf = nullptr) {
        // A zero whose shape was read off one value is that value's zero and is not shared with
        // the next value of the same open type.
        const bool shareable = shapeOf == nullptr;
        if (shareable) {
            const auto at = zeroConstants.find(type);
            if (at != zeroConstants.end()) {
                return at->second;
            }
        }
        gc_node_ref_t made = rt::kInvalidNodeRef;
        if (const std::optional<slot_t> zero = camel::core::zeroTangentConstantOf(type)) {
            // A space that states its zero as a constant: one machine number in the width the
            // type has. Which widths answer is the registry's list, not this file's.
            made = transaction.edit().materializeStaticValue(*zero, type, 0);
        } else if (type->code() == camel::core::type::TypeCode::Array) {
            const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(type);
            const std::span<const camel::core::type::ExtentForm> stated = arrayType->extents();
            std::vector<int64_t> extents;
            bool exact = arrayType->elemType() != nullptr &&
                         camel::core::type::isFloatingScalar(arrayType->elemType()->code());
            // An array of records has no element-wise zero to write here, but an array with no
            // element at all is its own zero: the empty array of the same type.
            if (!exact && arrayType->elemType() != nullptr && shapeOf != nullptr &&
                shapeOf->numel() == 0) {
                exact = true;
            }
            if (exact && stated.empty()) {
                // No dimension is stated (`T[..]`): the rank is the value's, or there is none.
                if (shapeOf == nullptr) {
                    exact = false;
                } else {
                    extents.assign(shapeOf->shape(), shapeOf->shape() + shapeOf->rank());
                }
            }
            for (size_t i = 0; exact && i < stated.size(); ++i) {
                if (const std::optional<int64_t> size = stated[i].evaluate({})) {
                    extents.push_back(*size);
                } else if (shapeOf != nullptr && i < shapeOf->rank()) {
                    extents.push_back(shapeOf->shape()[i]);
                } else {
                    exact = false;
                }
            }
            if (exact) {
                ::Array *zero = ::Array::create(
                    mm::autoSpace(),
                    arrayType,
                    std::span<const int64_t>(extents),
                    /*zeroInit=*/true);
                if (zero != nullptr) {
                    made = transaction.edit().materializeStaticValue(
                        camel::core::rtdata::toSlot<::Array *>(zero),
                        type,
                        0);
                }
            }
        } else if (
            camel::core::hasPartialTangent(type) || camel::core::isDiscreteScalarAggregate(type)) {
            // A value with a gradient of its own type and no tangent space of its own: its zero
            // is every member in its own place at its own zero, the discrete member's being the
            // zero of that member's type. A construction rather than one static value because a
            // member's zero may be built in turn (an array member, a nested aggregate). An
            // aggregate of discrete scalars only (`isDiscreteScalarAggregate`, `{n: int, m: int}`)
            // is the same construction: it is its own tangent slot, filled member by member.
            std::vector<gc_node_ref_t> members;
            const size_t count = camel::core::aggregateSize(type);
            members.reserve(count);
            bool complete = true;
            for (size_t j = 0; j < count && complete; ++j) {
                Type *const member = camel::core::aggregateElement(type, j);
                gc_node_ref_t zero = zeroConstantFor(member);
                if (zero == rt::kInvalidNodeRef) {
                    if (const std::optional<slot_t> discrete =
                            camel::core::discreteZeroSlot(member)) {
                        zero = transaction.edit().materializeStaticValue(*discrete, member, 0);
                    }
                }
                complete = zero != rt::kInvalidNodeRef;
                if (complete) {
                    members.push_back(zero);
                }
            }
            if (complete) {
                made = fillTupleOf(type, members);
            }
        }
        if (shareable) {
            zeroConstants.emplace(type, made);
        }
        if (made != rt::kInvalidNodeRef) {
            zeroMade.insert(made);
        }
        return made;
    }
    gc_node_ref_t zeroOfValueAtRunTime(gc_node_ref_t primal, Type *type) {
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
            return rt::kInvalidNodeRef;
        }
        const auto *space = camel::core::DerivativeRegistry::instance().findTangentSpace(type);
        if (space == nullptr || space->zerosLikeUri.empty()) {
            return rt::kInvalidNodeRef;
        }
        const gc_node_ref_t zero =
            transaction.edit().addOperNode(type, nullptr, space->zerosLikeUri);
        transaction.edit().setNormInputs(zero, std::span<const gc_node_ref_t>(&primal, 1));
        // A zero this transform wrote, like the static ones above: the value whose shape it was
        // read from does not move in forward mode, so a loop over it has no element tangent
        // either, and the loop must stay liftable.
        zeroMade.insert(zero);
        return zero;
    }
    size_t parameterCount = 0;
    size_t withCount      = 0;
    std::vector<gc_node_ref_t> originalWith;
    std::vector<camel::core::type::Type *> valueTypes;
    std::vector<gc_node_ref_t> valuePorts;
    std::vector<gc_node_ref_t> tangentPorts;
    std::unordered_map<gc_node_ref_t, size_t> parameterOf;
    std::vector<gc_node_ref_t> originalPorts;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> withPortOf;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> capturePortOf;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> captureTangentPortOf;
    const char *loopGiveUp = nullptr;
    std::string branchGiveUp;
    gc_node_ref_t addCopiedGate(gc_node_ref_t sourceGate, Type *gateType, gc_node_ref_t forwarded) {
        return copiedGate(function, store, transaction.edit(), sourceGate, gateType, forwarded);
    }
    std::unordered_set<gc_node_ref_t> pairIsTheCopy;
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> membersOfFill;
    /// The elements an array fill the lift built holds, by slot: an index read of that fill is
    /// the element node itself, as a tuple read of a fill is its member (`membersOfFill`). A
    /// closure element is the lifted closure the fill stored, so the read keeps its captures.
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> arrayFillMembers;
    std::unordered_map<gc_node_ref_t, std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>>>
        fieldsOfStructFill;
    bool complete = false;
    gc_node_ref_t fillWithPayload(
        Type *type, std::span<const size_t> slots, std::span<const gc_node_ref_t> members) {
        // The template is the shape the fill reads the slots it does not list from: a tuple of
        // that arity for a tuple, an array of that length for an array. `Array::create` takes
        // the element type from the array type, so the template's elements are the type the
        // members are written at; a tuple of two and an array of two are different shapes, and
        // a template of the wrong one is written into a value that holds one element (measured:
        // an array state's tangent, "Array flat index out of range: write of element 1 of an
        // array that holds 1").
        const slot_t templateSlot =
            type != nullptr && type->code() == camel::core::type::TypeCode::Array
                ? camel::core::rtdata::toSlot(
                      ::Array::create(
                          mm::autoSpace(),
                          static_cast<ArrayType *>(type),
                          members.size()))
            : type != nullptr && type->code() == camel::core::type::TypeCode::Struct
                ? camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                      ::Struct::create(camel::core::aggregateSize(type), mm::autoSpace()))
                : camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                      ::Tuple::create(members.size(), mm::autoSpace()));
        const gc_node_ref_t source = transaction.edit().materializeStaticValue(templateSlot, type);
        const std::vector<rt::gc_slot_idx_t> slotList(slots.begin(), slots.end());
        return transaction.edit().addConstruction(type, source, members, slotList);
    }
    gc_node_ref_t fillTupleOf(Type *tupleType, std::span<const gc_node_ref_t> members) {
        std::vector<size_t> slots(members.size());
        for (size_t i = 0; i < slots.size(); ++i) {
            slots[i] = i;
        }
        return fillWithPayload(tupleType, slots, members);
    }
    auto liftedPair(Type *valueType, gc_node_ref_t half, gc_node_ref_t halfTangent) {
        TupleType *pairType = pairOf(valueType);
        if (pairType == nullptr) {
            // The machinery's tangent space answers nothing for a value the **user's** law
            // still pairs: a `bool` or an `int` result keeps its own type, at zero (design
            // principles 12.1), and its lift is `(value, zero)`. The law's answer is the one
            // the lifted signature declares, so the pair is written from it -- a fill with
            // no type is a graph the encoder rejects far from here, and the exit would
            // disagree with the signature it was built to satisfy.
            //
            // Every other shape keeps `pairOf`'s answer, which is the one the walk's
            // `pairIsTheCopy` bookkeeping was filled with.
            const LiftedShape shape = liftedShapeOf(valueType);
            if (!shape.pair || shape.type == nullptr) {
                return rt::kInvalidNodeRef;
            }
            pairType = static_cast<TupleType *>(shape.type);
        }
        const std::array<gc_node_ref_t, 2> halves{half, halfTangent};
        return fillTupleOf(pairType, halves);
    }
    /// The tangent of a value whose type has no tangent space: the zero of its own type -- a
    /// constant for a number, the space's `zeros_like` over the value for an array.
    gc_node_ref_t discreteZeroOf(Type *type, gc_node_ref_t value) {
        if (const std::optional<slot_t> zero = camel::core::discreteZeroSlot(type)) {
            return transaction.edit().materializeStaticValue(*zero, type, 0);
        }
        if (const std::string zeroUri = camel::core::discreteZeroOperatorOf(type);
            !zeroUri.empty() && value != rt::kInvalidNodeRef) {
            const gc_node_ref_t zero = transaction.edit().addOperNode(type, nullptr, zeroUri);
            transaction.edit().setNormInputs(zero, std::span<const gc_node_ref_t>(&value, 1));
            return zero;
        }
        return rt::kInvalidNodeRef;
    }
    /// The direction a move hands a value of `type` when the value itself cannot move: the zero of
    /// the slot the **parameter law** gives it (`lift.h#liftTangentOf`), with `value` its copy (a
    /// discrete array's zero is read off its shape, an aggregate's members are read from it). The
    /// zero of its tangent space where it has one (`zeroConstantFor`), the zero of its own type
    /// for a discrete value (`discreteZeroOf`), a member-by-member construction for an aggregate
    /// whose members are mixed or have spaces, and an empty tuple where the user's gradient has no
    /// place (`string`, a function). Every capture has a direction slot (`liftedCaptureLayoutOf`),
    /// so the invalid ref here is a refusal from somewhere the lift cannot write, not a slot left
    /// out.
    gc_node_ref_t zeroDirectionOf(Type *type, gc_node_ref_t value) {
        if (type == nullptr) {
            return rt::kInvalidNodeRef;
        }
        camel::core::type::Type *const directionType = liftTangentOf(type);
        if (directionType == nullptr) {
            return rt::kInvalidNodeRef;
        }
        if (directionType->code() == TypeCode::Tuple &&
            static_cast<const camel::core::type::TupleType *>(directionType)->size() == 0) {
            return transaction.edit().materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                    ::Tuple::create(0, mm::autoSpace())),
                emptyTupleType());
        }
        gc_node_ref_t zero = zeroConstantFor(type);
        if (zero != rt::kInvalidNodeRef) {
            // `zeroConstantFor` answers at the type the machinery's tangent space has; the slot
            // is the parameter law's, and a zero of another type is not the zero this hands.
            const rt::DraftNodeHeader *const written = transaction.edit().header(zero);
            if (written != nullptr && written->dataType != nullptr &&
                written->dataType->equals(directionType)) {
                return zero;
            }
            zero = rt::kInvalidNodeRef;
        }
        if (value != rt::kInvalidNodeRef) {
            zero = zeroOfValueAtRunTime(value, type);
            if (zero != rt::kInvalidNodeRef) {
                return zero;
            }
        }
        zero = discreteZeroOf(type, value);
        if (zero != rt::kInvalidNodeRef) {
            return zero;
        }
        if (type->code() == TypeCode::Tuple || type->code() == TypeCode::Struct) {
            std::vector<gc_node_ref_t> members;
            const size_t count = camel::core::aggregateSize(type);
            members.reserve(count);
            bool complete = true;
            for (size_t j = 0; j < count && complete; ++j) {
                Type *const memberType    = camel::core::aggregateElement(type, j);
                gc_node_ref_t memberValue = rt::kInvalidNodeRef;
                if (value != rt::kInvalidNodeRef) {
                    memberValue = addRead(value, memberType, static_cast<uint32_t>(j));
                }
                const gc_node_ref_t memberZero = zeroDirectionOf(memberType, memberValue);
                complete                       = memberZero != rt::kInvalidNodeRef;
                if (complete) {
                    members.push_back(memberZero);
                }
            }
            if (complete) {
                return fillWithPayload(directionType, {}, members);
            }
        }
        return rt::kInvalidNodeRef;
    }
    /// The direction node a lifted closure hands for capture `member` of `type`
    /// (`liftedCaptureLayoutOf`): the capture's own direction where the walk has one (`tangentOf`),
    /// and the zero of the parameter law's slot otherwise (`zeroDirectionOf`). Every capture has a
    /// slot, so every capture has a direction here.
    gc_node_ref_t captureDirectionOf(gc_node_ref_t member, Type *type) {
        if (type == nullptr) {
            return rt::kInvalidNodeRef;
        }
        if (member < tangentOf.size() && tangentOf[member] != rt::kInvalidNodeRef) {
            return tangentOf[member];
        }
        return zeroDirectionOf(type, member < copyOf.size() ? copyOf[member] : rt::kInvalidNodeRef);
    }
    /// The value and the tangent of a loop's value read member by member, for a loop whose value
    /// mixes states with a tangent space and states without one: the lift carries it as the tuple
    /// of its members' lifts, and the function that answers it answers the pair of the whole.
    std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
    pairOfMixedLoopValue(gc_node_ref_t loopRef) {
        const rt::GCNode *loopFace = nodeOf(function, loopRef);
        if (loopFace == nullptr || copyOf[loopRef] == rt::kInvalidNodeRef ||
            loopFace->dataType() == nullptr ||
            loopFace->dataType()->code() != camel::core::type::TypeCode::Tuple) {
            return std::nullopt;
        }
        Type *const valueType = const_cast<Type *>(loopFace->dataType());
        if (carriageOf(valueType) != Carriage::Members) {
            return std::nullopt;
        }
        // A construction of such a tuple recorded the value and the tangent of each member it
        // lists.
        if (const auto fields = fieldsOfStructFill.find(copyOf[loopRef]);
            fields != fieldsOfStructFill.end()) {
            const LiftedShape built = liftedShapeOf(valueType);
            if (!built.pair || built.type == nullptr ||
                static_cast<const TupleType *>(built.type)->typeAt(1)->code() !=
                    camel::core::type::TypeCode::Tuple) {
                return std::nullopt;
            }
            const auto *members = static_cast<const TupleType *>(valueType);
            std::vector<gc_node_ref_t> values;
            std::vector<gc_node_ref_t> tangents;
            for (size_t j = 0; j < members->size(); ++j) {
                if (j >= fields->second.size() || fields->second[j].first == rt::kInvalidNodeRef) {
                    return std::nullopt;
                }
                Type *const memberType = const_cast<Type *>(members->typeAt(j));
                values.push_back(fields->second[j].first);
                if (interiorPairOf(memberType) != nullptr) {
                    if (fields->second[j].second == rt::kInvalidNodeRef) {
                        return std::nullopt;
                    }
                    tangents.push_back(fields->second[j].second);
                    continue;
                }
                const gc_node_ref_t zero = discreteZeroOf(memberType, values.back());
                if (zero == rt::kInvalidNodeRef) {
                    return std::nullopt;
                }
                tangents.push_back(zero);
            }
            return std::make_pair(
                fillTupleOf(valueType, values),
                fillTupleOf(
                    const_cast<Type *>(static_cast<const TupleType *>(built.type)->typeAt(1)),
                    tangents));
        }
        if (loopFace->kind != rt::GCNodeKind::Loop) {
            return std::nullopt;
        }
        Type *const lifted = mixedMemberTypeOf(valueType);
        const auto *copy   = transaction.edit().node(copyOf[loopRef]);
        if (lifted == nullptr || copy == nullptr || copy->header.dataType != lifted) {

            return std::nullopt;
        }
        const LiftedShape shape = liftedShapeOf(valueType);
        if (!shape.pair || shape.type == nullptr) {
            return std::nullopt;
        }
        const auto *pairType = static_cast<const TupleType *>(shape.type);
        if (pairType->typeAt(1)->code() != camel::core::type::TypeCode::Tuple) {
            return std::nullopt;
        }
        const auto *members  = static_cast<const TupleType *>(valueType);
        std::vector<gc_node_ref_t> values;
        std::vector<gc_node_ref_t> tangents;
        const gc_node_ref_t whole = copyOf[loopRef];
        for (size_t j = 0; j < members->size(); ++j) {
            Type *const memberType = const_cast<Type *>(members->typeAt(j));
            const gc_node_ref_t member = transaction.project(
                rt::At{.region = transaction.edit().insertRegion(), .origin = 0},
                whole,
                static_cast<uint32_t>(j));
            if (interiorPairOf(memberType) != nullptr) {
                const gc_node_ref_t half = transaction.edit().addMemberReadNode(memberType, 0);
                transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&member, 1));
                const gc_node_ref_t halfTangent =
                    transaction.edit().addMemberReadNode(memberType, 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&member, 1));
                values.push_back(half);
                tangents.push_back(halfTangent);
                continue;
            }
            values.push_back(member);
            const gc_node_ref_t zero = discreteZeroOf(memberType, member);
            if (zero == rt::kInvalidNodeRef) {
                return std::nullopt;
            }
            tangents.push_back(zero);
        }
        return std::make_pair(
            fillTupleOf(valueType, values),
            fillTupleOf(const_cast<Type *>(pairType->typeAt(1)), tangents));
    }
    gc_node_ref_t liftedValueOf(gc_node_ref_t ref, Type *type) {
        // A value the walk carries as two halves has `valueOf` for its value half, which is
        // not its lift: the lift of such a value is the pair below. `valueOf` is the lifted
        // value itself only where the value does not lift to a pair (a function, a tuple that
        // lifts by component).
        const LiftedShape shape = type != nullptr ? liftedShapeOf(type) : LiftedShape{};
        // The node the walk holds for a function-typed value is the value's lifted self when this
        // lift made it so (`liftedSelves`) -- a lifted parameter's port, a lifted call's answer, a
        // lifted operator's answer, a closure the lifted computation made. A node the lift copied
        // at the **source** type (a port of the source code, a constant) is not, and the lift the
        // law answers for it is made below. The node's type does not decide it: a node's type is
        // the source's or the lift's whoever made the node.
        const auto isLiftedSelf = [&](gc_node_ref_t held) {
            if (type == nullptr || type->code() != TypeCode::Function) {
                return false;
            }
            return liftedSelfOf(held) != rt::kInvalidNodeRef;
        };
        if (valueOf[ref] != rt::kInvalidNodeRef && !shape.pair) {
            if (type != nullptr && type->code() == TypeCode::Function) {
                if (isLiftedSelf(valueOf[ref])) {
                    return valueOf[ref];
                }
            } else {
                return valueOf[ref];
            }
        }
        if (copyOf[ref] != rt::kInvalidNodeRef && !shape.pair && isLiftedSelf(copyOf[ref])) {
            return copyOf[ref];
        }
        if (copyOf[ref] == rt::kInvalidNodeRef || type == nullptr) {
            return rt::kInvalidNodeRef;
        }
        if (shape.type == nullptr) {
            // The law answers nothing for this type: the value is carried as it stands.
            return copyOf[ref];
        }
        // A closure this body makes (`Bind` of its code): the law lifts it as its code with the
        // captures moving, and the value the lift hands on is that lifted closure (`shape.type`),
        // not the source closure the body made. The lift is written where the value stands: a
        // lifted graph's exit closure, the argument a lifted callee's function-typed port takes.
        if (const std::optional<gc_node_ref_t> bound = liftedBindOf(ref, shape.type)) {
            return *bound;
        }
        if (shape.pair) {
            // The pair's value leg is the node's **value**: the projection the walk made for
            // it, or -- where the walk made none because the node is carried whole -- the copy
            // itself, when the copy's type is the value's type (a loop state port's copy is the
            // pair, not the value, and is not usable here). A leg this cannot supply is not
            // written as a hole: the answer is invalid and the caller refuses, because a fill
            // with an empty member is a graph the encoder rejects far from here.
            gc_node_ref_t valueLeg = valueOf[ref];
            if (valueLeg == rt::kInvalidNodeRef && copyOf[ref] != rt::kInvalidNodeRef) {
                const auto *copiedNode = transaction.edit().node(copyOf[ref]);
                if (copiedNode != nullptr && copiedNode->header.dataType == type) {
                    valueLeg = copyOf[ref];
                }
            }
            // A value whose type has no tangent space of its own is at the boundary a pair
            // with the zero of its own type (`liftTangentOf`: a number, a boolean, a discrete
            // array). An interior copy that never carried a direction -- a loop state port
            // passed on unchanged -- still has that zero, written here from the value the
            // pair holds. A value that does move and has no tangent computed stays absent:
            // nothing is invented in the place of a derivative nobody computed.
            gc_node_ref_t tangent = tangentOf[ref];
            if (tangent == rt::kInvalidNodeRef && valueLeg != rt::kInvalidNodeRef &&
                !camel::core::tangentSpaceOf(type).hasSpace() &&
                !camel::core::hasPartialTangent(type)) {
                tangent = discreteZeroOf(type, valueLeg);
            }
            if (valueLeg == rt::kInvalidNodeRef || tangent == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            return liftedPair(type, valueLeg, tangent);
        }
        if (type->code() != camel::core::type::TypeCode::Function) {
            // A tuple that lifts by component: the node the walk made for it *is* the lifted
            // value, and its members were built by this same function.
            return copyOf[ref];
        }
        // A function's lifted self: the operator applied to `v`. Its type is the **answer** the
        // operator hands on, `Lift<F>` (`shape.type`), and not the operator's own signature
        // `(f: F) => Lift<F>`: `jvp::<F>(f: F): Jvp<F>` is a declaration whose result is what a
        // reader of this node reads, and a graph that hands this value on declares `Lift<F>`
        // too (`split`'s value half, a lifted graph whose exit is a closure). The signature is
        // `liftedOperatorType`'s, and it types the operator *before* it is applied -- a
        // different node from this one.
        if (shape.type == nullptr) {
            return rt::kInvalidNodeRef;
        }
        // A closure of no ordinary parameter has no `jvp` application of its own: the operator's
        // signature is `liftSignature(F, 0)`, refused for a code of no parameter, while the type
        // the lift law answers for a function is the **captures-moving** lift (`lift.h`), written
        // where the lifted computation makes the closure (a fill, a call's answer, a member). A
        // zero-parameter closure that is not already the lifted one (it is a parameter, a constant
        // or a non-moving fill) is therefore carried as it stands, which is what its callers read:
        // a call of it with no direction through a `with` is a constant of this lift, and one
        // whose capture moves is the fill that already carries the lifted closure.
        if (tt::as_ptr<camel::core::type::FunctionType>(type)->normTypesCount() == 0) {
            // The law still lifts such a closure -- as its code with the captures moving
            // (`shape.type`, `liftSignature` with `kMovingCaptures`, the `Jvp<F>` label the type
            // carries) -- and that is the type a lifted callee's function-typed port takes. Where
            // the lift was handed the closure value itself, the captured function's code is
            // readable (`capturedFunctionOf`) and its lift is bound over the captures the value
            // carries (`liftedCapturedFunction`, as where a call goes through it); a parameter or
            // a non-moving fill already holds the lifted port and travels as it stands.
            if (shape.type != nullptr) {
                if (const ::Function *member = capturedFunctionOf(ref)) {
                    if (const std::optional<gc_node_ref_t> bound =
                            liftedCapturedFunction(member, shape.type)) {
                        return *bound;
                    }
                }
                // A function value the body holds as a DATA constant of function type: the
                // constant's own value names its code graph, and the law lifts that code with
                // the captures moving -- the lifted self a lifted callee's port takes
                // (`liftSignature`, `liftedCapturedFunction`).
                if (const ::Function *member = constantFunctionOf(ref)) {
                    if (const std::optional<gc_node_ref_t> bound =
                            liftedCapturedFunction(member, shape.type)) {
                        return *bound;
                    }
                }
            }
            return copyOf[ref];
        }
        // A DATA constant of function type names its code graph here: the law lifts that code
        // with the captures moving, as it does for a captured function value, and binds it over
        // the captures the value carries. The run-time operator's answer lifts the code it reads
        // at the source closure type, which is not the lifted self the law states.
        if (const ::Function *member = constantFunctionOf(ref)) {
            if (const std::optional<gc_node_ref_t> bound =
                    liftedCapturedFunction(member, shape.type)) {
                return *bound;
            }
        }
        const gc_node_ref_t made =
            transaction.edit().addOperNode(shape.type, nullptr, "transforms:jvp");
        liftedSelves.insert(made);
        const gc_node_ref_t operand = copyOf[ref];
        transaction.edit().setNormInputs(made, std::span<const gc_node_ref_t>(&operand, 1));
        return made;
    }
    gc_node_ref_t liftedLoopBodyResult(
        gc_node_ref_t exit, size_t collectionCount, size_t stateCount, bool liftCollections) {
        Type *exitType = valueTypeOf(exit);
        if (exitType == nullptr) {
            const rt::GCNode *exitFace = nodeOf(function, exit);
            exitType = exitFace != nullptr ? const_cast<Type *>(exitFace->dataType()) : nullptr;
        }
        if (exitType == nullptr || exitType->code() != camel::core::type::TypeCode::Tuple) {
            return rt::kInvalidNodeRef;
        }
        const auto *tuple = static_cast<const TupleType *>(exitType);
        if (tuple->size() != stateCount + collectionCount) {
            return rt::kInvalidNodeRef;
        }
        const gc_node_ref_t exitCopy    = copyOf[exit];
        const gc_node_ref_t exitTangent = tangentOf[exit];
        if (exitCopy == rt::kInvalidNodeRef) {
            return rt::kInvalidNodeRef;
        }
        // The body's result is read one member at a time, at each member's own lifted shape: a
        // member with a pair is inside it as that pair -- the Fill lifts each member at its own
        // shape (`NodeCase::Fill`), so both halves are projections of the same node -- and a
        // member with no tangent space is spliced back as it stands, which is what the loop's
        // value type says of it too. A body whose result carries the iterator (`int..`) has no
        // tuple-level tangent at all, and needs none: nothing here asks for one.
        // The copy is a node of the graph being written, so its type is read there: reading it
        // from the source graph at the same number answers about another node.
        const rt::DraftNodeHeader *exitCopyHeader = transaction.edit().header(exitCopy);
        Type *exitCopyType =
            exitCopyHeader != nullptr ? const_cast<Type *>(exitCopyHeader->dataType) : nullptr;
        // The copy has pairs when it was written with a pair for each state that has one. A
        // tuple of values that lifts as a whole (a struct state) is copied as the plain tuple
        // and its tangent is the tuple of the tangents, which is the other reading below.
        bool copyHasPairs = exitCopyType != nullptr &&
                            exitCopyType->code() == camel::core::type::TypeCode::Tuple &&
                            static_cast<TupleType *>(exitCopyType)->size() == tuple->size();
        for (size_t j = 0; copyHasPairs && j < stateCount; ++j) {
            if (TupleType *statePair = interiorPairOf(tuple->typeAt(j)); statePair != nullptr) {
                const Type *held = static_cast<TupleType *>(exitCopyType)->typeAt(j);
                copyHasPairs     = held == statePair || statePair->equals(const_cast<Type *>(held));
            }
        }
        Type *liftedType =
            liftedLoopValueType(exitType, collectionCount, stateCount, liftCollections);
        if (liftedType == nullptr || liftedType->code() != camel::core::type::TypeCode::Tuple) {
            return rt::kInvalidNodeRef;
        }
        std::vector<gc_node_ref_t> members;
        members.reserve(tuple->size());
        for (size_t j = 0; j < stateCount; ++j) {
            const auto filled = membersOfFill.find(exitCopy);
            const gc_node_ref_t filledMember =
                copyHasPairs && filled != membersOfFill.end() && j < filled->second.size()
                    ? filled->second[j]
                    : rt::kInvalidNodeRef;
            // The member the fill was written with is already the lifted member -- the pair
            // built from the member's value and tangent nodes, or the value itself -- so it is
            // used as it stands: projecting the fill instead would make a member read the other
            // members, and the value half of the cut would read a tangent.
            if (filledMember != rt::kInvalidNodeRef &&
                interiorPairOf(tuple->typeAt(j)) != nullptr) {
                members.push_back(filledMember);
                continue;
            }
            if (interiorPairOf(tuple->typeAt(j)) == nullptr) {
                Type *const stateType = tuple->typeAt(j);
                // A state with no tangent space of its own is carried by the lifted body's
                // result as the plain value (`liftedLoopValueType`). A fill whose tuple lifts
                // by component writes each member at its boundary shape, where a state the
                // law pairs with a typed zero holds the pair `(value, zero)`; the state the
                // loop carries is that pair's value half.
                if (filledMember != rt::kInvalidNodeRef) {
                    const rt::DraftNodeHeader *memberHeader =
                        transaction.edit().header(filledMember);
                    Type *memberType = memberHeader != nullptr
                                           ? const_cast<Type *>(memberHeader->dataType)
                                           : nullptr;
                    if (memberType != nullptr &&
                        memberType->code() == camel::core::type::TypeCode::Tuple &&
                        static_cast<TupleType *>(memberType)->size() == 2 &&
                        static_cast<TupleType *>(memberType)->typeAt(0) == stateType) {
                        const gc_node_ref_t valueHalf = transaction.edit().addMemberReadNode(
                            stateType,
                            static_cast<uint32_t>(0));
                        transaction.edit().setNormInputs(
                            valueHalf,
                            std::span<const gc_node_ref_t>(&filledMember, 1));
                        members.push_back(valueHalf);
                        continue;
                    }
                    members.push_back(filledMember);
                    continue;
                }
                const gc_node_ref_t half =
                    transaction.edit().addMemberReadNode(stateType, static_cast<uint32_t>(j));
                transaction.edit().setNormInputs(
                    half,
                    std::span<const gc_node_ref_t>(&exitCopy, 1));
                members.push_back(half);
                continue;
            }
            if (copyHasPairs) {
                TupleType *pairType = interiorPairOf(tuple->typeAt(j));
                const gc_node_ref_t held =
                    transaction.edit().addMemberReadNode(pairType, static_cast<uint32_t>(j));
                transaction.edit().setNormInputs(
                    held,
                    std::span<const gc_node_ref_t>(&exitCopy, 1));
                const gc_node_ref_t half = transaction.edit().addMemberReadNode(
                    pairType->typeAt(0),
                    static_cast<uint32_t>(0));
                transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&held, 1));
                const gc_node_ref_t halfTangent = transaction.edit().addMemberReadNode(
                    pairType->typeAt(1),
                    static_cast<uint32_t>(1));
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&held, 1));
                members.push_back(liftedPair(tuple->typeAt(j), half, halfTangent));
                continue;
            }
            if (exitTangent == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            const gc_node_ref_t half =
                transaction.edit().addMemberReadNode(tuple->typeAt(j), static_cast<uint32_t>(j));
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&exitCopy, 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(tuple->typeAt(j), static_cast<uint32_t>(j));
            transaction.edit().setNormInputs(
                halfTangent,
                std::span<const gc_node_ref_t>(&exitTangent, 1));
            members.push_back(liftedPair(tuple->typeAt(j), half, halfTangent));
        }
        std::vector<gc_node_ref_t> collectedTangents;
        for (size_t c = 0; c < collectionCount; ++c) {
            const size_t index = stateCount + c;
            if (liftCollections) {
                // The member the body collects and its tangent: the halves of the pair the
                // fill was written with, or the same place of the value tuple and of the
                // tangent tuple.
                TupleType *memberPair = interiorPairOf(tuple->typeAt(index));
                gc_node_ref_t value   = rt::kInvalidNodeRef;
                gc_node_ref_t tangent = rt::kInvalidNodeRef;
                const auto filled     = membersOfFill.find(exitCopy);
                // The member the fill was written with is the pair only when it was lifted as
                // one; a plain member is read from the value tuple and the tangent tuple.
                const bool filledPair =
                    memberPair != nullptr && filled != membersOfFill.end() &&
                    index < filled->second.size() && filled->second[index] != rt::kInvalidNodeRef &&
                    transaction.edit().header(filled->second[index]) != nullptr &&
                    transaction.edit().header(filled->second[index])->dataType != nullptr &&
                    (transaction.edit().header(filled->second[index])->dataType == memberPair ||
                     memberPair->equals(
                         const_cast<Type *>(
                             transaction.edit().header(filled->second[index])->dataType)));
                if (filledPair) {
                    value = transaction.edit().addMemberReadNode(memberPair->typeAt(0), 0);
                    transaction.edit().setNormInputs(
                        value,
                        std::span<const gc_node_ref_t>(&filled->second[index], 1));
                    tangent = transaction.edit().addMemberReadNode(memberPair->typeAt(1), 1);
                    transaction.edit().setNormInputs(
                        tangent,
                        std::span<const gc_node_ref_t>(&filled->second[index], 1));
                } else if (memberPair != nullptr && exitTangent != rt::kInvalidNodeRef) {
                    value = transaction.edit().addMemberReadNode(
                        tuple->typeAt(index),
                        static_cast<uint32_t>(index));
                    transaction.edit().setNormInputs(
                        value,
                        std::span<const gc_node_ref_t>(&exitCopy, 1));
                    tangent = transaction.edit().addMemberReadNode(
                        memberPair->typeAt(1),
                        static_cast<uint32_t>(index));
                    transaction.edit().setNormInputs(
                        tangent,
                        std::span<const gc_node_ref_t>(&exitTangent, 1));
                }
                if (value == rt::kInvalidNodeRef || tangent == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                members.push_back(value);
                collectedTangents.push_back(tangent);
                continue;
            }
            // The body's collection is written at the shape the walk gave it. A terminal
            // loop keeps only its value: the walk still writes a member with a tangent as
            // its pair, so the value half is projected and the tangent half is left out.
            Type *memberType                 = tuple->typeAt(index);
            const gc_node_ref_t filledMember = [&]() -> gc_node_ref_t {
                if (const auto filled = membersOfFill.find(exitCopy);
                    filled != membersOfFill.end() && index < filled->second.size()) {
                    return filled->second[index];
                }
                return rt::kInvalidNodeRef;
            }();
            const gc_node_ref_t kept = [&]() -> gc_node_ref_t {
                const gc_node_ref_t held =
                    filledMember != rt::kInvalidNodeRef ? filledMember : [&]() -> gc_node_ref_t {
                    const rt::DraftNodeHeader *copyHeader = transaction.edit().header(exitCopy);
                    Type *copyType =
                        copyHeader != nullptr ? const_cast<Type *>(copyHeader->dataType) : nullptr;
                    const auto *copyTuple =
                        copyType != nullptr &&
                                copyType->code() == camel::core::type::TypeCode::Tuple &&
                                static_cast<const TupleType *>(copyType)->size() > index
                            ? static_cast<const TupleType *>(copyType)
                            : nullptr;
                    if (copyTuple == nullptr) {
                        return rt::kInvalidNodeRef;
                    }
                    const gc_node_ref_t read = transaction.edit().addMemberReadNode(
                        const_cast<Type *>(copyTuple->typeAt(index)),
                        static_cast<uint32_t>(index));
                    transaction.edit().setNormInputs(
                        read,
                        std::span<const gc_node_ref_t>(&exitCopy, 1));
                    return read;
                }();
                if (held == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                const rt::DraftNodeHeader *heldHeader = transaction.edit().header(held);
                Type *heldType =
                    heldHeader != nullptr ? const_cast<Type *>(heldHeader->dataType) : nullptr;
                TupleType *memberPair = interiorPairOf(memberType);
                if (memberPair != nullptr && heldType != nullptr &&
                    (heldType == memberPair || memberPair->equals(heldType))) {
                    return addRead(held, memberPair->typeAt(0), 0);
                }
                return held;
            }();
            if (kept == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            members.push_back(kept);
        }
        members.insert(members.end(), collectedTangents.begin(), collectedTangents.end());
        return fillTupleOf(liftedType, members);
    }
    /// The sequence question a call asks, read the way the terminal-reader classification reads
    /// it: an operator states it on its record, a function with a body on its program fact. A call
    /// that asks no such question answers `None`.
    camel::core::SequenceUse terminalReaderUse(gc_node_ref_t ref) {
        const rt::GCNode *node = nodeOf(function, ref);
        if (node == nullptr) {
            return camel::core::SequenceUse::None;
        }
        if (node->kind == rt::GCNodeKind::Oper) {
            const auto *oper = nodeBodyOrNull<rt::GCOperBody>(function, ref);
            if (oper == nullptr) {
                return camel::core::SequenceUse::None;
            }
            return camel::core::OperatorTable::instance().sequenceUseOf(oper->oper);
        }
        if (node->kind == rt::GCNodeKind::Func) {
            const camel::runtime::Program *const graphProgram = programOfGraph();
            if (graphProgram == nullptr || !sequenceFacts.has_value()) {
                return camel::core::SequenceUse::None;
            }
            const rt::GCGraph *calleeGraph = calleeGraphOf(function, graphProgram, ref);
            if (calleeGraph == nullptr) {
                return camel::core::SequenceUse::None;
            }
            return sequenceFacts->of(*calleeGraph);
        }
        return camel::core::SequenceUse::None;
    }
    /// A call of a reader whose question only a final state and a count can answer. Its callee's
    /// own lift would ask for a tangent of the collection the call never builds; the reader is
    /// lifted at the call instead, so the callee is left for that call to handle.
    bool terminalReaderCall(gc_node_ref_t ref) {
        const camel::core::SequenceUse use = terminalReaderUse(ref);
        if (use != camel::core::SequenceUse::Last && use != camel::core::SequenceUse::LastOr &&
            use != camel::core::SequenceUse::Count) {
            return false;
        }
        return !function.normInputsOf(ref).empty();
    }
    /// The lifted type a loop state has in the terminal record's first member: the state's interior
    /// pair when it has one, its tuple of member lifts when it is carried member by member, and the
    /// state itself otherwise.
    Type *terminalStateTypeOf(Type *stateType) {
        if (TupleType *pair = interiorPairOf(stateType); pair != nullptr) {
            return static_cast<Type *>(pair);
        }
        if (Type *members = mixedMemberTypeOf(stateType); members != nullptr) {
            return members;
        }
        return stateType;
    }
    /// The state types of a loop whose value is a delivered sequence, in the shape the loop's body
    /// result writes them: a stream's element/terminal state, a collection tuple's leading state
    /// components, or the whole value of a loop that collects nothing.
    std::vector<Type *>
    terminalLoopStateTypes(Type *valueType, size_t stateCount, size_t collectionCount) {
        std::vector<Type *> states;
        if (valueType == nullptr || stateCount == 0) {
            return states;
        }
        if (valueType->code() == camel::core::type::TypeCode::Stream) {
            const auto *stream = static_cast<const StreamType *>(valueType);
            Type *stateValue   = const_cast<Type *>(stream->terminalType());
            if (stateValue == nullptr) {
                stateValue = const_cast<Type *>(stream->elemType());
            }
            if (stateValue == nullptr) {
                return states;
            }
            if (stateCount == 1) {
                states.push_back(stateValue);
                return states;
            }
            if (stateValue->code() != camel::core::type::TypeCode::Tuple) {
                return {};
            }
            const auto *tuple = static_cast<const TupleType *>(stateValue);
            if (tuple->size() != stateCount) {
                return {};
            }
            for (size_t j = 0; j < stateCount; ++j) {
                states.push_back(const_cast<Type *>(tuple->typeAt(j)));
            }
            return states;
        }
        if (stateCount == 1 && collectionCount == 0) {
            states.push_back(valueType);
            return states;
        }
        if (valueType->code() != camel::core::type::TypeCode::Tuple) {
            return states;
        }
        const auto *tuple = static_cast<const TupleType *>(valueType);
        if (tuple->size() != stateCount + collectionCount &&
            !(collectionCount == 0 && tuple->size() == stateCount)) {
            return states;
        }
        for (size_t j = 0; j < stateCount; ++j) {
            states.push_back(const_cast<Type *>(tuple->typeAt(j)));
        }
        return states;
    }
    /// Whether a loop's terminal readers are all in the set this lift writes, and whether its state
    /// components are untouched. A reader of the first position is left for its own lift, and a
    /// state component read after the loop still wants the collected states, which the record does
    /// not hold. The classifier already said every sequence use is terminal.
    bool terminalSequenceUsesLiftable(gc_node_ref_t loopRef, size_t stateCount, Type *valueType) {
        const bool streamLoop =
            valueType != nullptr && valueType->code() == camel::core::type::TypeCode::Stream;
        bool sawReader                           = false;
        std::function<bool(gc_node_ref_t)> visit = [&](gc_node_ref_t value) -> bool {
            bool any = false;
            for (gc_node_ref_t user = 0; user < function.nodeCount(); ++user) {
                const rt::GCNode *node = nodeOf(function, user);
                if (node == nullptr || node->kind == rt::GCNodeKind::Dead) {
                    continue;
                }
                const auto norm      = function.normInputsOf(user);
                const auto with      = function.withInputsOf(user);
                const bool asNormal  = std::find(norm.begin(), norm.end(), value) != norm.end();
                const bool asCapture = std::find(with.begin(), with.end(), value) != with.end();
                if (!asNormal && !asCapture) {
                    continue;
                }
                any = true;
                if (asCapture) {
                    return false;
                }
                const camel::core::SequenceUse use = terminalReaderUse(user);
                if (use != camel::core::SequenceUse::None) {
                    if (norm.empty() || norm.front() != value) {
                        return false;
                    }
                    if (use != camel::core::SequenceUse::Last &&
                        use != camel::core::SequenceUse::LastOr &&
                        use != camel::core::SequenceUse::Count) {
                        return false;
                    }
                    sawReader = true;
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Gate) {
                    if (!visit(user)) {
                        return false;
                    }
                    continue;
                }
                if (const auto read = memberReadOf(function, user);
                    read.has_value() && read->kind == rt::MemberKind::TupleIndex &&
                    read->value == value) {
                    if (value == loopRef) {
                        if (streamLoop || read->place < stateCount) {
                            // A state component's reader needs the collected states, not the
                            // record's final state.
                            return false;
                        }
                    }
                    if (!visit(user)) {
                        return false;
                    }
                    continue;
                }
                return false;
            }
            return any;
        };
        return visit(loopRef) && sawReader;
    }
    bool terminalLoopLiftable(
        gc_node_ref_t loopRef, Type *valueType, size_t stateCount, size_t collectionCount) {
        const camel::runtime::Program *const graphProgram = programOfGraph();
        if (!sequenceFacts.has_value() || graphProgram == nullptr || stateCount == 0 ||
            valueType == nullptr) {
            return false;
        }
        if (valueType->code() == camel::core::type::TypeCode::Tuple) {
            const auto *tuple = static_cast<const TupleType *>(valueType);
            for (size_t j = 0; j < tuple->size(); ++j) {
                if (tuple->typeAt(j) != nullptr &&
                    tuple->typeAt(j)->code() == camel::core::type::TypeCode::Stream) {
                    // A stream component among the state slots is a stream consumer this lift
                    // does not take; the classifier sees it, the record cannot carry it.
                    return false;
                }
            }
        }
        if (!rt::terminal_readers_detail::loopDeliveredSequenceIsTerminal(
                function,
                graphProgram,
                *sequenceFacts,
                loopRef)) {
            return false;
        }
        const std::vector<Type *> stateTypes =
            terminalLoopStateTypes(valueType, stateCount, collectionCount);
        if (stateTypes.size() != stateCount) {
            return false;
        }
        for (Type *stateType : stateTypes) {
            if (stateType == nullptr) {
                return false;
            }
            if (interiorPairOf(stateType) == nullptr) {
                if (mixedMemberTypeOf(stateType) != nullptr) {
                    // A state carried member by member is not a pair the body's result writes
                    // beside the other states.
                    return false;
                }
                if ((stateType->code() == camel::core::type::TypeCode::Tuple ||
                     stateType->code() == camel::core::type::TypeCode::Struct) &&
                    !camel::core::discreteZeroSlot(stateType).has_value() &&
                    camel::core::discreteZeroOperatorOf(stateType).empty()) {
                    // No tangent pair and no zero this lift can write for the state: the
                    // terminal record would need a tangent it cannot build.
                    return false;
                }
            }
        }
        return terminalSequenceUsesLiftable(loopRef, stateCount, valueType);
    }
    gc_node_ref_t addRead(gc_node_ref_t whole, Type *type, uint32_t index) {
        const gc_node_ref_t node = transaction.edit().addMemberReadNode(type, index);
        transaction.edit().setNormInputs(node, std::span<const gc_node_ref_t>(&whole, 1));
        return node;
    }
    /// The value and tangent of a tuple or struct whose lifted form is the tuple of its members'
    /// lifts. The terminal record's first member has this shape when the loop's state is several
    /// states (the terminal is the tuple of them) or one aggregate carried member by member.
    std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
    pairOfAggregateMembers(Type *valueType, gc_node_ref_t whole) {
        if (valueType == nullptr || (valueType->code() != camel::core::type::TypeCode::Tuple &&
                                     valueType->code() != camel::core::type::TypeCode::Struct)) {
            return std::nullopt;
        }
        const LiftedShape shape = liftedShapeOf(valueType);
        if (!shape.pair || shape.type == nullptr) {
            return std::nullopt;
        }
        const size_t memberCount          = camel::core::aggregateSize(valueType);
        const rt::DraftNodeHeader *header = transaction.edit().header(whole);
        Type *wholeType = header != nullptr ? const_cast<Type *>(header->dataType) : nullptr;
        if (wholeType == nullptr || wholeType->code() != camel::core::type::TypeCode::Tuple ||
            camel::core::aggregateSize(wholeType) != memberCount) {
            // The members are read by their number, which only a tuple answers with the number
            // the struct field carries; a struct whole is read by key elsewhere.
            return std::nullopt;
        }
        std::vector<gc_node_ref_t> values;
        std::vector<gc_node_ref_t> tangents;
        values.reserve(memberCount);
        tangents.reserve(memberCount);
        for (size_t j = 0; j < memberCount; ++j) {
            Type *memberType = camel::core::aggregateElement(valueType, j);
            Type *liftedType = camel::core::aggregateElement(wholeType, j);
            if (memberType == nullptr || liftedType == nullptr) {
                return std::nullopt;
            }
            const gc_node_ref_t member = addRead(whole, liftedType, static_cast<uint32_t>(j));
            if (TupleType *pair = interiorPairOf(memberType); pair != nullptr) {
                values.push_back(addRead(member, pair->typeAt(0), 0));
                tangents.push_back(addRead(member, pair->typeAt(1), 1));
                continue;
            }
            values.push_back(member);
            const gc_node_ref_t zero = discreteZeroOf(memberType, member);
            if (zero == rt::kInvalidNodeRef) {
                return std::nullopt;
            }
            tangents.push_back(zero);
        }
        const auto *shapePair = static_cast<const TupleType *>(shape.type);
        Type *tangentType     = const_cast<Type *>(shapePair->typeAt(1));
        if (tangentType == nullptr ||
            (tangentType->code() != camel::core::type::TypeCode::Tuple &&
             tangentType->code() != camel::core::type::TypeCode::Struct) ||
            camel::core::aggregateSize(tangentType) != memberCount) {
            return std::nullopt;
        }
        Type *valueNodeType = const_cast<Type *>(shapePair->typeAt(0));
        const bool valueNodeIsAggregate =
            valueNodeType != nullptr &&
            (valueNodeType->code() == camel::core::type::TypeCode::Tuple ||
             valueNodeType->code() == camel::core::type::TypeCode::Struct) &&
            camel::core::aggregateSize(valueNodeType) == memberCount;
        const gc_node_ref_t valueNode =
            fillTupleOf(valueNodeIsAggregate ? valueNodeType : valueType, values);
        const gc_node_ref_t tangentNode = fillTupleOf(tangentType, tangents);
        if (valueNode == rt::kInvalidNodeRef || tangentNode == rt::kInvalidNodeRef) {
            return std::nullopt;
        }
        return std::make_pair(valueNode, tangentNode);
    }
    /// The value a tuple with no tangent space of its own has at the boundary: its shape is the
    /// tuple of its members' lifts (`liftedShapeOf`), and a member the law pairs with a typed zero
    /// holds `(value, zero)` there. `whole` is the same tuple in the interior form -- the members
    /// as the loop carries them, a member with an interior pair already paired -- and the answer
    /// is `Lift<T>`: the members read out of it, each at its own boundary lift.
    std::optional<gc_node_ref_t> liftedBoundaryOfMembers(gc_node_ref_t whole, Type *valueType) {
        if (whole == rt::kInvalidNodeRef || valueType == nullptr ||
            (valueType->code() != camel::core::type::TypeCode::Tuple &&
             valueType->code() != camel::core::type::TypeCode::Struct)) {
            return std::nullopt;
        }
        const LiftedShape shape = liftedShapeOf(valueType);
        if (shape.pair || shape.type == nullptr ||
            shape.type->code() != camel::core::type::TypeCode::Tuple) {
            return std::nullopt;
        }
        const auto *boundary = static_cast<const TupleType *>(shape.type);
        const size_t count   = camel::core::aggregateSize(valueType);
        if (boundary->size() != count) {
            return std::nullopt;
        }
        const rt::DraftNodeHeader *header = transaction.edit().header(whole);
        Type *wholeType = header != nullptr ? const_cast<Type *>(header->dataType) : nullptr;
        if (wholeType == nullptr || wholeType->code() != camel::core::type::TypeCode::Tuple ||
            static_cast<const TupleType *>(wholeType)->size() != count) {
            return std::nullopt;
        }
        std::vector<gc_node_ref_t> members;
        members.reserve(count);
        for (size_t j = 0; j < count; ++j) {
            Type *const memberType = camel::core::aggregateElement(valueType, j);
            Type *const heldType   = static_cast<const TupleType *>(wholeType)->typeAt(j);
            Type *const wantedType = boundary->typeAt(j);
            if (memberType == nullptr || heldType == nullptr || wantedType == nullptr) {
                return std::nullopt;
            }
            const gc_node_ref_t held =
                addRead(whole, const_cast<Type *>(heldType), static_cast<uint32_t>(j));
            if (TupleType *const interiorPair = interiorPairOf(memberType);
                interiorPair != nullptr) {
                if (heldType == wantedType || interiorPair->equals(const_cast<Type *>(heldType))) {
                    members.push_back(held);
                    continue;
                }
                const gc_node_ref_t value =
                    addRead(held, const_cast<Type *>(interiorPair->typeAt(0)), 0);
                const gc_node_ref_t tangent =
                    addRead(held, const_cast<Type *>(interiorPair->typeAt(1)), 1);
                members.push_back(liftedPair(memberType, value, tangent));
                continue;
            }
            if (heldType == wantedType) {
                // A member the law carries as it stands: no pair at the boundary either.
                members.push_back(held);
                continue;
            }
            const gc_node_ref_t zero = discreteZeroOf(memberType, held);
            if (zero == rt::kInvalidNodeRef) {
                return std::nullopt;
            }
            members.push_back(liftedPair(memberType, held, zero));
        }
        return fillTupleOf(const_cast<Type *>(shape.type), members);
    }
    /// The lifted boundary value (`Lift<T>`) of a source node: the pair for a paired type, the
    /// lifted value for one that lifts by component. A tuple carried member by member is converted
    /// from its tuple of member lifts.
    std::optional<gc_node_ref_t> liftedBoundaryValue(gc_node_ref_t source, Type *type) {
        if (source == rt::kInvalidNodeRef || source >= function.nodeCount() || type == nullptr) {
            return std::nullopt;
        }
        const LiftedShape shape = liftedShapeOf(type);
        if (shape.type == nullptr) {
            return copyOf[source] != rt::kInvalidNodeRef
                       ? std::optional<gc_node_ref_t>(copyOf[source])
                       : std::nullopt;
        }
        if (!shape.pair) {
            const gc_node_ref_t via = liftedValueOf(source, type);
            if (via != rt::kInvalidNodeRef) {
                return via;
            }
            if (copyOf[source] != rt::kInvalidNodeRef) {
                const auto *header = transaction.edit().header(copyOf[source]);
                if (header != nullptr && header->dataType == shape.type) {
                    return copyOf[source];
                }
            }
            return std::nullopt;
        }
        const gc_node_ref_t via = liftedValueOf(source, type);
        if (via != rt::kInvalidNodeRef) {
            return via;
        }
        if ((type->code() == camel::core::type::TypeCode::Tuple ||
             type->code() == camel::core::type::TypeCode::Struct) &&
            copyOf[source] != rt::kInvalidNodeRef) {
            // A fill of a value carried member by member recorded the value and the tangent of
            // each field. Read the boundary pair from those fields: reading it back through the
            // fill's paired members would make the value depend on the tangent half.
            if (const auto mixed = pairOfMixedLoopValue(source); mixed.has_value()) {
                const gc_node_ref_t paired = liftedPair(type, mixed->first, mixed->second);
                if (paired != rt::kInvalidNodeRef) {
                    return paired;
                }
            }
            if (const auto parts = pairOfAggregateMembers(type, copyOf[source]);
                parts.has_value()) {
                const gc_node_ref_t paired = liftedPair(type, parts->first, parts->second);
                if (paired != rt::kInvalidNodeRef) {
                    return paired;
                }
            }
        }
        const gc_node_ref_t value =
            valueOf[source] != rt::kInvalidNodeRef ? valueOf[source] : copyOf[source];
        if (value == rt::kInvalidNodeRef) {
            return std::nullopt;
        }
        const gc_node_ref_t tangent = tangentOf[source] != rt::kInvalidNodeRef
                                          ? tangentOf[source]
                                          : discreteZeroOf(type, value);
        if (tangent == rt::kInvalidNodeRef) {
            return std::nullopt;
        }
        const gc_node_ref_t paired = liftedPair(type, value, tangent);
        return paired != rt::kInvalidNodeRef ? std::optional<gc_node_ref_t>(paired) : std::nullopt;
    }
    bool terminalLoopSourceOf(gc_node_ref_t value, TerminalLoop &info) {
        if (value == rt::kInvalidNodeRef || value >= function.nodeCount()) {
            return false;
        }
        const gc_node_ref_t forwarded = rt::valueBehindGates(function, value);
        if (const auto at = terminalLoops.find(forwarded); at != terminalLoops.end()) {
            info = at->second;
            return true;
        }
        const auto read = memberReadOf(function, forwarded);
        if (read.has_value() && read->kind == rt::MemberKind::TupleIndex) {
            const gc_node_ref_t base = rt::valueBehindGates(function, read->value);
            if (const auto at = terminalLoops.find(base);
                at != terminalLoops.end() &&
                static_cast<size_t>(read->place) >= at->second.sequenceStart) {
                info = at->second;
                return true;
            }
        }
        return false;
    }
    gc_node_ref_t intEqualsZero(gc_node_ref_t value) {
        const gc_node_ref_t zero = transaction.edit().materializeStaticValue(
            camel::core::rtdata::toSlot<int64_t>(0),
            Type::Int64());
        const gc_node_ref_t eq =
            transaction.edit().addOperNode(Type::Bool(), nullptr, camel::core::uri::EqualsInt64);
        const std::array<gc_node_ref_t, 2> operands{value, zero};
        transaction.edit().setNormInputs(eq, operands);
        return eq;
    }
    gc_node_ref_t terminalLastFault() {
        const auto text = [&](std::string_view value) {
            return transaction.edit().materializeStaticValue(
                camel::core::rtdata::toSlot<::String *>(
                    ::String::from(std::string(value), mm::autoSpace())),
                Type::String());
        };
        const std::array<gc_node_ref_t, 2> said{
            text("IndexOutOfRange"),
            text("the loop delivered no value")};
        const gc_node_ref_t fault =
            transaction.edit().addOperNode(Type::Never(), nullptr, camel::core::kFailOperatorUri);
        transaction.edit().setNormInputs(fault, said);
        return fault;
    }
    gc_node_ref_t terminalBranch(
        gc_node_ref_t condition, const std::function<gc_node_ref_t()> &whenTrue,
        const std::function<gc_node_ref_t()> &whenFalse, Type *resultType, uint32_t region) {
        const uint32_t outer = region < liftedRegion.size() ? liftedRegion[region] : 0;
        // The arm values are built in their arms: a reader that faults when the loop delivered
        // nothing must not run the fault outside the arm that chooses it.
        return transaction.pick(
            rt::At{.region = outer, .origin = 0},
            condition,
            2,
            [&](size_t arm, const rt::At &) { return arm == 0 ? whenTrue() : whenFalse(); },
            resultType);
    }
    /// Lift a call of a terminal reader (`last`, `last_or`, `len`, `is_empty`) of a loop this lift
    /// rebuilt as a terminal record. `handled` is set when the call was such a reader, whether or
    /// not its answer could be written.
    std::optional<bool>
    liftTerminalReader(gc_node_ref_t ref, const rt::GCNode *node, uint32_t region, bool &handled) {
        handled = false;
        if (node == nullptr || node->dataType() == nullptr) {
            return std::nullopt;
        }
        const auto norm = function.normInputsOf(ref);
        if (norm.empty()) {
            return std::nullopt;
        }
        TerminalLoop info;
        if (!terminalLoopSourceOf(norm.front(), info) || info.record == rt::kInvalidNodeRef) {
            return std::nullopt;
        }
        const camel::core::SequenceUse use = terminalReaderUse(ref);
        if (use != camel::core::SequenceUse::Last && use != camel::core::SequenceUse::LastOr &&
            use != camel::core::SequenceUse::Count) {
            return std::nullopt;
        }
        handled                 = true;
        Type *resultType        = const_cast<Type *>(node->dataType());
        const LiftedShape shape = liftedShapeOf(resultType);
        if (shape.type == nullptr) {
            refusal.stop.construct = "a terminal reader whose result has no lifted shape";
            refusal.stop.why =
                "the reader's result has no value-and-tangent form in the forward lift";
            return std::optional<bool>(fail(refusal));
        }
        const gc_node_ref_t terminal = addRead(info.record, info.terminalType, 0);
        const gc_node_ref_t rounds   = addRead(info.record, Type::Int64(), 1);
        if (use == camel::core::SequenceUse::Count) {
            gc_node_ref_t value = rt::kInvalidNodeRef;
            if (resultType->code() == camel::core::type::TypeCode::Int64) {
                value = rounds;
            } else if (resultType->code() == camel::core::type::TypeCode::Bool) {
                value = intEqualsZero(rounds);
            } else if (resultType->code() == camel::core::type::TypeCode::Int32) {
                value = transaction.edit().addOperNode(
                    Type::Int32(),
                    nullptr,
                    camel::core::constructedOperators().cast);
                transaction.edit().setNormInputs(value, std::span<const gc_node_ref_t>(&rounds, 1));
            }
            if (value == rt::kInvalidNodeRef) {
                refusal.stop.construct = "a sequence count with an unexpected result type";
                refusal.stop.why = "the count reader answers a type this lift has no value for";
                return std::optional<bool>(fail(refusal));
            }
            // A count answers a bare discrete value, which the walk carries alone; the exit
            // closes the boundary pair. Pairing it here would put a tuple where readers inside
            // the body expect the value itself.
            if (shape.pair && interiorPairOf(resultType) != nullptr) {
                const gc_node_ref_t zero = discreteZeroOf(resultType, value);
                if (zero == rt::kInvalidNodeRef) {
                    refusal.stop.construct = "a sequence count with no zero tangent";
                    refusal.stop.why       = "the count's tangent has no zero this lift can write";
                    return std::optional<bool>(fail(refusal));
                }
                const gc_node_ref_t paired = liftedPair(resultType, value, zero);
                if (paired == rt::kInvalidNodeRef) {
                    refusal.stop.construct = "a sequence count with no lifted pair";
                    refusal.stop.why       = "the count's value and zero tangent have no pair";
                    return std::optional<bool>(fail(refusal));
                }
                copyOf[ref]    = paired;
                valueOf[ref]   = value;
                tangentOf[ref] = zero;
                pairIsTheCopy.insert(ref);
            } else {
                copyOf[ref]  = value;
                valueOf[ref] = value;
            }
            copied[ref] = true;
            ++copiedKinds;
            return std::nullopt;
        }
        const auto terminalValue = [&]() -> std::optional<gc_node_ref_t> {
            if (shape.pair) {
                Type *valueType   = nullptr;
                Type *tangentType = nullptr;
                // The record's terminal is one lifted state per loop state: a loop with one state
                // keeps that state's pair, so its two members are the reader's value and tangent.
                // A loop with several states keeps the tuple of their pairs -- for states that all
                // pair, the same type as the pair of the state tuple lifted as a whole, but the
                // other reading (state 0's pair where the whole value goes, state 1's pair where
                // its tangent goes). Only the one-state record is read by its two members; with
                // more states, each state's own pair is read out by `pairOfAggregateMembers`.
                if (info.stateCount == 1 && info.terminalType != nullptr &&
                    (info.terminalType == shape.type || shape.type->equals(info.terminalType))) {
                    const auto *pair            = static_cast<const TupleType *>(shape.type);
                    valueType                   = const_cast<Type *>(pair->typeAt(0));
                    tangentType                 = const_cast<Type *>(pair->typeAt(1));
                    const gc_node_ref_t value   = addRead(terminal, valueType, 0);
                    const gc_node_ref_t tangent = addRead(terminal, tangentType, 1);
                    return liftedPair(resultType, value, tangent);
                }
                if (resultType->code() == camel::core::type::TypeCode::Tuple ||
                    resultType->code() == camel::core::type::TypeCode::Struct) {
                    if (const auto parts = pairOfAggregateMembers(resultType, terminal);
                        parts.has_value()) {
                        return liftedPair(resultType, parts->first, parts->second);
                    }
                    return std::nullopt;
                }
                const gc_node_ref_t zero = discreteZeroOf(resultType, terminal);
                if (zero == rt::kInvalidNodeRef) {
                    return std::nullopt;
                }
                return liftedPair(resultType, terminal, zero);
            }
            return terminal;
        }();
        if (!terminalValue.has_value() || *terminalValue == rt::kInvalidNodeRef) {
            refusal.stop.construct = "a terminal reader whose state cannot be paired";
            refusal.stop.why = "the loop's final state has no lifted value this lift can build";
            return std::optional<bool>(fail(refusal));
        }
        gc_node_ref_t answer = *terminalValue;
        // A state tuple whose lifted value is the tuple of its members' lifts (`(int[], int)`):
        // the record holds the members as the loop carried them, and the reader's value is the
        // boundary form, each member at its own lift. The arms a reader branches between carry
        // that form, so the branch's type and its arms agree.
        const bool liftsByMember = !shape.pair && shape.type != nullptr &&
                                   (resultType->code() == camel::core::type::TypeCode::Tuple ||
                                    resultType->code() == camel::core::type::TypeCode::Struct) &&
                                   shape.type->code() == camel::core::type::TypeCode::Tuple;
        if (liftsByMember) {
            const auto boundary = liftedBoundaryOfMembers(terminal, resultType);
            if (!boundary.has_value() || *boundary == rt::kInvalidNodeRef) {
                refusal.stop.construct = "a terminal reader whose state has no lifted boundary";
                refusal.stop.why =
                    "the loop's final state has no member-by-member lift the reader can answer";
                return std::optional<bool>(fail(refusal));
            }
            answer = *boundary;
        }
        if (use == camel::core::SequenceUse::LastOr) {
            const auto withs = function.withInputsOf(ref);
            if (withs.empty()) {
                refusal.stop.construct = "a last_or with no default state";
                refusal.stop.why =
                    "the reader has no default to answer when the loop made no round";
                return std::optional<bool>(fail(refusal));
            }
            auto defaulted = liftedBoundaryValue(withs.front(), resultType);
            if (liftsByMember && (!defaulted.has_value() || *defaulted != rt::kInvalidNodeRef) &&
                copyOf[withs.front()] != rt::kInvalidNodeRef) {
                // The default is a value of the same tuple shape, held in the interior form:
                // its boundary lift is the members at their own lifts, as the state's is.
                const auto boundary = liftedBoundaryOfMembers(copyOf[withs.front()], resultType);
                defaulted           = boundary;
            }
            if (!defaulted.has_value() || *defaulted == rt::kInvalidNodeRef) {
                refusal.stop.construct = "a last_or default that cannot be lifted";
                refusal.stop.why       = "the default state has no lifted value the arms can carry";
                return std::optional<bool>(fail(refusal));
            }
            const gc_node_ref_t condition = intEqualsZero(rounds);
            const gc_node_ref_t fallback  = answer;
            answer                        = terminalBranch(
                condition,
                [&] { return *defaulted; },
                [&] { return fallback; },
                shape.type,
                region);
            if (answer == rt::kInvalidNodeRef) {
                refusal.stop.construct = "a last_or whose branch has no value";
                refusal.stop.why = "the default and the loop's final state have no common arm";
                return std::optional<bool>(fail(refusal));
            }
        } else {
            const gc_node_ref_t condition   = intEqualsZero(rounds);
            const gc_node_ref_t stateAnswer = answer;
            answer                          = terminalBranch(
                condition,
                [&] { return terminalLastFault(); },
                [&] { return stateAnswer; },
                shape.type,
                region);
            if (answer == rt::kInvalidNodeRef) {
                refusal.stop.construct = "a last whose empty branch has no value";
                refusal.stop.why = "the empty branch and the loop's final state have no common arm";
                return std::optional<bool>(fail(refusal));
            }
        }
        copyOf[ref] = answer;
        if (shape.pair) {
            const auto *pair = static_cast<const TupleType *>(shape.type);
            valueOf[ref]     = addRead(answer, const_cast<Type *>(pair->typeAt(0)), 0);
            tangentOf[ref]   = addRead(answer, const_cast<Type *>(pair->typeAt(1)), 1);
            pairIsTheCopy.insert(ref);
        } else {
            valueOf[ref] = answer;
        }
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    std::vector<uint32_t> liftedRegion;
    std::unordered_map<
        gc_node_ref_t, rt::BranchHandle<std::remove_reference_t<decltype(transaction.edit())>>>
        branchOfPick; // a Pick -> the branch it is (begun before the walk)
    std::unordered_map<gc_node_ref_t, Type *>
        joinTypeOfPick; // a Pick -> the type of the value its copy takes
    auto beginBranchesIn(uint32_t sourceRegion, uint32_t liftedIn) {
        transaction.edit().setInsertRegion(liftedIn);
        for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            const rt::GCNode *node = nodeOf(function, ref);
            if (node == nullptr || node->kind != rt::GCNodeKind::Pick ||
                function.nodeRegion(ref) != sourceRegion) {
                continue;
            }
            const rt::GCNode *join = node;
            // The Join's type is the pair of the value it yields: an arm yields the pair in the
            // lifted graph, so the node that joins the arms is the pair's type -- the value's
            // own
            // (`pairTypeOf`), not one type written for the whole transform.
            TupleType *joinPairType = interiorPairOf(join->dataType());
            // A value with no tangent space of its own may still carry members that have one:
            // the state tuple of a loop over a range is `(int.., bool, float)`, and the arms
            // yield it with the accumulator already paired (`NodeCase::Fill` lifts a member at
            // its own shape). The Join stands for what the arms write, so its type is that
            // mixed tuple and not the plain value -- written from the same rule, member by
            // member.
            Type *mixedJoinType = mixedMemberTypeOf(join->dataType());
            Type *joinType      = joinPairType != nullptr    ? joinPairType
                                  : mixedJoinType != nullptr ? mixedJoinType
                                                             : join->dataType();
            if (branchOfPick.contains(ref)) {
                // The same Pick met twice is one branch with one handle: a second handle would
                // be begun and closed by nobody (the Join closes the first), and it would be
                // left in the transaction.edit().
                continue;
            }
            auto branch         = rt::beginBranch(transaction.edit());
            joinTypeOfPick[ref] = joinType;
            if (!branchOfPick.contains(ref)) {
                branchOfPick.try_emplace(ref, std::move(branch));
            }
            if (joinPairType != nullptr) {
                // The Join carries the pair itself: an arm writes the pair into it, so a reader
                // of the join -- the exit among them -- already holds the pair and must not
                // take it apart.
                pairIsTheCopy.insert(ref);
            }
        }
        transaction.edit().setInsertRegion(0);
    }
    auto discardBranches() {
        for (auto &entry : branchOfPick) {
            if (entry.second.state() == rt::BranchState::Open) {
                entry.second.discard();
            }
        }
    }
    std::unordered_map<gc_node_ref_t, GraphId> liftedCalleeOf;
    std::vector<bool> mayMove;
    std::vector<gc_node_ref_t> walkOrder;
    std::vector<size_t> rankOf;
    /// Whether the lifted callee takes `position`'s `with` parameter as a **value place**
    /// (`liftSignature`): a place with a direction that moves, and every function-typed place.
    /// A function value in lifted code is its lifted self (`liftedValueTypeOf`), the same form an
    /// ordinary function-typed argument is handed in, so its place in the lifted signature is the
    /// lifted self whether or not anything moves: the source's own function type is what the
    /// source world holds, and a lifted body never hands it. The direction of a function value is
    /// the empty tangent (`liftTangentOf`); it has no direction worth a slot, and its lifted self
    /// already carries the directions of its captures. A `var` `with` parameter is a cell the body
    /// writes, and keeps its place.
    static bool
    withPlaceIsLifted(const FunctionType *calledType, size_t position, bool argumentMoves) {
        camel::core::type::Type *const place = calledType->withTypeAt(position);
        if (place == nullptr || calledType->withIsVarAt(position)) {
            return false;
        }
        if (liftedValueTypeOf(place) != place) {
            return true;
        }
        return argumentMoves && (camel::core::tangentSpaceOf(place).hasSpace() ||
                                 camel::core::hasPartialTangent(place));
    }
    uint32_t movingWithOf(gc_node_ref_t ref, const FunctionType *calledType) {
        uint32_t mask = 0;
        if (calledType == nullptr) {
            return mask;
        }
        const std::span<const gc_node_ref_t> withArgs = function.withInputsOf(ref);
        for (size_t i = 0; i < withArgs.size() && i < calledType->withTypesCount() && i < 32; ++i) {
            const gc_node_ref_t input = withArgs[i];
            if (input >= function.nodeCount() ||
                !withPlaceIsLifted(calledType, i, mayMove[input])) {
                continue;
            }
            mask |= 1U << i;
        }
        return mask;
    }
    /// The same reading for a **call through a value** (`Call` node): its `with` input list starts
    /// with the callee (`withInputs().front()`), so position `i - 1` is the callee's `i`-th `with`
    /// parameter and the mask's bit `i - 1` names it, the same numbering `movingWithOf` uses for
    /// the direct call's `with` list.
    uint32_t movingWithOfCall(gc_node_ref_t ref, const FunctionType *calledType) {
        uint32_t mask = 0;
        if (calledType == nullptr) {
            return mask;
        }
        const std::span<const gc_node_ref_t> withArgs = function.withInputsOf(ref);
        for (size_t i = 1;
             i < withArgs.size() && i - 1 < calledType->withTypesCount() && i - 1 < 32;
             ++i) {
            const gc_node_ref_t input = withArgs[i];
            if (input >= function.nodeCount() ||
                !withPlaceIsLifted(calledType, i - 1, mayMove[input])) {
                continue;
            }
            mask |= 1U << (i - 1);
        }
        return mask;
    }
    std::unordered_map<gc_node_ref_t, uint32_t> movingWithAt;
    std::unordered_set<gc_node_ref_t> constantCalls;
    std::unordered_set<gc_node_ref_t> movingClosureFills;
    std::unordered_map<gc_node_ref_t, MovingClosureCode> movingClosureConstants;
    /// The lifted function values this lift made: a node of the lifted graph that is the lifted
    /// self of a source function value (`liftedValueOf`'s answer, `liftSignature`), where the walk
    /// made it -- a value place's port, a lifted call's or operator's answer, a closure the lifted
    /// computation made over its captures. A node the walk copied from the source at the source's
    /// own type is not one of these: it is the source's value, and the lift the law answers for it
    /// is made where the value is used. Who made a value is the walk's record and no type name
    /// says it: a source value whose type is already a lift is a value the source holds, and the
    /// walk lifts it once more.
    std::unordered_set<gc_node_ref_t> liftedSelves;
    /// The captured function values this lift is reading the captures of, outermost first: the
    /// chain of closures a captured function value is lifted along. A value that appears on the
    /// chain again closes a cycle the lifted graph has no finite value to write for, and the lift
    /// refuses it by name (`liftedCapturedFunction`).
    std::vector<const ::Function *> liftedCapturedChain;
    /// The lifted self of a source value the walk's record knows, or the invalid ref.
    gc_node_ref_t liftedSelfOf(gc_node_ref_t node) const {
        return node != rt::kInvalidNodeRef && liftedSelves.contains(node) ? node
                                                                          : rt::kInvalidNodeRef;
    }
    std::unordered_map<gc_node_ref_t, GraphId> reverseStubAt;
    template <typename AutoT1> auto isFunctionValueNode(gc_node_ref_t ref, const AutoT1 &graph) {
        const rt::GCNode *candidate = nodeOf(function, ref);
        if (candidate == nullptr || candidate->dataType() == nullptr ||
            candidate->dataType()->code() != camel::core::type::TypeCode::Function) {
            return false;
        }
        FunctionType *own = graph.funcType();
        return own != nullptr && (candidate->dataType() == own ||
                                  const_cast<Type *>(candidate->dataType())->equals(own));
    }
    std::unordered_map<gc_node_ref_t, GraphId> implCalleeAt;
    GraphId calleeIdAt(gc_node_ref_t ref) {
        const auto at = implCalleeAt.find(ref);
        if (at != implCalleeAt.end()) {
            return at->second;
        }
        if (const rt::GCGraph *target =
                calleeGraphOf(function, programOfGraph(), ref, nullptr, &implCalleeAt)) {
            return target->id();
        }
        return function.calleeIdOf(ref);
    }
    std::optional<GraphId> liftedCalleeFor(
        GraphId calleeId, const rt::GCGraph &callee, uint32_t moving,
        const FlattenedClosure *flatten = nullptr) {
        // A closure the lift makes over a flattening capture (`FlattenedClosure`) is a different
        // lift of the same code: its captures are the flattened slots, not the code's captures.
        // It is filed apart from the code's other lifts, under the parent that makes it, and its
        // key states the whole closure content (`flattenedClosureKeyOf`) -- the parent graph, the
        // rebuilt captures, the value slots and the dag, item by item. Two lifts share a graph only
        // when that content is equal; nothing is hashed to a shorter id.
        const std::string key = flatten != nullptr
                                    ? calleeKey(calleeId, moving) + flattenedClosureKeyOf(*flatten)
                                    : calleeKey(calleeId, moving);
        const WalkState::LiftedCallee once = state.liftedCalleeOnce(key, "jvp", callee.name());
        if (!once.fresh) {
            return once.member;
        }
        const GraphId liftedCallee = once.member;
        // The lift this starts is a **callee's**: it is called from a body that is itself
        // lifted, and it keeps the same lifted signature the top-level one has -- values,
        // tangents, and the callee's own `with` list (`liftSignature`).
        JvpGraph sub;
        bool lifted = false;
        // A callee's body is a program of its own, and its call of a known function value has to
        // be bound in a copy before the lift reads it. The top-level lift gets that copy from
        // `buildJvpGraph`; a callee reached here gets the same copy, or its loop would keep a call
        // through a function parameter (`array::sum64`'s fold) and the cut would refuse it.
        if (state.context != nullptr && callee.funcType() != nullptr &&
            callee.closureNodes().empty()) {
            bool hasFunctionActual = false;
            for (gc_node_ref_t ref = 0; ref < callee.nodeCount() && !hasFunctionActual; ++ref) {
                const rt::GCNode *const face = callee.node(ref);
                if (face == nullptr || face->kind != rt::GCNodeKind::Func) {
                    continue;
                }
                const auto hasFunction = [&](std::span<const gc_node_ref_t> actuals) {
                    for (const gc_node_ref_t actual : actuals) {
                        const rt::GCNode *const node = callee.node(actual);
                        if (node != nullptr && node->dataType() != nullptr &&
                            node->dataType()->code() == TypeCode::Function) {
                            return true;
                        }
                    }
                    return false;
                };
                hasFunctionActual =
                    hasFunction(callee.normInputsOf(ref)) || hasFunction(callee.withInputsOf(ref));
            }
            const rt::Program *const graphProgram = programOfGraph();
            if (hasFunctionActual && graphProgram != nullptr) {
                static const TupleType *const noClosure = TupleType::create();
                ::Function *calleeValue                 = nullptr;
                {
                    const mm::NoCollectionScope noCollection;
                    calleeValue = ::Function::create(
                        const_cast<rt::GCGraph *>(&callee),
                        noClosure,
                        mm::autoSpace(),
                        camel::runtime::holderTableOf(*graphProgram, &callee));
                }
                mm::RootHandle calleeRoot(
                    mm::autoSpace(),
                    calleeValue,
                    calleeValue->graph()->funcType(),
                    "transforms.jvp.callee_calls");
                // A callee's lift is a member of the top-level group and has no encoded graph of
                // its own yet, so its JvpGraph carries only the refusal when the lift fails. The
                // callback records that outcome itself; `liftPrepared`'s answer says only that a
                // specialization was committed, which is what makes the original lift fall away.
                JvpGraph builtCallee;
                bool calleeLiftOk       = false;
                const auto liftPrepared = [&](const ::Function *prepared) -> JvpGraph {
                    const rt::Program *const specializedProgram =
                        camel::core::context::ContextRuntimeFacts(*state.context)
                            .programOfRuntimeGraphForFacts(
                                *prepared->graph(),
                                prepared->envTable());
                    if (specializedProgram == nullptr) {
                        return JvpGraph{};
                    }
                    state.calleeSpecializations.emplace_back(*state.context, specializedProgram);
                    state.session.adopt(*specializedProgram);
                    calleeLiftOk = liftGraph(
                        state,
                        *prepared->graph(),
                        callee.name(),
                        calleeId,
                        liftedCallee,
                        os,
                        builtCallee,
                        moving,
                        false,
                        nullptr,
                        codeValue);
                    return JvpGraph{};
                };
                if (specializeKnownFunctionCallsBeforeLift(
                        state.context,
                        calleeRoot.getAs<::Function>(),
                        os,
                        state.family,
                        false,
                        moving,
                        liftPrepared)
                        .has_value()) {
                    if (!calleeLiftOk) {
                        refusal = std::move(builtCallee);
                        return std::nullopt;
                    }
                    lifted = true;
                }
            }
        }
        if (!lifted && !liftGraph(
                           state,
                           callee,
                           callee.name(),
                           calleeId,
                           liftedCallee,
                           os,
                           sub,
                           moving,
                           false,
                           nullptr,
                           codeValue,
                           false,
                           flatten)) {
            refusal = std::move(sub);
            return std::nullopt;
        }
        // The callee's lift runs the callee's code, so it carries the callee's body tags: a lift of
        // a device function is device code -- the rule the pullback follows
        // (`autodiff/pullback.cpp`, `Engine::build`). Without it the cut of such a lift
        // (`split_of_jvp_of_*`) is a host graph, and `tiles::compile` lowers the primal as a device
        // body while the derivative is built at run time against the blocks that body was turned
        // into. Region 0 exists only after the body is built, which is why the tags are handed over
        // here and not at the reservation.
        const camel::core::attr::AttrSetId calleeTags =
            callee.region(0) != nullptr ? callee.region(0)->attrs : camel::core::attr::kNoAttrs;
        if (calleeTags != camel::core::attr::kNoAttrs) {
            state.session.create(liftedCallee).edit().setRegionAttrs(0, calleeTags);
        }
        return liftedCallee;
    }
    bool liftFuncValue(gc_node_ref_t ref) {
        const GraphId calleeId = calleeIdAt(ref);
        const camel::runtime::Program *const graphProgram = programOfGraph();
        auto *callee = rt::isValid(calleeId) && graphProgram != nullptr
                           ? graphProgram->graph(calleeId)
                           : nullptr;
        if (callee == nullptr) {
            // The node names a function whose code this program does not hold: there is no
            // candidate graph to lift and no function value to hand the run-time lift, so the
            // shape is refused by name here rather than left to the generic "no forward
            // transform for this function" sentence an empty refusal prints (skeleton section 7:
            // a callee whose code the transform cannot name is refused, and the message names
            // the construct and the reason).
            refusal.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            refusal.stop.construct =
                "a call through a function value whose code this program does not hold";
            refusal.stop.why = "the callee's graph is not among the graphs of the program the "
                               "transform reads, so there is no candidate function to lift or "
                               "dispatch on; keep the function's code in the program, or call it "
                               "directly so its graph is one of the program's own";
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            return false;
        }
        // A function that declares a rule other than `#vjp` has the derivative that rule gives
        // too, and this transform does not read those: lifting the body would answer a
        // different function than the declaration states, so the call is refused by name.
        // `#vjp(rule)` is read where the callee is lifted, below.
        const bool declaresReverse = callee->declaredRule("vjp").has_value();
        // A rule argument the environment tables name is a by-name entry: the program the graph
        // runs in answers the key (`Program::ruleGraphs`).
        const camel::runtime::Program *const calleeProgram = programOfGraph();
        const bool hasRuleGraphs = calleeProgram != nullptr
                                       ? !calleeProgram->ruleGraphs(*callee).empty()
                                       : !callee->ruleGraphs().empty();
        if (hasRuleGraphs && !declaresReverse) {
            refusal.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            refusal.stop.construct = "a call of a function declared with a derivative rule";
            refusal.stop.why       = std::format(
                "`{}` states its own derivative with a rule tag this transform does not "
                "read, and the derivative of its body is a different function",
                callee->name());
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            return false;
        }
        // The callee is read the way the caller is: as the graph it is, found through the
        // program that holds both.
        const std::string_view calleeName = callee->name();
        // A **call to a function of no ordinary parameters** is a constant of this lift, and it
        // is refused nowhere: the direction a caller seeds reaches a parameter, and this callee
        // has none to hand it, so nothing of its answer moves -- the answer and the answer's
        // tangent are `(value, zero)`, the same reading design principles 12.1 gives a captured
        // value.
        //
        // Refusing it here would be refusing it one step later and with no cause:
        // `liftSignature` answers `nullptr` for a function of no parameter (`params.empty()`,
        // spelled in words by `jvpOperatorSignature`), `liftGraph` returns an empty refusal,
        // and `vjp` reports `jvp has no forward transform for this function` with no `REINTERP`
        // line and no place -- which is what `showcase/c3-char-transformer/train.cml` hits
        // first, at `causal_mask()`, a `range`/`map` body answering a constant mask. Lifting
        // such a callee would also ask for a forward rule for every operator of a body that
        // carries no derivative at all, which is the wrong question to ask of it.
        //
        // Not covered here, deliberately: the same node read as a **function value** (a `Func`
        // node of function type). A value is carried and not called, so a value whose forward
        // transform nobody can name stays a refusal, which is what `vjp`'s own reading says.
        const bool isFunctionValue     = isFunctionValueNode(ref, *callee);
        const FunctionType *calledType = callee->funcType();
        // Two shapes of callee are copied as they stand. The first has no ordinary parameter:
        // nothing of the call moves, so there is no pair to build. The second answers a value
        // with **no tangent space**: nothing of its derivative can move either, and asking it
        // for a lift refuses a whole body over an answer that carries no derivative at all.
        // The second shape is the loop machinery's own -- `prelude.cml`'s `operator for`
        // answers a stream, and a `for` loop over a range calls it -- so refusing it refused
        // every function with a range loop in it (the case the measurement below pins).
        // A tuple that holds a number beside a differentiable value has no tangent space as a
        // whole and a tangent of its own all the same (`hasPartialTangent`): its call is lifted.
        // A call that answers a function is not a constant call: the function it answers is the
        // lift law's function case (`liftedShapeOf`), a lifted closure its body made over the
        // values it captured, and a call through it is the lifted callee at the lifted arguments.
        // Copying the call as it stood would hand the answer the source closure type and leave the
        // call through it to the run-time lift, which cannot read the captured values.
        const bool answersFunction =
            calledType != nullptr && calledType->exitType() != nullptr &&
            calledType->exitType()->code() == TypeCode::Function &&
            (liftedShapeOf(const_cast<Type *>(static_cast<const Type *>(calledType->exitType())))
                     .type != nullptr ||
             answerClosureMoves(*callee));
        const bool answersNoTangentSpace =
            calledType != nullptr && !answersFunction &&
            !camel::core::tangentSpaceOf(calledType->exitType()).hasSpace() &&
            !camel::core::hasPartialTangent(calledType->exitType());
        // A call whose `with` argument carries a direction is not a constant even when the
        // callee takes no ordinary parameter: the callee reads that weight, so its answer
        // moves with it, and the callee is lifted with the weight as a parameter.
        const uint32_t moving = isFunctionValue         ? 0U
                                : answersNoTangentSpace ? 0
                                                        : movingWithOf(ref, calledType);
        if (!isFunctionValue && calledType != nullptr &&
            ((calledType->normTypesCount() == 0 && moving == 0 && !answersFunction) ||
             answersNoTangentSpace)) {
            constantCalls.insert(ref);
            return true;
        }
        if (declaresReverse) {
            // A call of such a function is lifted to the original call and a call of its stub,
            // not to a lifted callee: the declaration is its derivative (`reverseStubOf`).
            const auto origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            if (isFunctionValue) {
                refusal.stop.origin    = origin;
                refusal.stop.construct = "a function declared with `#vjp(rule)`, as a value";
                refusal.stop.why       = std::format(
                    "`{}` is carried as a value, and a function that declares only a reverse "
                    "rule has no forward transform to carry",
                    callee->name());
                os << "REINTERP jvp function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                return false;
            }
            const std::optional<GraphId> stub =
                reverseStubOf(state, *callee, calleeId, origin, os, refusal);
            if (!stub.has_value()) {
                return false;
            }
            reverseStubAt[ref] = *stub;
            return true;
        }
        movingWithAt[ref]                       = moving;
        const std::optional<GraphId> madeCallee = liftedCalleeFor(calleeId, *callee, moving);
        if (!madeCallee.has_value()) {
            return false;
        }
        const GraphId liftedCallee = *madeCallee;
        // The signature the call site fills in has to be the one the callee's lift declared,
        // and it is already there (the lift recorded it): asking for it again is how the two
        // could drift apart.
        FunctionType *calleeSignature =
            liftSignature(callee->funcType(), moving, answerClosureMoves(*callee));
        if (calleeSignature == nullptr) {
            return false;
        }
        // The call reaches the lifted callee through this node, so the callee is a dependency
        // of this graph by the reference table's own rule (a FUNC node names its callee).
        liftedCalleeOf[ref] = liftedCallee;
        transaction.edit().addDependency(liftedCallee);
        return true;
    }
    std::unordered_set<gc_node_ref_t> loopElementPorts;
    std::unordered_set<gc_node_ref_t> liftedElementPorts;
    std::unordered_set<gc_node_ref_t> liftedElementLoops;
    /// The lifted ports a lifted EACH's body and condition regions take, by region.
    std::unordered_map<uint32_t, std::vector<gc_node_ref_t>> eachRegionPorts;
    gc_node_ref_t emptyTangent = rt::kInvalidNodeRef;
    auto tangentSlotOf(gc_node_ref_t input, const rt::GCNode *in) {
        if (in != nullptr &&
            (pairOf(in->dataType()) != nullptr || camel::core::hasPartialTangent(in->dataType()))) {
            if (tangentOf[input] == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            return tangentOf[input];
        }
        // A discrete value is its own tangent space, and its cotangent is the zero of that
        // type (design principles 12.1): the machinery keeps
        // no place to accumulate in for such a value, which is its own choice, but the
        // answer it hands to a reader is a zero, not a refusal and not a value with no
        // data. Asked of every value: the empty tuple below is shared, and a value of a
        // discrete type must not receive the one an earlier value with no tangent space
        // at all (a function) cached.
        Type *const valueType = in != nullptr ? in->dataType() : nullptr;
        if (const std::optional<slot_t> discreteZero = camel::core::discreteZeroSlot(valueType)) {
            return transaction.edit().materializeStaticValue(*discreteZero, valueType, 0);
        }
        // A discrete array is its own tangent space as well: the lifted callee's slot for it
        // is typed with the array (`liftTangentOf`), so the call fills it with the zero the
        // type's space builds from the value's own shape.
        if (const std::string zeroUri = camel::core::discreteZeroOperatorOf(valueType);
            !zeroUri.empty() && copyOf[input] != rt::kInvalidNodeRef) {
            const gc_node_ref_t zero = transaction.edit().addOperNode(valueType, nullptr, zeroUri);
            const gc_node_ref_t source = copyOf[input];
            transaction.edit().setNormInputs(zero, std::span<const gc_node_ref_t>(&source, 1));
            return zero;
        }
        // An aggregate of discrete scalars is its own tangent as well, its zero being its
        // members' zeros (`zeroConstantFor`): the lifted callee's slot for it is typed with the
        // aggregate (`isTypedZeroSlot`), so the call fills it with that zero and not with an
        // empty tuple.
        if (camel::core::isDiscreteScalarAggregate(valueType)) {
            if (const gc_node_ref_t zero = zeroConstantFor(valueType);
                zero != rt::kInvalidNodeRef) {
                return zero;
            }
        }
        // Only a value the slot law gives the empty tuple -- no tangent space and no zero this
        // code can write: a `string`, a function -- gets the empty tuple.
        if (emptyTangent == rt::kInvalidNodeRef) {
            emptyTangent = transaction.edit().materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                    ::Tuple::create(0, mm::autoSpace())),
                emptyTupleType());
        }
        return emptyTangent;
    }
    bool refuseMovingWith(
        gc_node_ref_t call, const rt::GCGraph *callee, size_t firstWith, uint32_t allowed) {
        const std::vector<gc_node_ref_t> withArgs = idListOf(function.withInputsOf(call));
        for (size_t i = firstWith; i < withArgs.size(); ++i) {
            const gc_node_ref_t input = withArgs[i];
            if (input >= function.nodeCount() || tangentOf[input] == rt::kInvalidNodeRef ||
                isStructuralZeroTangent(transaction.edit().view(), zeroMade, tangentOf[input])) {
                continue;
            }
            const size_t position = i - firstWith;
            if (position < 32 && (allowed >> position & 1U) != 0) {
                continue;
            }
            std::string parameter = std::format("#{}", position);
            if (callee != nullptr && position < callee->withPorts().size()) {
                const std::string_view portName = callee->nodeName(callee->withPorts()[position]);
                if (!portName.empty()) {
                    parameter = std::format("`{}`", portName);
                }
            }
            const std::string calleeName =
                callee != nullptr ? std::format("`{}`", callee->name()) : "a function value";
            refusal.stop.origin =
                static_cast<camel::source::origin_id_t>(function.nodeOrigin(call));
            refusal.stop.construct =
                "a call that hands a value with a tangent to a `with` parameter";
            refusal.stop.why = std::format(
                "{} takes the value as its `with` parameter {}, and a `with` value takes no "
                "direction, so the derivative through it would be lost; make the value an "
                "ordinary argument of {}",
                calleeName,
                parameter,
                calleeName);
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            return true;
        }
        return false;
    }
    gc_node_ref_t stoppedAt = rt::kInvalidNodeRef;
    gc_node_ref_t walkingOn = rt::kInvalidNodeRef;

    JvpLift(
        LiftState &liftState, const camel::runtime::GCGraph &sourceFunction,
        std::string_view functionName, camel::runtime::GraphId sourceId,
        camel::runtime::GraphId memberId, std::ostream &stream, JvpGraph &refused, uint32_t moving,
        FunctionType *const typeOfSource, FunctionType *liftedSignature,
        const ::Function *closureValue = nullptr, const ::Function *codeValueArg = nullptr,
        const FlattenedClosure *flattenArg = nullptr)
        : state(liftState), function(sourceFunction), name(functionName), source(sourceId),
          member(memberId), os(stream), refusal(refused), movingWith(moving),
          sourceType(typeOfSource), signature(liftedSignature), context(liftState.context),
          codeValue(codeValueArg), flatten(flattenArg), session(liftState.session),
          transaction(liftState.session.create(memberId)), store(sourceFunction.nodeCount()),
          copyOf(store.chain), copied(store.copied), valueOf(store.half), tangentOf(store.side) {
        if (closureValue != nullptr) {
            closureSlots = closureValue->tuple();
            closureTypes = closureValue->tupleType();
        }
        if (const camel::runtime::Program *const graphProgram = programOfGraph();
            graphProgram != nullptr && context != nullptr) {
            sequenceFacts.emplace(&function, graphProgram, &context->factsStore());
        }
    }

    bool run();
    std::optional<bool> liftPort(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftData(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftFill(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftAccs(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool>
    liftBind(gc_node_ref_t ref, const rt::GCNode *node, uint32_t region, NodeCase nodeCase);
    std::optional<bool> liftPick(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftGate(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftFunc(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftCall(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    /// The function value a callee node is, when the node is a capture port of this graph and the
    /// closure table of the value this lift was handed holds a function there. Its code graph is
    /// then known at once; a capture that is not a function, or a function with no graph, is not.
    const ::Function *capturedFunctionOf(gc_node_ref_t ref) const;
    /// The function value a node is, when the node is a DATA constant of function type: the
    /// constant's own value carries the code graph, so its lift is known at the lift.
    const ::Function *constantFunctionOf(gc_node_ref_t ref) const;
    /// The lifted value for a captured function value: the lift of its code graph (a member of
    /// this build, keyed by the code and the function members it carries), bound over the captures
    /// that code closes over and their directions. A capture whose value the enclosing closure
    /// carries is bound to the enclosing closure's lifted port; a capture it does not carry is
    /// written as a value of the lifted graph -- a function value lifted as its code (the same
    /// function, recursively), any other value a constant node (`materializeBorrowedStaticValue`)
    /// -- with the zero the parameter law gives its type as its direction. A value this cannot
    /// write has no node to bind, and the answer is empty (the caller refuses by name: skeleton
    /// section 7). `withMoving` names the `with` positions the call hands a direction to, the same
    /// bits `liftSignature` reads (`liftedCapturedFunction` lifts the code with those parameters
    /// moving as well).
    std::optional<gc_node_ref_t>
    liftedCapturedFunction(const ::Function *member, Type *type, uint32_t withMoving = 0U);
    /// The lifted closure a `Bind` node of function type stands for: the bind's code lifted with
    /// the captures moving, bound over the lifted captures and their directions. Nothing when the
    /// node is not a bind, its code is not reachable from this lift's program, or a direction the
    /// lifted code takes cannot be written.
    std::optional<gc_node_ref_t> liftedBindOf(gc_node_ref_t ref, Type *type);
    /// The captures a closure the body made closes over, when a capture is a function value the
    /// body computed: the parent's value leaves (in the order met), their directions and source
    /// types, and the parent nodes the rebuild reads (appended to `dag`, parents before children).
    /// Nothing when `captured` is not a lifted self this lift computed from its own moving values.
    std::optional<std::vector<gc_node_ref_t>> flattenedCaptureOf(
        gc_node_ref_t captured, std::vector<gc_node_ref_t> &leafDirections,
        std::vector<camel::core::type::Type *> &leafTypes, std::vector<gc_node_ref_t> &dag,
        std::unordered_set<gc_node_ref_t> &seen);
    /// The flattened closure a `Bind` node's captures name: the spec the child lift rebuilds the
    /// captured function values from, and the capture nodes the bind holds (the slots, then their
    /// directions). Nothing when no capture is a function value this lift computed from its own
    /// moving values, or when the rebuild cannot be stated completely.
    struct FlattenedBind {
        FlattenedClosure spec;
        std::vector<gc_node_ref_t> captureNodes;
    };
    std::optional<FlattenedBind> flattenedBindOf(
        const rt::BindPayload &bound, const std::vector<gc_node_ref_t> &values,
        const std::vector<gc_node_ref_t> &directions);
    std::optional<bool> liftLoop(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftEach(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    std::optional<bool> liftOper(
        [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
        [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase);
    /// A write into an aggregate the body built (`fs[0] = g3`, `b.f = g3`): the node the write
    /// answers gets a member record of its own -- the record of the aggregate it wrote, with the
    /// written member replaced by the lifted value of what was written (`liftedValueOf` for a
    /// function value). A reader of the written node (`liftOper`'s constant-index read,
    /// `liftAccs`'s keyed read) takes that record; the record of the creation stays the creation's
    /// and a reader of the written node never falls back to it. A write the lift cannot place (a
    /// dynamic index, a base whose members are not recorded) leaves the written node without a
    /// record, so its readers take no shortcut.
    void recordWrittenAggregate(
        gc_node_ref_t ref, const rt::GCOperBody &body, const std::vector<gc_node_ref_t> &originals,
        std::vector<gc_node_ref_t> &inputs);
};

std::optional<bool> JvpLift::liftPort(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    if (copied[ref]) {
        // A loop body's port, made before the walk so that a reader whose port is
        // written after it finds it there (see the pre-pass above).
        return std::nullopt;
    }
    // A parameter of the body is one of the caller's pairs: the value is the first port
    // of that pair, the tangent -- the seed of that direction -- is the second. The
    // chain then adds every direction's contribution, so the exit is the derivative in
    // the direction the caller seeded.
    const auto parameter = parameterOf.find(ref);
    if (parameter != parameterOf.end() && parameter->second < valuePorts.size()) {
        copyOf[ref]    = valuePorts[parameter->second];
        tangentOf[ref] = tangentPorts[parameter->second]; // invalid when the parameter
                                                          // has no tangent space
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    // A `with` parameter of the body is the port made for it above: the caller's
    // captured value, read as the body read it. Its tangent is the zero of its own type
    // -- a captured value does not move in forward mode (design principles 12.1's
    // ruleset: `reinterpret<jvp>` lifts a captured value to a zero tangent) -- so a
    // primitive that reads it is handed that zero instead of being refused for an
    // operand that never arrived.
    const auto withPort = withPortOf.find(ref);
    if (withPort != withPortOf.end()) {
        copyOf[ref] = withPort->second;
        if (camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
            tangentOf[ref] = zeroConstantFor(node->dataType());
            if (tangentOf[ref] == rt::kInvalidNodeRef) {
                tangentOf[ref] = zeroOfValueAtRunTime(copyOf[ref], node->dataType());
            }
        }
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    // A value the body captured from where it was written: it enters by the port made
    // for it above. Its tangent is the direction the closure's maker handed for it -- the
    // port of a moving capture, or the zero of its own type where the closure does not
    // move -- but only for a capture the walk can turn (a tangent space, or an aggregate
    // of them): every capture has a direction slot (`liftedCaptureLayoutOf`), and a
    // discrete value's slot holds the zero of its own type, which is no tangent to hand a
    // primitive (design principles 12.1's ruleset: `reinterpret<jvp>` lifts a captured
    // value to a zero tangent).
    const auto captured = capturePortOf.find(ref);
    if (captured != capturePortOf.end()) {
        copyOf[ref] = captured->second;
        if (camel::core::tangentSpaceOf(node->dataType()).hasSpace() ||
            camel::core::hasPartialTangent(node->dataType())) {
            if (const auto moving = captureTangentPortOf.find(ref);
                moving != captureTangentPortOf.end()) {
                // A capture of a closure made in a body that moves: its direction is the
                // port the closure's maker filled.
                tangentOf[ref] = moving->second;
            } else {
                tangentOf[ref] = zeroConstantFor(node->dataType());
                if (tangentOf[ref] == rt::kInvalidNodeRef) {
                    // An extent the type leaves open: the zero is the value's shape, made
                    // where the value is (see `zeroOfValueAtRunTime`).
                    tangentOf[ref] = zeroOfValueAtRunTime(copyOf[ref], node->dataType());
                }
            }
        }
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    // A port of a loop's body region is a loop variable, and one the transform carries
    // a pair for is the carried state: the loop carries the pair, so this port is a
    // pair port and the body reads its halves through projections.
    const uint32_t portRegion          = function.nodeRegion(ref);
    const rt::GCRegion *portRegionBody = portRegion != 0 ? function.region(portRegion) : nullptr;
    // A port of an EACH body or condition is the round's element. The lift gives the
    // repetition the value and the direction together, so an element that carries a
    // tangent is handed in as the pair `(value, tangent)` and the body reads its halves
    // through projections, exactly as a loop's state port does.
    if (portRegionBody != nullptr && (portRegionBody->kind == rt::GCRegionKind::EachBody ||
                                      portRegionBody->kind == rt::GCRegionKind::EachCond)) {
        const rt::GCNode *owner = portRegionBody->owner < function.nodeCount()
                                      ? nodeOf(function, portRegionBody->owner)
                                      : nullptr;
        if (owner != nullptr && owner->kind == rt::GCNodeKind::Each) {
            Type *const elementType      = const_cast<Type *>(node->dataType());
            TupleType *const elementPair = pairTypeOf(elementType);
            gc_node_ref_t port           = rt::kInvalidNodeRef;
            if (elementPair != nullptr) {
                port = transaction.edit().addPortNode(
                    elementPair,
                    transaction.edit().allocateRuntimeSlot(elementPair));
                const gc_node_ref_t half = transaction.edit().addMemberReadNode(elementType, 0);
                transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&port, 1));
                const gc_node_ref_t halfTangent =
                    transaction.edit().addMemberReadNode(elementPair->typeAt(1), 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&port, 1));
                valueOf[ref]   = half;
                tangentOf[ref] = halfTangent;
            } else {
                port = transaction.edit().addPortNode(
                    elementType,
                    transaction.edit().allocateRuntimeSlot(elementType));
                valueOf[ref] = port;
            }
            copyOf[ref] = port;
            eachRegionPorts[portRegion].push_back(port);
            copied[ref] = true;
            ++copiedKinds;
            return std::nullopt;
        }
    }
    if (loopElementPorts.contains(ref) && liftedElementPorts.contains(ref)) {
        // Made before the walk, with its two halves.
        return std::nullopt;
    }
    if (loopElementPorts.contains(ref)) {
        // The round's element: a value the array hands in, with no tangent of its own.
        copyOf[ref] = transaction.edit().addPortNode(
            node->dataType(),
            transaction.edit().allocateRuntimeSlot(node->dataType()));
        if (interiorPairOf(node->dataType()) != nullptr) {
            tangentOf[ref] = zeroConstantFor(node->dataType());
        }
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    if (portRegionBody != nullptr && portRegionBody->kind == rt::GCRegionKind::LoopBody) {
        TupleType *statePair = interiorPairOf(node->dataType());
        const bool carried   = statePair != nullptr;
        camel::core::type::Type *portType =
            carried ? static_cast<Type *>(statePair) : node->dataType();
        copyOf[ref] = transaction.edit().addPortNode(
            portType,
            transaction.edit().allocateRuntimeSlot(portType));
        if (carried) {
            const gc_node_ref_t pairOfState = copyOf[ref];
            const gc_node_ref_t half = transaction.edit().addMemberReadNode(node->dataType(), 0);
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&pairOfState, 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(node->dataType(), 1);
            transaction.edit().setNormInputs(
                halfTangent,
                std::span<const gc_node_ref_t>(&pairOfState, 1));
            valueOf[ref]   = half;
            tangentOf[ref] = halfTangent;
        }
        copied[ref] = true;
        ++copiedKinds;
    } else {
        // Any other port -- the round number a loop writes -- is a place a value
        // arrives in: copied as it is, with no tangent.
        copyOf[ref] = transaction.edit().addPortNode(
            node->dataType(),
            transaction.edit().allocateRuntimeSlot(node->dataType()));
        copied[ref] = true;
        ++copiedKinds;
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftData(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    const std::optional<slot_t> constant = function.view().constantOf(ref);
    if (constant.has_value()) {
        // Interned types are never written through: the cast is the same one
        // `split.cpp#exitHalvesOf` makes of `typeOf`, and `dataType()` answered a
        // non-const pointer for the same object.
        Type *const constantType = const_cast<Type *>(function.view().typeOf(ref));
        // The constant is the source graph's: this lift's copy takes a count of its own.
        copyOf[ref] = transaction.edit().materializeBorrowedStaticValue(*constant, constantType, 0);
        // A constant does not move: its tangent is the one zero every rule shares --
        // the zero of the constant's own type, since a tangent is a value of the
        // value's space. A constant of a discrete type (a `bool` condition) has no
        // tangent at all, and neither has one whose zero this transform does not write.
        if (pairOf(constantType) != nullptr) {
            // An array constant's shape can be one its type leaves open (`float[]`),
            // and then the value in the slot is what says how long the zero is.
            const ::Array *shapeOf = nullptr;
            if (constantType->code() == camel::core::type::TypeCode::Array) {
                shapeOf = camel::core::rtdata::fromSlot<const ::Array *>(*constant);
            }
            tangentOf[ref] = zeroConstantFor(constantType, shapeOf);
        }
        copied[ref] = true;
        ++copiedKinds;
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftFill(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A tuple the body builds. Its members are the values it puts in the tuple, in
    // order, and they go in as their *values*: the copy of a loop's state port is the
    // pair, and the value the tuple is made of is that pair's first half. The payload
    // travels as it is (the fill kind and the slot list name the same members), so a
    // Fill of an array or of a struct is copied as the thing it is.
    //
    // The *template* is the node's own Norm input, copied: a FILL takes every slot its
    // payload does not list from that template, so the template has to have the tuple's
    // arity and hold the same constants. `(x, 0.0)` lists one member and takes the
    // second slot from the template; a template of one field makes the fill read field
    // 1 of a one-field tuple (measured: `fa`, "Tuple field out of range: field 1 of a
    // tuple with 1 fields").
    //
    // The tangent is the Fill of the components' tangents: the tangent of a tuple is
    // the tuple of the tangents of its parts (design principles 12.1), and that is the
    // same type exactly when every part is its own tangent space -- the only case in
    // which this transform writes a pair for the tuple at all. Every slot is listed in
    // it: a constant the value takes from the template has derivative *zero*, not the
    // constant, so the tangent cannot borrow the value's template.
    // The construction's payload, whichever form the front end wrote it in
    // (`fillPayloadOf`): its kind, its values and the slot each value fills. The bytes
    // the draft is handed are built from that answer, not copied from the node: an
    // OPER node's bytes are a `GCOperBody`, and a copy of the header alone would leave
    // `slots()` reading past its end (measured: it read node references).
    const auto fill = fillPayloadOf(function, ref);
    if (!fill) {
        return std::nullopt;
    }
    std::vector<size_t> fillSlots;
    fillSlots.reserve(fill->slots.size());
    for (const rt::gc_slot_idx_t slot : fill->slots) {
        fillSlots.push_back(static_cast<size_t>(slot));
    }
    const std::vector<gc_node_ref_t> &members = fill->values;
    const auto norm                           = function.normInputsOf(ref);
    // What this tuple becomes is `Lift<its type>` (`liftedShapeOf`), and the members a
    // tuple that lifts by component is built from are the members' *lifted* values --
    // a value member its pair, a function member `jvp` of it. A tuple that lifts as one
    // pair keeps today's members: the fill stands for the value, and its tangent is the
    // fill built below from the tangents.
    const LiftedShape fillShape = liftedShapeOf(node->dataType());
    // A **tuple** fill is what lifts by component. A closure fill's type is a function,
    // and a function value's lift is not a fill of its members but `jvp(v)` -- its
    // static code lifted (`liftedValueOf`), so its own node is copied as the closure it
    // is and the lift is written where the value is *read*.
    // ... and only a tuple that **has** a lifted form. A tuple with no tangent space --
    // a loop's value when it carries an iterator, `(int.., bool, float)` for a loop
    // over a range -- is a value like any other value with no space: it is copied
    // whole, and its members are copied as the values they are. Lifting them by
    // component asked `liftedValueOf` about a stream, which has no lift, and the fill
    // was left uncopied; one stage later that read as "the branch has no arms".
    // The law answers a tuple only when every member has a lift, so a tuple that holds a
    // function beside a number (`vjp`'s `(value, pullback)`) is lifted member by member
    // here too, whether or not the machinery has a tangent for the tuple as a whole.
    const bool liftsByComponent = fillShape.type != nullptr && !fillShape.pair &&
                                  node->dataType() != nullptr &&
                                  node->dataType()->code() == camel::core::type::TypeCode::Tuple;
    // A tuple with no tangent space of its own may still carry members that have one:
    // a loop's state is `(int.., bool, float)` over a range, and the accumulator's
    // derivative is the whole point of the lift. Such a tuple is lifted member by
    // member -- a member with a pair becomes that pair, a member with no tangent space
    // stays the value it is -- which is the rule `liftedLoopValueType` writes for the
    // loop's own value, read here for the fill that builds it.
    Type *mixedFillType  = liftsByComponent ? nullptr : mixedMemberTypeOf(node->dataType());
    const Type *fillType = liftsByComponent           ? fillShape.type
                           : mixedFillType != nullptr ? mixedFillType
                                                      : node->dataType();
    // A struct that lifts member by member is built as the tuple of its members' lifts
    // (`mixedMemberTypeOf`), so the construction is a tuple's -- and it lists every
    // field, because the struct template its slots would fall back to is not a value of
    // that tuple type: a field the source leaves to its template (a constant) is listed
    // here with the constant's own node.
    const bool structToTuple =
        mixedFillType != nullptr && node->dataType()->code() == camel::core::type::TypeCode::Struct;
    std::vector<gc_node_ref_t> values;
    std::vector<gc_node_ref_t> memberValues;
    std::vector<gc_node_ref_t> memberTangents;
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> memberParts;
    // A constant member a tuple fill leaves to its template is still one of the fields a
    // boundary pair reads; record it by field without listing it in the fill.
    std::vector<std::pair<size_t, gc_node_ref_t>> templateOnlyFields;
    values.reserve(members.size());
    memberValues.reserve(members.size());
    memberTangents.reserve(members.size());
    const bool arrayFill = node->dataType() != nullptr &&
                           node->dataType()->code() == camel::core::type::TypeCode::Array;
    bool allCopied = true;
    for (gc_node_ref_t member : members) {
        if (member >= function.nodeCount() || !copied[member]) {
            const rt::GCNode *mf =
                member < function.nodeCount() ? nodeOf(function, member) : nullptr;
            allCopied = false;
            break;
        }
        const rt::GCNode *memberFace = nodeOf(function, member);
        Type *memberType =
            memberFace != nullptr ? const_cast<Type *>(memberFace->dataType()) : nullptr;
        // A function member is stored as its lifted self: a closure the body made over moving
        // captures is the lifted closure, whose captures carry the directions, and the reader of
        // the member (`liftAccess` / the array index) hands that value on as the member's value.
        // An array fill keeps the source-shaped element (its type is the source's element type)
        // and the index read takes the lifted element from the record instead; a struct fill can
        // carry the lifted member in the field without changing the struct's type.
        const gc_node_ref_t plainMember =
            valueOf[member] != rt::kInvalidNodeRef ? valueOf[member] : copyOf[member];
        gc_node_ref_t memberValue = plainMember;
        if (memberType != nullptr && memberType->code() == TypeCode::Function) {
            const gc_node_ref_t liftedMember = liftedValueOf(member, memberType);
            if (liftedMember != rt::kInvalidNodeRef) {
                memberValue = liftedMember;
            }
        }
        if (mixedFillType != nullptr) {
            const gc_node_ref_t plain = memberValue;
            memberParts.emplace_back(
                plain,
                interiorPairOf(memberType) != nullptr ? tangentOf[member] : rt::kInvalidNodeRef);
            if (interiorPairOf(memberType) == nullptr) {
                // A member with no tangent space stays the value it is.
                values.push_back(plain);
            } else if (tangentOf[member] != rt::kInvalidNodeRef) {
                values.push_back(liftedPair(memberType, plain, tangentOf[member]));
            } else {
                // A member that has a pair and no tangent: the slot is a pair and the
                // value is not one. Filling it with the value alone would be a graph
                // whose type and whose value disagree (`the node is a float` where the
                // shape says a pair), and filling it with a zero would be a derivative
                // nobody computed. So the body is left uncopied and the caller refuses
                // it: nothing is invented in the place of a tangent that was not there.
                allCopied = false;
                break;
            }
        } else if (liftsByComponent) {
            const gc_node_ref_t lifted = liftedValueOf(member, memberType);
            if (lifted == rt::kInvalidNodeRef) {
                allCopied = false;
                break;
            }
            values.push_back(lifted);
        } else {
            values.push_back(arrayFill ? plainMember : memberValue);
        }
        memberValues.push_back(memberValue);
        memberTangents.push_back(tangentOf[member]);
    }
    if (!allCopied) {
        // A member the walk has not copied cannot be filled: the copy would name a node
        // that is not there. Left uncopied, and the node that reads it refuses with the
        // place, which is what a lift with no derivative for a shape owes its caller.
        return std::nullopt;
    }
    // A tuple literal that mixes a member with a tangent space and one without lists only
    // the members that are not constants; a constant float member is left to the
    // template, where it is a plain float and not the pair the lifted tuple's type
    // says. It is listed here as the pair of the constant and its zero, like a field
    // of a struct.
    const bool tupleWithConstantPairs =
        !structToTuple && mixedFillType != nullptr && node->dataType() != nullptr &&
        node->dataType()->code() == camel::core::type::TypeCode::Tuple;
    if (structToTuple || tupleWithConstantPairs) {
        const size_t fields = camel::core::aggregateSize(node->dataType());
        std::vector<bool> listed(fields, false);
        for (const size_t slot : fillSlots) {
            if (slot < fields) {
                listed[slot] = true;
            }
        }
        const std::optional<slot_t> templateSlot =
            !norm.empty() && norm.front() < function.nodeCount()
                ? function.view().constantOf(norm.front())
                : std::nullopt;
        for (size_t field = 0; field < fields && allCopied; ++field) {
            if (listed[field]) {
                continue;
            }
            if (tupleWithConstantPairs &&
                interiorPairOf(camel::core::aggregateElement(node->dataType(), field)) == nullptr) {
                // The fill leaves this member to its template. The boundary pair reads the field
                // by value, so record the template's constant; a member with no tangent space has
                // no tangent of its own. A template that is not a constant has no value to record.
                if (templateSlot.has_value()) {
                    Type *fieldType = camel::core::aggregateElement(node->dataType(), field);
                    const gc_node_ref_t constant =
                        transaction.edit().materializeBorrowedStaticValue(
                            camel::core::rtdata::fromSlot<const ::Tuple *>(*templateSlot)
                                ->slotAt(field),
                            fieldType,
                            0);
                    templateOnlyFields.emplace_back(field, constant);
                }
                continue;
            }
            if (!templateSlot.has_value()) {
                allCopied = false;
                break;
            }
            Type *fieldType              = camel::core::aggregateElement(node->dataType(), field);
            const gc_node_ref_t constant = transaction.edit().materializeBorrowedStaticValue(
                structToTuple
                    ? camel::core::rtdata::fromSlot<const ::Struct *>(*templateSlot)->slotAt(field)
                    : camel::core::rtdata::fromSlot<const ::Tuple *>(*templateSlot)->slotAt(field),
                fieldType,
                0);
            const bool paired        = interiorPairOf(fieldType) != nullptr;
            const gc_node_ref_t zero = paired ? zeroConstantFor(fieldType) : rt::kInvalidNodeRef;
            if (paired && zero == rt::kInvalidNodeRef) {
                allCopied = false;
                break;
            }
            values.push_back(paired ? liftedPair(fieldType, constant, zero) : constant);
            memberParts.emplace_back(constant, zero);
            memberTangents.push_back(zero);
            fillSlots.push_back(field);
        }
        if (!allCopied) {
            return std::nullopt;
        }
    }
    const bool typeIsTuple     = node->dataType() != nullptr &&
                                 node->dataType()->code() == camel::core::type::TypeCode::Tuple;
    const size_t arity         = typeIsTuple ? static_cast<TupleType *>(node->dataType())->size()
                                 : structToTuple ? camel::core::aggregateSize(node->dataType())
                                                 : members.size();
    gc_node_ref_t templateCopy = !structToTuple && !norm.empty() &&
                                         norm.front() < function.nodeCount() && copied[norm.front()]
                                     ? copyOf[norm.front()]
                                     : rt::kInvalidNodeRef;
    const gc_node_ref_t fillTemplate =
        templateCopy != rt::kInvalidNodeRef
            ? templateCopy
            : transaction.edit().materializeStaticValue(
                  camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                      ::Tuple::create(arity, mm::autoSpace())),
                  const_cast<Type *>(fillType));
    const std::vector<rt::gc_slot_idx_t> madeSlots(fillSlots.begin(), fillSlots.end());
    const gc_node_ref_t made = transaction.edit().addConstruction(
        const_cast<Type *>(fillType),
        fillTemplate,
        values,
        madeSlots);
    copyOf[ref] = made;
    copied[ref] = true;
    ++copiedKinds;
    if (mixedFillType != nullptr) {
        std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> byField(
            arity,
            {rt::kInvalidNodeRef, rt::kInvalidNodeRef});
        for (size_t i = 0; i < fillSlots.size() && i < memberParts.size(); ++i) {
            if (fillSlots[i] < arity) {
                byField[fillSlots[i]] = memberParts[i];
            }
        }
        for (const auto &[field, constant] : templateOnlyFields) {
            if (field < byField.size()) {
                byField[field] = {constant, rt::kInvalidNodeRef};
            }
        }
        fieldsOfStructFill[made] = std::move(byField);
    } else if (
        node->dataType() != nullptr &&
        node->dataType()->code() == camel::core::type::TypeCode::Struct) {
        // A struct the lift carries as it stands (no member the lift pairs: a closure member is
        // the one such case) still records which value each field holds, so a reader of a
        // function member answers the lifted self the fill stored rather than a plain read of
        // the source-shaped struct.
        const size_t fields = camel::core::aggregateSize(node->dataType());
        std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> byField(
            fields,
            {rt::kInvalidNodeRef, rt::kInvalidNodeRef});
        for (size_t i = 0; i < fillSlots.size() && i < values.size(); ++i) {
            if (fillSlots[i] < fields) {
                byField[fillSlots[i]] = {
                    values[i],
                    i < memberTangents.size() ? memberTangents[i] : rt::kInvalidNodeRef};
            }
        }
        fieldsOfStructFill[made] = std::move(byField);
    }
    // A projection of this tuple is its member's half, not an index into a tuple built
    // for readers who want the whole thing (see `membersOfFill`).
    if (typeIsTuple) {
        // By *slot*, not by position: a payload may list only some of the tuple's slots
        // and take the rest from the template, and a slot the payload does not list is
        // the template's constant, not the next listed member. A slot with no member
        // stays invalid, so a projection of it is copied as the projection it is.
        std::vector<gc_node_ref_t> bySlot(arity, rt::kInvalidNodeRef);
        if (fill) {
            const std::vector<rt::gc_slot_idx_t> &slots = fill->slots;
            for (size_t i = 0; i < slots.size() && i < values.size(); ++i) {
                if (slots[i] >= 0 && static_cast<size_t>(slots[i]) < arity) {
                    bySlot[static_cast<size_t>(slots[i])] = values[i];
                }
            }
        }
        membersOfFill[made] = std::move(bySlot);
        if (fill) {
            const std::vector<rt::gc_slot_idx_t> &slots = fill->slots;
            for (size_t i = 0; i < slots.size() && i < memberTangents.size(); ++i) {
                if (slots[i] >= 0 && static_cast<size_t>(slots[i]) < arity) {
                }
            }
        }
    }
    if (node->dataType() != nullptr &&
        node->dataType()->code() == camel::core::type::TypeCode::Array) {
        const size_t count = arity;
        std::vector<gc_node_ref_t> bySlot(count, rt::kInvalidNodeRef);
        for (size_t i = 0; i < fillSlots.size() && i < memberValues.size(); ++i) {
            if (fillSlots[i] < count) {
                bySlot[fillSlots[i]] = memberValues[i];
            }
        }
        arrayFillMembers[made] = std::move(bySlot);
    }
    if (pairOf(node->dataType()) != nullptr) {
        // The components in slot order, with a zero for every slot the payload leaves
        // to the template. A tuple's components are its fields, at their own types; an
        // array's are its elements, all at the element type -- both are `Self` only
        // when every component is, which is what `pairOf` answers, so the tangent is
        // one fill of the same shape over the components' tangents (design
        // principles 12.1).
        const auto *tuple = typeIsTuple ? static_cast<TupleType *>(node->dataType()) : nullptr;
        const auto *array = node->dataType() != nullptr &&
                                    node->dataType()->code() == camel::core::type::TypeCode::Array
                                ? static_cast<ArrayType *>(node->dataType())
                                : nullptr;
        // A struct is built field by field the way a tuple is, and its tangent is the
        // struct of the fields' tangents -- the same type when every field is its own
        // tangent space, which is the only case this block is entered for.
        const bool isStruct = node->dataType() != nullptr &&
                              node->dataType()->code() == camel::core::type::TypeCode::Struct;
        const std::vector<rt::gc_slot_idx_t> &listed = fill->slots;
        std::vector<gc_node_ref_t> components(arity, rt::kInvalidNodeRef);
        bool complete = true;
        for (size_t i = 0; i < listed.size() && i < memberTangents.size(); ++i) {
            if (listed[i] < 0 || static_cast<size_t>(listed[i]) >= arity) {
                complete = false;
                break;
            }
            const size_t at = static_cast<size_t>(listed[i]);
            components[at]  = memberTangents[i];
            if (components[at] == rt::kInvalidNodeRef) {
                // A listed member with no tangent of its own (a constant, a discrete value the
                // construction lists beside the floats): its component is the zero of its own type.
                components[at] = zeroConstantFor(
                    isStruct           ? camel::core::aggregateElement(node->dataType(), at)
                    : tuple != nullptr ? tuple->typeAt(at)
                                       : array->elemType());
            }
            complete = complete && components[at] != rt::kInvalidNodeRef;
        }
        for (size_t s = 0; complete && s < arity; ++s) {
            if (components[s] == rt::kInvalidNodeRef) {
                components[s] = zeroConstantFor(
                    isStruct           ? camel::core::aggregateElement(node->dataType(), s)
                    : tuple != nullptr ? tuple->typeAt(s)
                                       : array->elemType());
                complete = components[s] != rt::kInvalidNodeRef;
            }
        }
        if (complete) {
            std::vector<size_t> slots(arity);
            for (size_t s = 0; s < arity; ++s) {
                slots[s] = s;
            }
            tangentOf[ref] = fillWithPayload(node->dataType(), slots, components);
            if (tuple != nullptr) {
                membersOfFill[tangentOf[ref]] = components;
            }
        }
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftAccs(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A projection out of an aggregate: `.0` of a tuple state, `.a` of a struct state.
    // Its value is the projection of the aggregate's value and its tangent is the
    // projection of the aggregate's tangent, at the same member -- the tangent of an
    // aggregate is the aggregate of its members' tangents (design principles 12.1), so
    // the j-th member's tangent is the j-th tangent. A tuple names its member by number
    // and a struct by key, and both are written as they are read: the draft has both
    // forms
    // (`addMemberReadNode(type, tupleIndex)` and `addMemberReadNode(type, structKey)`), and reading
    // a keyed access by the number the payload carries would project another member.
    const std::optional<MemberRead> read = memberReadOf(function, ref);
    const auto inputs                    = function.normInputsOf(ref);
    // A terminal-record loop carries no delivered sequence: a projection that selected one of
    // its sequence components reads the record itself. Its readers (`len`, `last`, `last_or`)
    // are lifted from the record's terminal and rounds members; the projection must not be
    // rebuilt over the record, whose member at that place is a different value.
    if (read.has_value() && read->kind == rt::MemberKind::TupleIndex) {
        const gc_node_ref_t base = rt::valueBehindGates(function, read->value);
        if (const auto at = terminalLoops.find(base);
            at != terminalLoops.end() &&
            static_cast<size_t>(read->place) >= at->second.sequenceStart &&
            (at->second.sequenceEnd == 0 ||
             static_cast<size_t>(read->place) < at->second.sequenceEnd)) {
            copyOf[ref] = at->second.record;
            copied[ref] = true;
            ++copiedKinds;
            return std::nullopt;
        }
    }
    // The projection's aggregate is its first normal input: a member read is a call of
    // `:op/access` (by place) or `:op/access_key` (by name), whose only normal input is the
    // aggregate -- the member travels as that call's `with` argument -- so `front()` is the
    // aggregate, and there is no second normal input for it to be mistaken for.
    if (!read.has_value() || inputs.empty() || inputs.front() >= function.nodeCount() ||
        !copied[inputs.front()]) {
        return std::nullopt;
    }
    const bool tupleIndexed = read->kind == rt::MemberKind::TupleIndex;
    const bool keyed        = read->kind == rt::MemberKind::StructKey;
    const auto project      = [&](gc_node_ref_t from) {
        const gc_node_ref_t projection =
            keyed ? transaction.edit().addMemberReadNode(node->dataType(), read->key)
                  : transaction.edit().addMemberReadNode(node->dataType(), read->place);
        transaction.edit().setNormInputs(projection, std::span<const gc_node_ref_t>(&from, 1));
        return projection;
    };
    const gc_node_ref_t tuple = inputs.front();
    // Which node a projection reads, and what type the projection has, is `Lift<...>`
    // of the aggregate and of the member (`liftedShapeOf`) -- the law again, not a kind
    // test here. A pair-shaped aggregate is carried as the walk's two halves, and
    // projecting its j-th member is projecting each half at j. An aggregate that lifts
    // by component *is* its lifted value, and its j-th member is `Lift<Tj>` already, so
    // the projection is that member and the node has no tangent half of its own.
    const rt::GCNode *tupleFace = nodeOf(function, tuple);
    const LiftedShape aggregate =
        liftedShapeOf(tupleFace != nullptr ? const_cast<Type *>(tupleFace->dataType()) : nullptr);
    const gc_node_ref_t source =
        valueOf[tuple] != rt::kInvalidNodeRef ? valueOf[tuple] : copyOf[tuple];
    // A struct with a discrete member has no tangent space, and the lift carries it as
    // the tuple of its members' lifts (`mixedMemberTypeOf`), in the struct's field
    // order; so does the value of a call that writes captured variables, which is its
    // value followed by the new versions. Such a value is read by the field's **index**
    // in the original struct type: the lifted value has no names. Which form the copy
    // has is read off the copy, not guessed from the original's type, because a struct
    // that arrives as a parameter or a call's result is carried as it is and is read by
    // name. The struct has a gradient type of its own (the fields that have one), so
    // `liftedShapeOf` calls it a pair; the lifted value is not that pair and is read as
    // the aggregate with no shape of its own below.
    std::optional<size_t> liftedField;
    if (tupleFace != nullptr && tupleFace->dataType() != nullptr &&
        (keyed
             ? tupleFace->dataType()->code() == camel::core::type::TypeCode::Struct
             : (tupleFace->kind == rt::GCNodeKind::Func || function.view().isBranchValue(tuple)) &&
                   tupleFace->dataType()->code() == camel::core::type::TypeCode::Tuple)) {
        Type *liftedStruct = mixedMemberTypeOf(const_cast<Type *>(tupleFace->dataType()));
        if (liftedStruct != nullptr) {
            // A join's type is written when its branch is closed, after the walk, and
            // from this same answer (`mixedMemberTypeOf` of the join's type), so a join
            // of such a struct is the lifted tuple whatever its node says now.
            if (function.view().isBranchValue(tuple) ||
                transaction.edit().node(copyOf[tuple])->header.dataType == liftedStruct) {
                liftedField =
                    keyed
                        ? static_cast<const camel::core::type::StructType *>(tupleFace->dataType())
                              ->findField(read->key)
                        : std::optional<size_t>(read->place);
                if (!liftedField.has_value()) {
                    return std::nullopt;
                }
            }
        }
    }
    // The member read the walk writes, at the type it is given: by index into the
    // lifted tuple, or by the key / place the original wrote.
    const auto addMemberRead = [&](Type *type) {
        return liftedField.has_value() ? transaction.edit().addMemberReadNode(type, *liftedField)
               : keyed                 ? transaction.edit().addMemberReadNode(type, read->key)
                                       : transaction.edit().addMemberReadNode(type, read->place);
    };
    // The value of a loop with several states (or with collection slots) is a tuple
    // with one lifted member per state -- a pair for a state that has a tangent space,
    // the value itself for one that has none (`liftedLoopValueType`) -- and not the
    // pair of the whole tuple, which is what the type of the tuple alone would say.
    // So a member is read at its own lifted shape, and a pair member is read through
    // its two halves like every other pair.
    if (const rt::GCNode *loopFace = nodeOf(function, tuple);
        loopFace != nullptr && loopFace->kind == rt::GCNodeKind::Loop) {
        const auto *loopBody = nodeBodyOrNull<rt::GCLoopBody>(function, tuple);
        // A loop whose value has a pair as a whole -- every state has a tangent space,
        // so a struct or a tuple of floats -- is read through that pair below; only a
        // value that mixes states with and without one is read member by member here.
        if (loopBody != nullptr && interiorPairOf(loopFace->dataType()) == nullptr &&
            loopStateCountOf(tuple, *loopBody) + loopBody->collectionCount > 1 && tupleIndexed &&
            node->dataType() != nullptr) {
            TupleType *memberPair = interiorPairOf(node->dataType());
            Type *memberType =
                memberPair != nullptr ? static_cast<Type *>(memberPair) : node->dataType();
            const gc_node_ref_t member =
                transaction.edit().addMemberReadNode(memberType, read->place);
            transaction.edit().setNormInputs(member, std::span<const gc_node_ref_t>(&source, 1));
            copied[ref] = true;
            ++copiedKinds;
            if (memberPair != nullptr) {
                // A node's copy is its value, and its tangent is a node of its own:
                // the pair is only where the two halves are read from.
                const gc_node_ref_t half =
                    transaction.edit().addMemberReadNode(node->dataType(), 0);
                transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&member, 1));
                const gc_node_ref_t halfTangent =
                    transaction.edit().addMemberReadNode(node->dataType(), 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&member, 1));
                copyOf[ref]    = half;
                valueOf[ref]   = half;
                tangentOf[ref] = halfTangent;
            } else {
                copyOf[ref]  = member;
                valueOf[ref] = member;
            }
            return std::nullopt;
        }
    }
    if (liftedField.has_value()) {
        if (const auto fields = fieldsOfStructFill.find(copyOf[tuple]);
            fields != fieldsOfStructFill.end() && *liftedField < fields->second.size() &&
            fields->second[*liftedField].first != rt::kInvalidNodeRef) {
            const auto &[fieldValue, fieldTangent] = fields->second[*liftedField];
            copyOf[ref]                            = fieldValue;
            valueOf[ref]                           = fieldValue;
            tangentOf[ref]                         = fieldTangent;
            copied[ref]                            = true;
            ++copiedKinds;
            return std::nullopt;
        }
    }
    if (!liftedField.has_value() && keyed && node->dataType() != nullptr &&
        node->dataType()->code() == camel::core::type::TypeCode::Function && tupleFace != nullptr &&
        tupleFace->dataType() != nullptr &&
        tupleFace->dataType()->code() == camel::core::type::TypeCode::Struct) {
        // A struct carried as it stands whose field holds the lifted closure the body filled
        // (`liftFill`): the member read is that value, the lifted self, not a read of the
        // source-shaped struct. A field with no value the fill recorded keeps the plain read.
        if (const auto fields = fieldsOfStructFill.find(copyOf[tuple]);
            fields != fieldsOfStructFill.end()) {
            const auto field =
                static_cast<const camel::core::type::StructType *>(tupleFace->dataType())
                    ->findField(read->key);
            if (field.has_value() && *field < fields->second.size() &&
                fields->second[*field].first != rt::kInvalidNodeRef) {
                const auto &[fieldValue, fieldTangent] = fields->second[*field];
                copyOf[ref]                            = fieldValue;
                valueOf[ref]                           = fieldValue;
                tangentOf[ref]                         = fieldTangent;
                copied[ref]                            = true;
                ++copiedKinds;
                return std::nullopt;
            }
        }
    }
    if (aggregate.type == nullptr || liftedField.has_value()) {
        // An aggregate with no lifted shape *of its own* -- a loop's value whose state
        // carries an iterator, `(int.., bool, float)` -- is still carried member by
        // member (`liftedLoopValueType`): a member with a pair is that pair, and a
        // member with no tangent space stays the value it is. So a projection of such
        // an aggregate is a projection **of its lifted value**, at the member's own
        // lifted shape -- and a member that does not lift is the projection it is.
        // Refusing was refusing the loop's own escape.
        // A member of an aggregate lifted by member is a pair exactly when
        // `mixedMemberTypeOf` made it one -- `pairOf`, the same question -- and not
        // when the user-facing gradient type has a slot for it (an `int` has one, and
        // the lifted aggregate keeps the `int` as it is: a loop's value that carries a
        // range holds its round counter that way). A function member is the one other
        // shape the law answers, its lifted signature.
        LiftedShape memberShape;
        if (node->dataType() != nullptr &&
            node->dataType()->code() == camel::core::type::TypeCode::Function) {
            memberShape = liftedShapeOf(node->dataType());
        } else {
            TupleType *memberPair = interiorPairOf(node->dataType());
            memberShape           = LiftedShape{memberPair, memberPair != nullptr};
        }
        if (memberShape.type != nullptr) {
            copyOf[ref] = addMemberRead(memberShape.type);
            transaction.edit().setNormInputs(
                copyOf[ref],
                std::span<const gc_node_ref_t>(&source, 1));
            copied[ref] = true;
            ++copiedKinds;
            if (node->dataType() != nullptr &&
                node->dataType()->code() == camel::core::type::TypeCode::Function) {
                // A function member's read is typed the member's lifted closure (`liftedShapeOf`):
                // the read is the member's lifted self in the lifted aggregate.
                liftedSelves.insert(copyOf[ref]);
            }
            if (memberShape.pair) {
                const gc_node_ref_t half =
                    transaction.edit().addMemberReadNode(node->dataType(), 0);
                transaction.edit().setNormInputs(
                    half,
                    std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                const gc_node_ref_t halfTangent =
                    transaction.edit().addMemberReadNode(node->dataType(), 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                valueOf[ref]   = half;
                tangentOf[ref] = halfTangent;
            } else {
                valueOf[ref] = copyOf[ref];
            }
        } else if (node->dataType() != nullptr) {
            copyOf[ref] = addMemberRead(node->dataType());
            transaction.edit().setNormInputs(
                copyOf[ref],
                std::span<const gc_node_ref_t>(&source, 1));
            copied[ref] = true;
            ++copiedKinds;
        }
        return std::nullopt;
    }
    // A member of a tuple this transform filled is that member's own node, not a
    // projection of the tuple: the fill exists so a reader of the *whole* tuple sees
    // what the program sees, and a reader of one member has no business reading every
    // member (and, for a lifted loop's value tuple, reaching the loop's other
    // component, as `(loop t = (x, x) ...).1` would).
    const auto memberHalf = [&](gc_node_ref_t from) -> gc_node_ref_t {
        const auto at = tupleIndexed ? membersOfFill.find(from) : membersOfFill.end();
        if (at == membersOfFill.end() || read->place >= at->second.size()) {
            return rt::kInvalidNodeRef;
        }
        return at->second[read->place];
    };
    if (!aggregate.pair) {
        const LiftedShape memberShape = liftedShapeOf(node->dataType());
        if (memberShape.type == nullptr) {
            // A member with no tangent space has no lifted shape of its own, and the
            // aggregate's lifted value keeps that member as the value it is
            // (`liftedLoopValueType`: a member with no pair stays as it is). So the
            // projection is the projection, at the member's own type, over the
            // aggregate's value. Left uncopied, the loop's state fill found no member
            // for it and the branch above it answered "no arms".
            if (node->dataType() != nullptr &&
                !camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
                copyOf[ref] =
                    keyed ? transaction.edit().addMemberReadNode(node->dataType(), read->key)
                          : transaction.edit().addMemberReadNode(node->dataType(), read->place);
                transaction.edit().setNormInputs(
                    copyOf[ref],
                    std::span<const gc_node_ref_t>(&source, 1));
                copied[ref] = true;
                ++copiedKinds;
            } else {
            }
            return std::nullopt;
        }
        // An aggregate the lift carries as it stands -- its copy has the aggregate's own type: a
        // port (a captured or passed value), a constant, a member read, the answer of a call or
        // of an operator that was copied and not lifted -- holds its members at their own types.
        // The member is read at its own type, a function member as the function it is, a number
        // as the number: the lifted shape of the member would name a type the value does not
        // have. A tuple of function values is such a value (`liftedValueTypeOf`: a value of a
        // type that is not a function is its own value, and the function is lifted where it is
        // used as a function value, `liftedValueOf`); a call of that function then goes through
        // the lifted closure the use made. A tuple the body builds is lifted member by member
        // (`liftFill`), so its copy is the lifted type and its members are read at their lifted
        // shapes below. Which of the two an aggregate is is read off the copy, not off the kind
        // of the node that answers it: a capture port of a tuple of closures is carried as it
        // stands exactly as a call's answer is.
        const bool carriedAsItStands =
            nodeCaseOf(function, tuple) != NodeCase::Fill && copyOf[tuple] != rt::kInvalidNodeRef &&
            transaction.edit().node(copyOf[tuple])->header.dataType == tupleFace->dataType();
        if (carriedAsItStands && node->dataType() != nullptr) {
            copyOf[ref] = keyed
                              ? transaction.edit().addMemberReadNode(node->dataType(), read->key)
                              : transaction.edit().addMemberReadNode(node->dataType(), read->place);
            transaction.edit().setNormInputs(
                copyOf[ref],
                std::span<const gc_node_ref_t>(&source, 1));
            copied[ref] = true;
            ++copiedKinds;
            return std::nullopt;
        }
        const gc_node_ref_t valueMember = memberHalf(copyOf[tuple]);
        if (valueMember != rt::kInvalidNodeRef) {
            copyOf[ref] = valueMember;
        } else {
            const gc_node_ref_t liftedAggregate = copyOf[tuple];
            copyOf[ref] = keyed
                              ? transaction.edit().addMemberReadNode(memberShape.type, read->key)
                              : transaction.edit().addMemberReadNode(memberShape.type, read->place);
            transaction.edit().setNormInputs(
                copyOf[ref],
                std::span<const gc_node_ref_t>(&liftedAggregate, 1));
        }
        copied[ref] = true;
        ++copiedKinds;
        if (node->dataType() != nullptr &&
            node->dataType()->code() == camel::core::type::TypeCode::Function) {
            // A function member read out of the lifted aggregate at the lifted signature
            // (`liftedShapeOf`) is the member's lifted self.
            liftedSelves.insert(copyOf[ref]);
        }
        if (memberShape.pair) {
            // The member lifts to its own pair, so a reader of the member's value (or
            // of its tangent) reads the pair's halves -- the same two projections every
            // pair-shaped value is read through.
            const gc_node_ref_t half = transaction.edit().addMemberReadNode(node->dataType(), 0);
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&copyOf[ref], 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(node->dataType(), 1);
            transaction.edit().setNormInputs(
                halfTangent,
                std::span<const gc_node_ref_t>(&copyOf[ref], 1));
            valueOf[ref]   = half;
            tangentOf[ref] = halfTangent;
        } else {
            valueOf[ref] = copyOf[ref];
        }
        return std::nullopt;
    }
    // A member of a mixed construction (a tuple that holds a number beside a value with a pair) is
    // that member's own value and tangent, as the construction recorded them.
    if (tupleIndexed) {
        if (const auto fields = fieldsOfStructFill.find(copyOf[tuple]);
            fields != fieldsOfStructFill.end() && read->place < fields->second.size() &&
            fields->second[read->place].first != rt::kInvalidNodeRef) {
            const auto &[fieldValue, fieldTangent] = fields->second[read->place];
            copyOf[ref]                            = fieldValue;
            valueOf[ref]                           = fieldValue;
            tangentOf[ref]                         = fieldTangent;
            copied[ref]                            = true;
            ++copiedKinds;
            return std::nullopt;
        }
    }
    const gc_node_ref_t valueMember = memberHalf(source);
    copyOf[ref] = valueMember != rt::kInvalidNodeRef ? valueMember : project(source);
    copied[ref] = true;
    ++copiedKinds;
    if (tangentOf[tuple] != rt::kInvalidNodeRef) {
        const gc_node_ref_t tangentMember = memberHalf(tangentOf[tuple]);
        tangentOf[ref] =
            tangentMember != rt::kInvalidNodeRef ? tangentMember : project(tangentOf[tuple]);
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftPick(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // The condition is wired after the walk, because it is a value the walk has not
    // reached yet. What the branch does not change is the condition itself: it is
    // copied as written and read by the Pick, never differentiated -- the choice of arm
    // is not a value the derivative flows through.
    const auto *body = nodeBodyOrNull<rt::GCPickBody>(function, ref);
    const auto at    = branchOfPick.find(ref);
    if (body == nullptr || at == branchOfPick.end()) {
        complete = false;
        return std::nullopt;
    }
    copyOf[ref] = at->second.pick();
    copied[ref] = true;
    ++copiedKinds;
    bool readByAnOperator = false;
    for (gc_node_ref_t reader = 0; !readByAnOperator && reader < function.nodeCount(); ++reader) {
        const rt::GCNode *readerNode = nodeOf(function, reader);
        if (readerNode == nullptr || readerNode->kind == rt::GCNodeKind::Gate) {
            continue;
        }
        for (const auto inputs : {function.normInputsOf(reader), function.withInputsOf(reader)}) {
            readByAnOperator =
                readByAnOperator || std::find(inputs.begin(), inputs.end(), ref) != inputs.end();
        }
    }
    if (pairIsTheCopy.contains(ref) && readByAnOperator) {
        // The branch carries the pair its arms wrote, so a reader that is not the exit
        // takes the value and the tangent apart: the two halves are projections of the
        // pair, the same reading a loop-carried state port gets. Without them a value
        // chosen by a branch and then used by an operator had no tangent to hand it.
        const gc_node_ref_t joined = at->second.pick();
        const gc_node_ref_t half   = transaction.edit().addMemberReadNode(node->dataType(), 0);
        transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&joined, 1));
        const gc_node_ref_t halfTangent = transaction.edit().addMemberReadNode(node->dataType(), 1);
        transaction.edit().setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&joined, 1));
        valueOf[ref]   = half;
        tangentOf[ref] = halfTangent;
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftGate(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A gate forwards its **first** input and waits on its sync predecessors
    // (`camel/runtime/graph.h`). Copied as a gate with the same waits in the same kind it
    // was written in, because the waits are the gate: a wait left behind would stop a
    // statement of the body from running, and one re-added from outside the body would
    // run a statement where nobody wrote it. The waits are the sync predecessors read here
    // (`src/kernel/facts/facts.cpp`, "GATE node without a wait").
    // The value it forwards is the copy of what it forwarded, and its type is that
    // value's lifted shape: a state tuple with a paired member (`mixedMemberTypeOf`) is
    // what a loop's body exit gate carries.
    const gc_node_ref_t forwarded = valueBehindGates(function, ref);
    if (forwarded == rt::kInvalidNodeRef || forwarded >= function.nodeCount() ||
        !copied[forwarded]) {
        complete = false;
        return std::nullopt;
    }
    // A gate hands on the value the body wrote, so its type is the type of the copy it
    // forwards: the lift decided that type once, where the value was copied, and a gate
    // stands on exactly that value. Lifting it here instead makes a second decision
    // about the same node -- a gate lifted to `(float, float)` in front of a copy the
    // lift left a `float` is the edge invariant's "forwards a float as a (float,
    // float)" (kernel/runtime, the gate's type against the value it forwards). Read
    // from the copy, the two agree by construction: whether a value is lifted is one
    // place's answer, not the gate's.
    Type *gateType           = transaction.edit().node(copyOf[forwarded])->header.dataType;
    const gc_node_ref_t gate = addCopiedGate(ref, gateType, copyOf[forwarded]);
    if (gate == rt::kInvalidNodeRef) {
        complete = false;
        return std::nullopt;
    }
    copyOf[ref] = gate;
    copied[ref] = true;
    ++copiedKinds;
    if (liftedSelfOf(copyOf[forwarded]) != rt::kInvalidNodeRef) {
        // A gate forwards the value it copied, lifted self and all: the gate hands on the same
        // lifted self, it does not make one.
        liftedSelves.insert(gate);
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftFunc(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A `Func` node names its callee graph, and it is one of two things: a function
    // *value* (a type of the function code, carried as it is -- nothing differentiates
    // through a value) or the call itself (the type is the callee's result and the norm
    // inputs are the arguments). A call is lifted as a call: the lifted callee takes
    // pairs and answers with one, so the arguments go in as `(value, tangent)` and the
    // readers of the result project the pair.
    {
        bool handled  = false;
        auto terminal = liftTerminalReader(ref, node, region, handled);
        if (handled) {
            return terminal;
        }
    }
    if (liftedCalleeOf.find(ref) == liftedCalleeOf.end() && terminalReaderCall(ref) &&
        !liftFuncValue(ref)) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    if (constantCalls.contains(ref)) {
        // A call to a function of no ordinary parameters: the value the call answers is
        // the whole of what moves, and nothing of it does (the pre-pass says why). So
        // the call is copied as it stands -- the same callee graph, in this program --
        // and the answer's tangent is the zero of its own type: the constant the space
        // registers when the type states one, and otherwise the space's own
        // `zerosLikeUri` over this very value, which reads the shape the type leaves
        // open
        // (`zeroOfValueAtRunTime`). A tangent that neither can write stays absent, and
        // the walk refuses the body where it reads it, exactly as it did before.
        const GraphId calleeId   = calleeIdAt(ref);
        const gc_node_ref_t made = transaction.edit().addFuncNode(calleeId, node->dataType());
        transaction.edit().addDependency(calleeId);
        // The callee may take ordinary parameters all the same (an answer with no
        // tangent space is copied however many it takes), and it is called with what
        // the original passed: the value half of each argument, since nothing here
        // moves.
        const auto valueHalfOf = [&](gc_node_ref_t input) {
            return valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
        };
        std::vector<gc_node_ref_t> arguments;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            arguments.push_back(valueHalfOf(input));
        }
        if (!arguments.empty()) {
            transaction.edit().setNormInputs(made, arguments);
        }
        std::vector<gc_node_ref_t> carries;
        for (gc_node_ref_t input : function.withInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            carries.push_back(valueHalfOf(input));
        }
        if (!carries.empty()) {
            transaction.edit().setWithInputs(made, carries);
        }
        // An effectful callee is copied the way it was written: a statement is executed
        // because it sits on the `sync` chain, and a print among them is why the chain
        // exists (`modules/transforms/jvp.cpp`, the operator case).
        std::vector<gc_node_ref_t> waits;
        // The waits are the node's `sync` predecessors, one query of the view
        // (`predecessors(ref, Sync)` answers the same `pred` list this read out
        // of the frozen edge records, in the same order).
        for (const camel::graph::NodeRef edge :
             function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            if (edge < function.nodeCount() && copied[edge]) {
                waits.push_back(copyOf[edge]);
            }
        }
        if (!waits.empty()) {
            transaction.edit().setSyncInputs(made, waits);
        }
        const camel::graph::NodeRef chainPrev = function.view().chainPrevOf(ref);
        if (chainPrev != camel::graph::kNoNode && chainPrev < function.nodeCount() &&
            copied[chainPrev]) {
            transaction.edit().setChainPrev(made, copyOf[chainPrev]);
        }
        copyOf[ref] = made;
        copied[ref] = true;
        ++copiedKinds;
        if (camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
            const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
            tangentOf[ref]                   = constantZero != rt::kInvalidNodeRef
                                                   ? constantZero
                                                   : zeroOfValueAtRunTime(made, node->dataType());
        }
        return std::nullopt;
    }
    if (const auto stubAt = reverseStubAt.find(ref); stubAt != reverseStubAt.end()) {
        // A call of a function declared with `#vjp(rule)`: the original call, for the
        // value, and a call of the function's stub, for the tangent (`reverseStubOf`).
        // The stub takes the values and then their directions, and the call records
        // which arguments are directions, as a rule's tangent call does, so `split`
        // carries the values it reads and `transpose` reads the rule from it.
        const GraphId calleeId = calleeIdAt(ref);
        std::vector<gc_node_ref_t> values;
        std::vector<gc_node_ref_t> tangents;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            values.push_back(
                valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
            const gc_node_ref_t tangent = tangentSlotOf(input, nodeOf(function, input));
            if (tangent == rt::kInvalidNodeRef) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            tangents.push_back(tangent);
        }
        const LiftedShape answered = liftedShapeOf(const_cast<Type *>(node->dataType()));
        if (!answered.pair || answered.type == nullptr) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        Type *const tangentType   = static_cast<TupleType *>(answered.type)->typeAt(1);
        const gc_node_ref_t value = transaction.edit().addFuncNode(
            calleeId,
            node->dataType(),
            0,
            transaction.edit().allocateRuntimeSlot(node->dataType()));
        transaction.edit().addDependency(calleeId);
        if (!values.empty()) {
            transaction.edit().setNormInputs(value, values);
        }
        std::vector<gc_node_ref_t> arguments = values;
        arguments.insert(arguments.end(), tangents.begin(), tangents.end());
        const gc_node_ref_t direction = transaction.edit().addFuncNode(
            stubAt->second,
            tangentType,
            0,
            transaction.edit().allocateRuntimeSlot(tangentType));
        transaction.edit().addDependency(stubAt->second);
        transaction.edit().setNormInputs(direction, arguments);
        // The call is executed where it sat on the `sync` chain, as every copied call
        // is.
        std::vector<gc_node_ref_t> waits;
        for (const camel::graph::NodeRef edge :
             function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            if (edge < function.nodeCount() && copied[edge]) {
                waits.push_back(copyOf[edge]);
            }
        }
        if (!waits.empty()) {
            transaction.edit().setSyncInputs(value, waits);
        }
        const camel::graph::NodeRef chainPrev = function.view().chainPrevOf(ref);
        if (chainPrev != camel::graph::kNoNode && chainPrev < function.nodeCount() &&
            copied[chainPrev]) {
            transaction.edit().setChainPrev(value, copyOf[chainPrev]);
        }
        copyOf[ref]    = value;
        tangentOf[ref] = direction;
        copied[ref]    = true;
        ++copiedKinds;
        return std::nullopt;
    }
    const auto at = liftedCalleeOf.find(ref);
    if (at == liftedCalleeOf.end()) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    const camel::runtime::Program *const graphProgram = programOfGraph();
    auto *callee = graphProgram != nullptr ? graphProgram->graph(calleeIdAt(ref)) : nullptr;
    if (callee == nullptr) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // Which of the two this node is: a call, or a function value
    // (`isFunctionValueNode`, above -- the node's type against the callee's, not the
    // answer's kind).
    const bool isValue    = isFunctionValueNode(ref, *callee);
    const uint32_t moving = movingWithAt.contains(ref) ? movingWithAt.at(ref) : 0U;
    if (!isValue && refuseMovingWith(ref, callee, 0, moving)) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // A **call** is filled in against the callee's own lifted signature -- the one its
    // lift declared (`liftSignature`) -- so that signature is what says how long the
    // value half is. A function **value** a lifted body holds is the lifted closure:
    // the one form a function has in lifted code, typed by its lifted self (`Lift<F>`,
    // `liftedValueTypeOf`), and carried, not called.
    FunctionType *calleeLifted    = nullptr;
    FunctionType *calleeSignature = nullptr;
    if (isValue) {
        calleeSignature = tt::as_ptr<FunctionType>(liftedValueTypeOf(callee->funcType()));
        if (calleeSignature == nullptr) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
    } else {
        const auto declared = state.calleeTypes.find(calleeKey(calleeIdAt(ref), moving));
        calleeLifted = declared != state.calleeTypes.end()
                           ? declared->second
                           : liftSignature(callee->funcType(), moving, answerClosureMoves(*callee));
        if (calleeLifted == nullptr) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
    }
    // The arguments, in the order the lifted callee declares them: **every value
    // first**
    // -- the ordinary parameters -- and **their tangents after them**, in the same
    // order. A call that pushes each value with its tangent as it walks the inputs
    // passes
    // `(v1, d1, v2, d2)` to a callee whose list is `(v1, v2, d1, d2)`: right for one
    // parameter by accident, and refused for two (`split` reads the seam at `count / 2`
    // and finds a tangent where it wanted a value, as in
    // `vjp((rr) => mulxy(rr, 2.0))(3.0)`, "the value half reads the tangent of
    // parameter 0, which the forward half does not take").
    //
    // The value half's length is the callee's own answer, not this graph's guess: it is
    // `calleeLifted`'s first half, and a call whose inputs do not fill exactly one
    // value per slot and one tangent per slot is refused rather than misaligned -- a
    // call the run time checks by count would otherwise land every argument one place
    // off.
    // The lift's first half is the value segment of the callee's label: for a JvpTangent
    // application that is the projection's value count, not half of its whole parameter list.
    size_t valueSlots = calleeLifted != nullptr ? calleeLifted->normTypesCount() / 2 : 0;
    if (calleeLifted != nullptr && isLiftedCalleeType(calleeLifted)) {
        const std::optional<size_t> values = jvpValueCountOf(calleeLifted);
        if (!values.has_value()) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        valueSlots = *values;
    }
    std::vector<gc_node_ref_t> values;
    std::vector<gc_node_ref_t> tangents;
    std::vector<gc_node_ref_t> carries;
    std::vector<gc_node_ref_t> arguments;
    if (!isValue) {
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                if (refusal.stop.construct.empty() && input < function.nodeCount()) {
                    // A call the lift cannot build because an argument has no lifted
                    // form: the argument is named, not the call that reached it.
                    const rt::GCNode *argument = nodeOf(function, input);
                    const auto *oper = argument != nullptr && argument->kind == rt::GCNodeKind::Oper
                                           ? function.nodeBodyAs<rt::GCOperBody>(input)
                                           : nullptr;
                    refusal.stop.origin =
                        static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                    refusal.stop.construct = "an argument of a call with no lifted form";
                    refusal.stop.why       = std::format(
                        "the call passes {} and the walk stopped before it was lifted",
                        oper != nullptr
                            ? std::format("the result of the operator {}", oper->uri())
                            : std::format(
                                  "a node of kind {}",
                                  argument != nullptr ? static_cast<int>(argument->kind) : -1));
                }
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const rt::GCNode *in = nodeOf(function, input);
            gc_node_ref_t half =
                valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
            // A function-typed argument is handed over as its lifted self: the lifted callee's
            // port for it is the lifted closure type (`liftSignature`), so the value passed is
            // the one `liftedValueOf` answers for the argument. A value this lift already made
            // its own lifted self (`liftedSelves`) travels as it stands; the source's own type
            // says nothing about who made the value.
            if (in != nullptr && in->dataType() != nullptr &&
                in->dataType()->code() == TypeCode::Function &&
                liftedSelfOf(half) == rt::kInvalidNodeRef) {
                const gc_node_ref_t lifted =
                    liftedValueOf(input, const_cast<Type *>(in->dataType()));
                if (lifted == rt::kInvalidNodeRef) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                half = lifted;
            }
            // The lifted callee takes the value and its tangent as two ordinary
            // arguments (the signature is `(T, T) => ...`), not as one tuple -- and the
            // tangent goes into the second half of the list, so the two are collected
            // apart and joined below.
            values.push_back(half);
            const gc_node_ref_t tangent = tangentSlotOf(input, in);
            if (tangent == rt::kInvalidNodeRef) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            tangents.push_back(tangent);
        }
        const std::vector<gc_node_ref_t> withArgs = idListOf(function.withInputsOf(ref));
        for (size_t i = 0; i < withArgs.size(); ++i) {
            const gc_node_ref_t input = withArgs[i];
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const gc_node_ref_t half =
                valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
            // A `with` argument that moves is a parameter of the lifted callee
            // (`liftSignature`'s `movingWith`): its value goes after the ordinary
            // arguments' and its direction after theirs, so the callee reads a tangent
            // where it reads the weight. The others travel as they stand, value only:
            // a `with` value that cannot move has the zero for its tangent and the
            // callee keeps it in its `with` list.
            if (i < 32 && (moving >> i & 1U) != 0) {
                const rt::GCNode *withFace = nodeOf(function, input);
                gc_node_ref_t value        = half;
                if (withFace != nullptr && withFace->dataType() != nullptr &&
                    withFace->dataType()->code() == TypeCode::Function &&
                    liftedSelfOf(half) == rt::kInvalidNodeRef) {
                    const gc_node_ref_t lifted =
                        liftedValueOf(input, const_cast<Type *>(withFace->dataType()));
                    if (lifted == rt::kInvalidNodeRef) {
                        discardBranches();
                        return std::optional<bool>(fail(refusal));
                    }
                    value = lifted;
                }
                values.push_back(value);
                const gc_node_ref_t tangent = tangentSlotOf(input, nodeOf(function, input));
                if (tangent == rt::kInvalidNodeRef) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                tangents.push_back(tangent);
                continue;
            }
            carries.push_back(half);
        }
        if (values.size() != valueSlots) {
            // The call's inputs do not fill the callee's value half one slot each. A
            // call the run time checks by count would take every argument one place
            // off, so this is refused rather than written: the two lists have to be the
            // same list, and the callee's own signature is what says how long it is.
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        arguments.reserve(values.size() + tangents.size());
        arguments.insert(arguments.end(), values.begin(), values.end());
        arguments.insert(arguments.end(), tangents.begin(), tangents.end());
    }
    // The answer's shape is `Lift<call's value>`, read from the one law
    // (`liftedShapeOf`) and not from `pairOf` here: a pair-shaped answer is carried as
    // the walk's two halves, and an answer that lifts by component -- a call whose
    // answer is the function `vjp(f)` hands back -- **is** the lifted value and has no
    // tangent half of its own. `pairOf` answers null for the second shape, and asking
    // it alone refused a call the law carries.
    //
    LiftedShape answer =
        isValue ? LiftedShape{} : liftedShapeOf(const_cast<Type *>(node->dataType()));
    if (!isValue && answer.type == nullptr) {
        // A call whose answer this transform carries no lifted shape for: the lifted
        // callee would answer one, so the call cannot be copied either. Refused, not
        // guessed.
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    camel::core::type::Type *valueType =
        isValue ? static_cast<camel::core::type::Type *>(calleeSignature) : answer.type;
    // The lifted callee's own type names the value segment and the tangents after it; the call
    // carries no split of its own. A reader takes the layout from `Jvp<F, m>` /
    // `JvpTangent<F, T, m>`'s expansion, so values and tangents stay in flat order however
    // many values are themselves functions.
    const gc_node_ref_t made = transaction.edit().addFuncNode(
        at->second,
        valueType,
        0,
        transaction.edit().allocateRuntimeSlot(valueType));
    // A function value node's copy names the lifted callee and is typed the value's lifted self
    // (`liftedValueTypeOf`): it is the lifted closure this lift made. An answer that is itself a
    // function (`Lift<F>`) is the lifted self of the call's answer the same way; an answer that
    // lifts to a pair or a tuple is not a function value and its lifted self is read off it.
    if (valueType != nullptr && valueType->code() == TypeCode::Function &&
        (isValue ? (node->dataType() != nullptr &&
                    !valueType->equals(const_cast<Type *>(node->dataType())))
                 : true)) {
        liftedSelves.insert(made);
    }
    if (!isValue) {
        if (!arguments.empty()) {
            transaction.edit().setNormInputs(made, arguments);
        }
        if (!carries.empty()) {
            transaction.edit().setWithInputs(made, carries);
        }
        // The call runs where it sat on the chain of statements: a write or a print
        // written before it is carried by the call that waits for it, or it is dropped
        // at run time with nobody reading it.
        std::vector<gc_node_ref_t> order, sync;
        for (const camel::graph::NodeRef pred :
             function.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
            if (pred < function.nodeCount() && copied[pred]) {
                order.push_back(copyOf[pred]);
            }
        }
        for (const camel::graph::NodeRef pred :
             function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            if (pred < function.nodeCount() && copied[pred]) {
                sync.push_back(copyOf[pred]);
            }
        }
        if (!order.empty()) {
            transaction.edit().setOrderInputs(made, order);
        }
        if (!sync.empty()) {
            transaction.edit().setSyncInputs(made, sync);
        }
        const camel::graph::NodeRef chainPrev = function.view().chainPrevOf(ref);
        if (chainPrev != camel::graph::kNoNode && chainPrev < function.nodeCount() &&
            copied[chainPrev]) {
            transaction.edit().setChainPrev(made, copyOf[chainPrev]);
        }
    }
    copyOf[ref] = made;
    if (!isValue) {
        if (answer.pair) {
            const gc_node_ref_t half = transaction.edit().addMemberReadNode(node->dataType(), 0);
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&made, 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(node->dataType(), 1);
            transaction.edit().setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&made, 1));
            valueOf[ref]   = half;
            tangentOf[ref] = halfTangent;
            pairIsTheCopy.insert(ref);
        } else {
            // The answer carries the function component as its lifted self, and a
            // value component as its own pair: the call *is* the value, exactly as a
            // call through a value writes it (`Call`, below).
            valueOf[ref] = made;
        }
    }
    copied[ref] = true;
    ++copiedKinds;
    return std::nullopt;

    return std::nullopt;
}

const ::Function *JvpLift::capturedFunctionOf(gc_node_ref_t ref) const {
    if (closureSlots == nullptr || closureTypes == nullptr) {
        return nullptr;
    }
    const TupleType *graphClosure = function.closureType();
    if (graphClosure == nullptr || graphClosure->size() != closureTypes->size()) {
        // A graph the lift made from this one (a loop form, an inlined helper) does not close
        // over this function's table; its capture ports are not the slots of the value handed in.
        return nullptr;
    }
    const auto at = captureIndexOf.find(ref);
    if (at == captureIndexOf.end() || at->second >= closureTypes->size()) {
        return nullptr;
    }
    const Type *captureType = closureTypes->typeAt(at->second);
    if (captureType == nullptr || captureType->code() != TypeCode::Function) {
        return nullptr;
    }
    const ::Function *member = closureSlots->get<::Function *>(at->second);
    if (member == nullptr || member->graph() == nullptr) {
        return nullptr;
    }
    return member;
}

const ::Function *JvpLift::constantFunctionOf(gc_node_ref_t ref) const {
    if (nodeOf(function, ref) == nullptr || nodeOf(function, ref)->kind != rt::GCNodeKind::Data) {
        return nullptr;
    }
    const std::optional<slot_t> constant = function.view().constantOf(ref);
    if (!constant.has_value()) {
        return nullptr;
    }
    Type *constantType = const_cast<Type *>(function.view().typeOf(ref));
    if (constantType == nullptr || constantType->code() != TypeCode::Function) {
        return nullptr;
    }
    const ::Function *value = camel::core::rtdata::fromSlot<const ::Function *>(*constant);
    if (value == nullptr || value->graph() == nullptr) {
        return nullptr;
    }
    return value;
}

std::optional<gc_node_ref_t>
JvpLift::liftedCapturedFunction(const ::Function *member, Type *type, uint32_t withMoving) {
    const rt::GCGraph *code = member->graph();
    if (code == nullptr || code->funcType() == nullptr) {
        return std::nullopt;
    }
    // The code graph the captured value holds is the run time's, made in the program the value
    // names: its calls and the closed-over function values a BIND in it names resolve there, not
    // in the program this lift started in. Without that program the code cannot be lifted by name.
    const camel::runtime::Program *codeProgram =
        context != nullptr
            ? camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                  *code,
                  member->envTable())
            : nullptr;
    if (codeProgram == nullptr) {
        return std::nullopt;
    }
    // A function value that appears on the chain of captures again -- a closure that carries
    // itself, directly or through other closures -- has no finite value the lifted graph can write:
    // the chain is cut here and the caller refuses by name.
    if (std::find(liftedCapturedChain.begin(), liftedCapturedChain.end(), member) !=
        liftedCapturedChain.end()) {
        return std::nullopt;
    }
    struct CaptureChainGuard {
        std::vector<const ::Function *> &chain;
        explicit CaptureChainGuard(std::vector<const ::Function *> &at) : chain(at) {}
        ~CaptureChainGuard() { chain.pop_back(); }
    };
    liftedCapturedChain.push_back(member);
    const CaptureChainGuard chainGuard(liftedCapturedChain);
    // The lifted code closes over its captures and, after them, the direction of **every** capture
    // (`liftedCaptureLayoutOf`): the closure the lifted value carries is `(captures, directions)`
    // by position. The captures this lift received from outside take the direction the enclosing
    // closure hands them where it moves (its direction port), and the zero of their parameter-law
    // slot otherwise; a capture computed in the body would carry this layer's direction, and that
    // is the lift of a closure the body made, not this one. The call's moving `with` positions are
    // parameters of the lifted code beside them.
    const uint32_t moving = kMovingCaptures | withMoving;
    // The lifted graph a captured function's code makes is registered in the table the callees are
    // registered in (`liftedCalleeFor`, `WalkState::callees`): a lift of a code that reaches itself
    // through the closure it captured meets its own graph there, already reserved, and uses it
    // instead of lifting the code again. That table is the one place a lift says which lifted graph
    // of a code is in flight, so the closure and the callee look up there together. What is shared
    // is the lifted **graph** only: the captures a closure holds are bound by its own `Bind` below.
    // Its key speaks about the graph's shape alone -- the code, the moving positions, and the
    // function values the closure holds (a function member is lifted as a captured function of its
    // own inside the graph's body, and the code each of them closes over is what the body is made
    // of; `closureFingerprintOf`) -- and is kept apart from a callee's: a closure's lift reads
    // function captures as closure members and a callee's reads them as ports, so the two are
    // different graphs even for one code. The key carries the fingerprint as its full text, not a
    // hash of it: two closures share a lift only when their readings agree item by item.
    const std::string key = "closure|" + std::to_string(rt::toValue(code->id())) + "|" +
                            std::to_string(moving) + "|" + closureFingerprintOf(member);
    const WalkState::LiftedCallee once = state.liftedCalleeOnce(key, "jvp", code->name());
    if (once.fresh) {
        JvpGraph sub;
        if (!liftGraph(
                state,
                *code,
                code->name(),
                code->id(),
                once.member,
                os,
                sub,
                moving,
                false,
                member,
                member)) {
            refusal = std::move(sub);
            return std::nullopt;
        }
        const camel::core::attr::AttrSetId codeTags =
            code->region(0) != nullptr ? code->region(0)->attrs : camel::core::attr::kNoAttrs;
        if (codeTags != camel::core::attr::kNoAttrs) {
            state.session.create(once.member).edit().setRegionAttrs(0, codeTags);
        }
    }
    const ::Tuple *slots   = member->tuple();
    const TupleType *types = member->tupleType();
    if ((slots == nullptr) != (types == nullptr)) {
        return std::nullopt;
    }
    const auto captureRefOfClosureValue = [&](size_t index) -> gc_node_ref_t {
        if (closureSlots == nullptr) {
            return rt::kInvalidNodeRef;
        }
        const slot_t value = slots->slotAt(index);
        for (size_t at = 0; at < captureRefs.size() && at < closureSlots->size(); ++at) {
            if (closureSlots->slotAt(at) == value) {
                return captureRefs[at];
            }
        }
        return rt::kInvalidNodeRef;
    };
    const auto nodeOfClosureValue = [&](size_t index) -> gc_node_ref_t {
        const gc_node_ref_t source = captureRefOfClosureValue(index);
        if (source == rt::kInvalidNodeRef) {
            return rt::kInvalidNodeRef;
        }
        const auto liftedPort = capturePortOf.find(source);
        return liftedPort != capturePortOf.end() ? liftedPort->second : rt::kInvalidNodeRef;
    };
    std::vector<gc_node_ref_t> values;
    if (types != nullptr) {
        values.reserve(types->size());
        for (size_t i = 0; i < types->size(); ++i) {
            if (const gc_node_ref_t node = nodeOfClosureValue(i); node != rt::kInvalidNodeRef) {
                values.push_back(node);
                continue;
            }
            // The value the inner closure was made over is not one the enclosing closure carries:
            // the lift writes it into the lifted graph as a value of its own. A function value is
            // lifted as its code (`liftedCapturedFunction`) and bound over the captures it
            // carries; any other value is the constant the inner closure's table holds, as a
            // DATA node of the lifted graph. That constant is the table's value, not one this
            // graph made, so the draft takes a count of its own for it instead of sharing the
            // one it was read with. A value this cannot write is a capture the lift cannot name,
            // and the answer is empty.
            Type *const captureType = const_cast<Type *>(types->typeAt(i));
            if (captureType == nullptr) {
                return std::nullopt;
            }
            if (captureType->code() == TypeCode::Function) {
                const ::Function *const captured = slots->get<::Function *>(i);
                if (captured == nullptr || captured->graph() == nullptr) {
                    return std::nullopt;
                }
                const std::optional<gc_node_ref_t> lifted =
                    liftedCapturedFunction(captured, liftedCaptureTypeOf(captureType));
                if (!lifted.has_value()) {
                    return std::nullopt;
                }
                values.push_back(*lifted);
                continue;
            }
            const gc_node_ref_t made =
                transaction.edit().materializeBorrowedStaticValue(slots->slotAt(i), captureType, 0);
            if (made == rt::kInvalidNodeRef) {
                return std::nullopt;
            }
            values.push_back(made);
        }
    }
    const auto directionOf = [&](size_t at) -> gc_node_ref_t {
        const gc_node_ref_t source    = captureRefOfClosureValue(at);
        const Type *const captureType = types != nullptr ? types->typeAt(at) : nullptr;
        if (captureType == nullptr) {
            return rt::kInvalidNodeRef;
        }
        // The direction the enclosing closure hands for this capture: its own port where the
        // enclosing closure moves, and the zero of the parameter-law slot where it does not. A
        // value this lift wrote itself -- a named function's lifted closure or a constant -- has
        // no port in the enclosing closure, and its direction is that same zero.
        if (source != rt::kInvalidNodeRef) {
            if (const auto moving = captureTangentPortOf.find(source);
                moving != captureTangentPortOf.end()) {
                return moving->second;
            }
        }
        return zeroDirectionOf(const_cast<Type *>(captureType), values[at]);
    };
    const std::optional<std::vector<gc_node_ref_t>> captures =
        liftedClosureCaptureNodesOf(values, types != nullptr, directionOf);
    if (!captures.has_value()) {
        return std::nullopt;
    }
    const gc_node_ref_t made = transaction.closure(
        rt::At{.region = transaction.edit().insertRegion(), .origin = 0},
        once.member,
        *captures,
        type);
    liftedSelves.insert(made);
    transaction.edit().addDependency(once.member);
    return made;
}

std::optional<std::vector<gc_node_ref_t>> JvpLift::flattenedCaptureOf(
    gc_node_ref_t captured, std::vector<gc_node_ref_t> &leafDirections,
    std::vector<camel::core::type::Type *> &leafTypes, std::vector<gc_node_ref_t> &dag,
    std::unordered_set<gc_node_ref_t> &seen) {
    if (captured == rt::kInvalidNodeRef || liftedSelfOf(captured) == rt::kInvalidNodeRef) {
        return std::nullopt;
    }
    // The leaves: the ports this lift was handed -- the value and direction ports of the lifted
    // signature, the `with` ports (declared withs and the captures handed as withs) and the
    // closure ports -- each with the direction that moves with it. A node of the lifted graph
    // that is none of these is a node of the rebuild; a port that is none of them is a port the
    // closure the parent made cannot hand on.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> directionOfLeaf;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> valueOfDirection;
    std::unordered_map<gc_node_ref_t, camel::core::type::Type *> sourceTypeOfLeaf;
    const auto addLeaf =
        [&](gc_node_ref_t value, gc_node_ref_t direction, camel::core::type::Type *sourceType) {
            if (value == rt::kInvalidNodeRef || direction == rt::kInvalidNodeRef ||
                sourceType == nullptr) {
                return;
            }
            // The capture ports are read after the with ports: a capture the lift was handed as a
            // with is still a capture, and its direction is the capture's own.
            directionOfLeaf[value]  = direction;
            sourceTypeOfLeaf[value] = sourceType;
        };
    for (size_t i = 0; i < valuePorts.size() && i < valueTypes.size(); ++i) {
        if (i >= tangentPorts.size() || tangentPorts[i] == rt::kInvalidNodeRef) {
            continue;
        }
        addLeaf(valuePorts[i], tangentPorts[i], valueTypes[i]);
        valueOfDirection.emplace(tangentPorts[i], valuePorts[i]);
    }
    for (const auto &[original, port] : withPortOf) {
        const rt::GCNode *const face = nodeOf(function, original);
        camel::core::type::Type *const type =
            face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr;
        addLeaf(port, zeroDirectionOf(type, port), type);
    }
    for (const auto &[original, port] : capturePortOf) {
        const rt::GCNode *const face = nodeOf(function, original);
        camel::core::type::Type *const type =
            face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr;
        if (const auto moving = captureTangentPortOf.find(original);
            moving != captureTangentPortOf.end()) {
            addLeaf(port, moving->second, type);
            valueOfDirection.emplace(moving->second, port);
        } else {
            addLeaf(port, zeroDirectionOf(type, port), type);
        }
    }
    std::vector<gc_node_ref_t> leaves;
    std::unordered_map<gc_node_ref_t, size_t> leafAt;
    const std::function<bool(gc_node_ref_t)> reachedLeaf = [&](gc_node_ref_t at) -> bool {
        if (const auto valueLeaf = valueOfDirection.find(at); valueLeaf != valueOfDirection.end()) {
            if (valueLeaf->second != at) {
                return reachedLeaf(valueLeaf->second);
            }
        }
        const auto direction = directionOfLeaf.find(at);
        if (direction == directionOfLeaf.end()) {
            return false;
        }
        if (leafAt.emplace(at, leaves.size()).second) {
            leaves.push_back(at);
            leafDirections.push_back(direction->second);
            leafTypes.push_back(sourceTypeOfLeaf.at(at));
        }
        return true;
    };
    const std::function<bool(gc_node_ref_t)> visit = [&](gc_node_ref_t at) -> bool {
        if (at == rt::kInvalidNodeRef) {
            return false;
        }
        if (const auto valueLeaf = valueOfDirection.find(at); valueLeaf != valueOfDirection.end()) {
            return reachedLeaf(valueLeaf->second);
        }
        if (directionOfLeaf.contains(at)) {
            return reachedLeaf(at);
        }
        const auto &edit = transaction.edit();
        if (at >= edit.nodeSlotCount()) {
            return false;
        }
        const rt::DraftNode *const node = edit.node(at);
        if (node == nullptr) {
            return false;
        }
        // A node of a branch arm or a loop body belongs to its region: the rebuild copies nodes
        // into the body region only, and a node outside it is not a value the closure's body
        // computed on the way to the closure. An annotation region (`Inline`, `Block`, `Atomic`)
        // only records where a node came from and is looked through
        // (`camel::runtime::isControlRegionKind`): a call the front end inlined is still a value
        // the body computes on the way to the closure.
        for (uint32_t region = node->header.region; region != 0;) {
            if (region >= edit.regionCount()) {
                return false;
            }
            const rt::GCRegion &one = edit.region(region);
            if (rt::isControlRegionKind(one.kind)) {
                return false;
            }
            region = one.parent;
        }
        switch (node->header.kind) {
        case rt::GCNodeKind::Data:
            if (node->header.dataIndex >= 0 || node->header.dataType == nullptr) {
                return false;
            }
            break;
        case rt::GCNodeKind::Oper:
        case rt::GCNodeKind::Func:
        case rt::GCNodeKind::Bind:
            break;
        default:
            // A port the lift was not handed, or a node whose value the closure cannot be
            // rebuilt from here: not a closure the flatten names.
            return false;
        }
        if (!seen.insert(at).second) {
            return true;
        }
        for (const gc_node_ref_t in : edit.normInputsOf(at)) {
            if (!visit(in)) {
                return false;
            }
        }
        for (const gc_node_ref_t in : edit.withInputsOf(at)) {
            if (!visit(in)) {
                return false;
            }
        }
        dag.push_back(at);
        return true;
    };
    if (!visit(captured) || leaves.empty() || dag.empty() || dag.back() != captured) {
        // The captured value is itself a place the lift was handed (a function parameter, a
        // capture of the lift's own closure): there is no graph of this lift to rebuild it from.
        return std::nullopt;
    }
    return leaves;
}

std::optional<JvpLift::FlattenedBind> JvpLift::flattenedBindOf(
    const rt::BindPayload &bound, const std::vector<gc_node_ref_t> &values,
    const std::vector<gc_node_ref_t> &directions) {
    if (bound.captures.size() != values.size() || directions.size() != values.size()) {
        return std::nullopt;
    }
    const auto typeOfNode = [&](gc_node_ref_t node) -> Type * {
        const auto *const face = transaction.edit().node(node);
        return face != nullptr ? face->header.dataType : nullptr;
    };
    std::vector<std::optional<std::vector<gc_node_ref_t>>> flattened(bound.captures.size());
    std::vector<std::vector<gc_node_ref_t>> flattenedDirections(bound.captures.size());
    std::vector<std::vector<Type *>> flattenedTypes(bound.captures.size());
    std::vector<gc_node_ref_t> dag;
    std::unordered_set<gc_node_ref_t> seen;
    bool anyFlattened = false;
    for (size_t at = 0; at < bound.captures.size(); ++at) {
        const rt::GCNode *const face = nodeOf(function, bound.captures[at]);
        if (face == nullptr || face->dataType() == nullptr ||
            face->dataType()->code() != TypeCode::Function) {
            continue;
        }
        std::vector<gc_node_ref_t> leafDirections;
        std::vector<Type *> leafTypes;
        std::vector<gc_node_ref_t> attempt;
        std::unordered_set<gc_node_ref_t> attemptSeen = seen;
        if (const auto leaves =
                flattenedCaptureOf(values[at], leafDirections, leafTypes, attempt, attemptSeen);
            leaves.has_value() && !leaves->empty()) {
            flattened[at]           = *leaves;
            flattenedDirections[at] = std::move(leafDirections);
            flattenedTypes[at]      = std::move(leafTypes);
            dag.insert(dag.end(), attempt.begin(), attempt.end());
            seen         = std::move(attemptSeen);
            anyFlattened = true;
        }
    }
    if (!anyFlattened) {
        return std::nullopt;
    }
    FlattenedBind out;
    FlattenedClosure &spec = out.spec;
    spec.parent            = member;
    spec.captureCount      = bound.captures.size();
    spec.captureSlot.assign(spec.captureCount, 0);
    spec.captureSlots.assign(spec.captureCount, 0);
    spec.captureRebuilt.assign(spec.captureCount, rt::kInvalidNodeRef);
    bool complete = true;
    for (size_t at = 0; at < bound.captures.size() && complete; ++at) {
        spec.captureSlot[at] = spec.slotValues.size();
        if (flattened[at]) {
            const std::vector<gc_node_ref_t> &leaves = *flattened[at];
            spec.captureSlots[at]                    = leaves.size();
            spec.captureRebuilt[at]                  = values[at];
            for (size_t k = 0; k < leaves.size(); ++k) {
                spec.slotValues.push_back(leaves[k]);
                spec.slotDirections.push_back(flattenedDirections[at][k]);
                spec.slotSourceTypes.push_back(flattenedTypes[at][k]);
                spec.slotValueTypes.push_back(typeOfNode(leaves[k]));
                spec.slotDirectionTypes.push_back(typeOfNode(flattenedDirections[at][k]));
                complete = complete && spec.slotValueTypes.back() != nullptr &&
                           spec.slotDirectionTypes.back() != nullptr;
            }
        } else {
            const rt::GCNode *const face = nodeOf(function, bound.captures[at]);
            Type *const memberType =
                face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr;
            spec.captureSlots[at] = 1;
            spec.slotValues.push_back(values[at]);
            spec.slotDirections.push_back(directions[at]);
            spec.slotSourceTypes.push_back(memberType);
            spec.slotValueTypes.push_back(typeOfNode(values[at]));
            spec.slotDirectionTypes.push_back(typeOfNode(directions[at]));
            complete = complete && spec.slotValueTypes.back() != nullptr &&
                       spec.slotDirectionTypes.back() != nullptr;
        }
    }
    if (!complete) {
        return std::nullopt;
    }
    spec.dag         = std::move(dag);
    out.captureNodes = spec.slotValues;
    out.captureNodes.insert(
        out.captureNodes.end(),
        spec.slotDirections.begin(),
        spec.slotDirections.end());
    return out;
}

std::optional<gc_node_ref_t> JvpLift::liftedBindOf(gc_node_ref_t ref, Type *type) {
    if (type == nullptr || type->code() != TypeCode::Function) {
        return std::nullopt;
    }
    const auto bound = bindOf(function, ref);
    if (!bound.has_value() || bound->captures.size() > function.nodeCount()) {
        return std::nullopt;
    }
    const rt::GCGraph *code = nullptr;
    if (const camel::runtime::Program *const graphProgram = programOfGraph();
        graphProgram != nullptr) {
        code = graphProgram->graph(bound->target);
    }
    if (code == nullptr && state.program() != nullptr) {
        code = state.program()->graph(bound->target);
    }
    if (code == nullptr || code->funcType() == nullptr) {
        return std::nullopt;
    }
    // The lifted code's own signature with the captures moving is the type the law states for the
    // lifted closure: a bind whose lift the law does not name is not lifted here.
    FunctionType *lifted = liftSignature(code->funcType(), kMovingCaptures);
    if (lifted == nullptr || !lifted->equals(tt::as_ptr<FunctionType>(type))) {
        return std::nullopt;
    }
    // The captures, lifted where they are function values (`liftedValueOf`, the same place a fill
    // reads them), then the direction of **every** capture -- the layout the lifted code's closure
    // declares (`(captures, directions)`, `liftBind`). The direction is the capture's own where the
    // walk has one, the zero of its parameter-law slot otherwise (`captureDirectionOf`).
    std::vector<gc_node_ref_t> values;
    values.reserve(bound->captures.size());
    for (const gc_node_ref_t member : bound->captures) {
        if (member >= function.nodeCount() || !copied[member]) {
            return std::nullopt;
        }
        gc_node_ref_t captured =
            valueOf[member] != rt::kInvalidNodeRef ? valueOf[member] : copyOf[member];
        const rt::GCNode *face = nodeOf(function, member);
        if (face != nullptr && face->dataType() != nullptr &&
            face->dataType()->code() == TypeCode::Function) {
            const gc_node_ref_t liftedValue =
                liftedValueOf(member, const_cast<Type *>(face->dataType()));
            if (liftedValue != rt::kInvalidNodeRef) {
                captured = liftedValue;
            }
        }
        values.push_back(captured);
    }
    const auto directionOf = [&](size_t at) -> gc_node_ref_t {
        const gc_node_ref_t member = bound->captures[at];
        const rt::GCNode *face     = nodeOf(function, member);
        Type *const memberType = face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr;
        return captureDirectionOf(member, memberType);
    };
    std::vector<gc_node_ref_t> captureDirections(bound->captures.size());
    for (size_t at = 0; at < captureDirections.size(); ++at) {
        captureDirections[at] = directionOf(at);
    }
    // A capture that is a function value the body computed closes over the body's moving values:
    // the closure is made over those values themselves (`flattenedCaptureOf`), not over one
    // function place whose direction is the empty tangent. The capture table the cut reads is
    // then the moving values' own, and the lifted code rebuilds the function value from them.
    if (const auto flattened = flattenedBindOf(*bound, values, captureDirections);
        flattened.has_value()) {
        const std::optional<GraphId> liftedCode =
            liftedCalleeFor(bound->target, *code, kMovingCaptures, &flattened->spec);
        if (!liftedCode.has_value()) {
            return std::nullopt;
        }
        const gc_node_ref_t made =
            transaction.edit().addBindNode(*liftedCode, type, flattened->captureNodes);
        liftedSelves.insert(made);
        transaction.edit().addDependency(*liftedCode);
        return made;
    }
    const std::optional<GraphId> liftedCode =
        liftedCalleeFor(bound->target, *code, kMovingCaptures);
    if (!liftedCode.has_value()) {
        return std::nullopt;
    }
    const std::optional<std::vector<gc_node_ref_t>> captures =
        liftedClosureCaptureNodesOf(values, true, directionOf);
    if (!captures.has_value()) {
        return std::nullopt;
    }
    const gc_node_ref_t made = transaction.edit().addBindNode(*liftedCode, type, *captures);
    liftedSelves.insert(made);
    transaction.edit().addDependency(*liftedCode);
    return made;
}

std::optional<bool> JvpLift::liftCall(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A `Call` node is a call **through a value**: the callee is a value the body reads
    // (its first `with` input -- `nodevm.cpp#NodeVMSchedPass::run` reads
    // `withInputs().front()`). The lift writes the call of the callee's **lifted self**: the
    // value's code when the lift can read it, and otherwise a call of `jvp(v)` that lets the run
    // time answer which graph `v` names.
    //
    // Which of the two: a callee value whose code is evident *here* is lifted on the spot and no
    // runtime operator node is left. That is a closure the body made over values that move (the
    // BIND of the lifted code over captures and directions, below), and a function the graph
    // captured from outside: the value the lift was handed carries its closure table, a member
    // that is a function value names its code graph there (`capturedFunctionOf`), and the lift of
    // that code is bound over the member's captures and their directions
    // (`liftedCapturedFunction`). What remains for the runtime operator is a value whose code is
    // not readable at the lift -- a function that arrived as an ordinary parameter -- and a value
    // the body read out of something the walk cannot look through; the node is the operator's
    // own, typed `(f: F) => Jvp<F>` by the same law a program's `jvp(v)` is typed by, and the
    // call of its answer goes through a `Call` node exactly as the source's call did. This is
    // `transpose`'s shape for the same node, and `jvp(v)` keeps `f`'s closure
    // (`jvp_operator.cpp#jvpKernel` copies the tuple over).
    //
    // The call fills the list `Jvp<F>` states: the value of every ordinary argument,
    // then the tangent of each, and the call's `with` arguments as they stand (a `with`
    // value takes no direction at `jvp(f)` -- its tangent is the zero of its type,
    // `liftSignature`). The answer is the pair (result, tangent), and the readers of
    // the call project it exactly as they project a lifted call's pair, so nothing
    // downstream has to know which of the two ways the callee arrived by.
    const std::vector<gc_node_ref_t> withInputs = idListOf(function.withInputsOf(ref));
    if (withInputs.empty()) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    const gc_node_ref_t calleeValue = withInputs.front();
    if (calleeValue >= function.nodeCount() || !copied[calleeValue]) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // A call through a closure whose code is known -- a closure this body built from a
    // function value and the values it captures -- is a call of that code with the
    // captures as extra arguments (nested-transforms 2.5, the `transpose` row): the
    // lifted callee takes each capture and its direction like any other parameter, so
    // a capture that moves is an input of the call and the cut sees it as one. The
    // closure value itself, if something else reads it, is lifted where it is made.
    // A call through a closure this body made over values that move: the callee value is the
    // closure's own lift, a BIND of the lifted code over the captures and their directions, and
    // the call is that function at the lifted arguments like any other call of a lifted value.
    // Which half a capture belongs to is the cut's question (`split`), not the lift's.
    gc_node_ref_t knownClosure = rt::kInvalidNodeRef;
    if (bindOf(function, calleeValue) && movingClosureFills.contains(calleeValue)) {
        knownClosure = copyOf[calleeValue];
    }
    // A closure made **in this body** from a value that moves is lifted as `jvp(v)`
    // with what it captured kept as known values (a member's direction is not one the
    // lift hands in), so the derivative through the capture would be lost without a
    // word: a closure whose capture is derived from the differentiated parameter, or is
    // the parameter, is refused here, at the call, by name. A function the body
    // *received* (a port), or read out of something, is not this case: nothing here
    // made it.
    if (valueOf[calleeValue] == rt::kInvalidNodeRef && mayMove[calleeValue] &&
        !movingClosureFills.contains(calleeValue) &&
        (nodeOf(function, calleeValue)->kind == rt::GCNodeKind::Func ||
         nodeOf(function, calleeValue)->kind == rt::GCNodeKind::Bind)) {
        refusal.stop.origin    = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
        refusal.stop.construct = "a call of a function made in the body from a value that moves";
        refusal.stop.why       = std::string(
            "the function captures a value derived from the differentiated parameter, "
            "and a "
            "captured value takes no direction, so the derivative through it would be "
            "lost; "
            "pass the value to the function as an argument");
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Callee)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    const rt::GCNode *calleeFace = nodeOf(function, calleeValue);
    const Type *faceType         = calleeFace != nullptr ? calleeFace->dataType() : nullptr;
    // A callee is a function value: a stream is a recipe and holds no function value, so a value
    // of any other type is not a callee this pass can read.
    auto *calleeType = faceType != nullptr && faceType->code() == TypeCode::Function
                           ? tt::as_ptr<FunctionType>(const_cast<Type *>(faceType))
                           : nullptr;
    if (calleeType == nullptr) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // The call's arguments from the lifted signature, shared by both ways the callee is lifted: the
    // values of the ordinary arguments, then (when a `with` set moves) the values of the moving
    // `with` arguments, the tangents of each in that order (`liftSignature`), and the remaining
    // `with` arguments as they stand.
    auto finishCall = [&](gc_node_ref_t liftedValue,
                          const FunctionType *liftedType,
                          uint32_t movedWith) -> std::optional<bool> {
        const size_t valueSlots = liftedType->normTypesCount() / 2;
        std::vector<gc_node_ref_t> values;
        std::vector<gc_node_ref_t> tangents;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const rt::GCNode *in = nodeOf(function, input);
            gc_node_ref_t halfValue =
                valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
            // The lifted callee's port for a function-typed argument is the lifted closure type
            // (`liftSignature`): pass the argument's lifted self (`liftedValueOf`), and a value
            // this lift already made its own lifted self as it stands.
            if (in != nullptr && in->dataType() != nullptr &&
                in->dataType()->code() == TypeCode::Function &&
                liftedSelfOf(halfValue) == rt::kInvalidNodeRef) {
                const gc_node_ref_t lifted =
                    liftedValueOf(input, const_cast<Type *>(in->dataType()));
                if (lifted == rt::kInvalidNodeRef) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                halfValue = lifted;
            }
            values.push_back(halfValue);
            const gc_node_ref_t tangent = tangentSlotOf(input, in);
            if (tangent == rt::kInvalidNodeRef) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            tangents.push_back(tangent);
        }
        std::vector<gc_node_ref_t> carries;
        for (size_t i = 1; i < withInputs.size(); ++i) {
            const gc_node_ref_t input = withInputs[i];
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const rt::GCNode *withFace = nodeOf(function, input);
            gc_node_ref_t value =
                valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
            if (i - 1 < 32 && (movedWith >> (i - 1) & 1U) != 0) {
                if (withFace != nullptr && withFace->dataType() != nullptr &&
                    withFace->dataType()->code() == TypeCode::Function &&
                    liftedSelfOf(value) == rt::kInvalidNodeRef) {
                    const gc_node_ref_t lifted =
                        liftedValueOf(input, const_cast<Type *>(withFace->dataType()));
                    if (lifted == rt::kInvalidNodeRef) {
                        discardBranches();
                        return std::optional<bool>(fail(refusal));
                    }
                    value = lifted;
                }
                const gc_node_ref_t tangent = tangentSlotOf(input, nodeOf(function, input));
                if (tangent == rt::kInvalidNodeRef) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                values.push_back(value);
                tangents.push_back(tangent);
                continue;
            }
            carries.push_back(value);
        }
        if (values.size() != valueSlots || carries.size() != liftedType->withTypesCount()) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        // The call's answer is the lifted callee's answer, and its shape is `Lift<call's type>` --
        // read from the same law the signature was built with, so the node's type and the callee's
        // signature cannot disagree. A pair-shaped answer is carried as the walk's two halves (the
        // projections below); an answer that lifts by component *is* the lifted value, and a reader
        // of member j projects the lifted member from it.
        const LiftedShape answer = liftedShapeOf(node->dataType());
        if (answer.type == nullptr) {
            // The law answers nothing for this answer type: the copy would answer a value the
            // readers cannot project. Refused, not guessed.
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        std::vector<gc_node_ref_t> arguments;
        arguments.reserve(values.size() + tangents.size());
        arguments.insert(arguments.end(), values.begin(), values.end());
        arguments.insert(arguments.end(), tangents.begin(), tangents.end());
        const gc_node_ref_t made = transaction.edit().addCallNode(answer.type);
        if (answer.type->code() == TypeCode::Function) {
            // The call's answer lifts to its own lifted self (`Lift<F>`): the call node is that
            // value, the lift of the answer the source call named.
            liftedSelves.insert(made);
        }
        if (!arguments.empty()) {
            transaction.edit().setNormInputs(made, arguments);
        }
        std::vector<gc_node_ref_t> callWith;
        // The first `with` input is the callee value (`nodevm.cpp#NodeVMSchedPass::run` reads
        // `withInputs().front()`): the lifted callee, from either route.
        callWith.reserve(1 + carries.size());
        callWith.push_back(liftedValue);
        callWith.insert(callWith.end(), carries.begin(), carries.end());
        transaction.edit().setWithInputs(made, callWith);
        copyOf[ref] = made;
        if (answer.pair) {
            const gc_node_ref_t half = transaction.edit().addMemberReadNode(node->dataType(), 0);
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&made, 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(node->dataType(), 1);
            transaction.edit().setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&made, 1));
            valueOf[ref]   = half;
            tangentOf[ref] = halfTangent;
            pairIsTheCopy.insert(ref);
        } else {
            // No value half and no tangent half: the answer carries the function component as its
            // lifted self, and the value components as their pairs.
            valueOf[ref] = made;
        }
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    };
    // A callee value the walk has already lifted -- a lifted call's answer that lifts by
    // component, a lifted operator's answer, a member read of one -- is called as the lifted
    // closure it is: the callee is its own lift, and the lifted signature the call fills is the
    // lift of the callee's type (`liftedShapeOf`). The function the source named may have been
    // made from a value that moves; the lift has already carried those directions in the
    // closure's captures, so the call is the lifted one and not another `jvp(v)` over the lift.
    // A callee that is already its own lift is called as the lifted closure it is: the answer of a
    // lifted call that lifts by component, a lifted operator's answer, a member read of one, a
    // closure this body made over captures that move, and a closure value whose own type is
    // already a `Jvp` application (a lifted code's closure parameter, `liftSignature`). The
    // function the source named may have been made from a value that moves; the lift has already
    // carried those directions in the closure's captures, so the call is the lifted one and not
    // another `jvp(v)` over the lift.
    const uint32_t movingWith      = movingWithOfCall(ref, calleeType);
    // The callee value the walk holds is the closure this lift made over the callee's moving
    // captures (`movingClosureFills`, `knownClosure`): the walk's own record of a lifted closure.
    // Its type is the signature the walk gave it, and it is the callee's own type only when the
    // source closure was itself a lift. Every other callee value is the source body's -- a lifted
    // graph's closure port, a closed-over lifted closure, a lifted call's answer -- and the call
    // through it is the lift of that value, which the law writes (`liftedValueOf`, then
    // `finishCall` at the lifted signature `liftedShapeOf`): the direction the call hands in is a
    // direction of the closure the value names, not one the value already carries.
    const rt::DraftNodeHeader *const knownHeader =
        knownClosure != rt::kInvalidNodeRef ? transaction.edit().header(knownClosure) : nullptr;
    Type *const knownType =
        knownHeader != nullptr ? const_cast<Type *>(knownHeader->dataType) : nullptr;
    const bool calleeFaceIsLift    = knownType != nullptr && calleeType != nullptr &&
                                     knownType->code() == TypeCode::Function &&
                                     knownType->equals(calleeType);
    const bool calleeIsOwnLiftCall = calleeFaceIsLift || knownClosure != rt::kInvalidNodeRef;
    // A capture the lift rebuilt from the parent's leaves is already the lifted closure of a
    // zero-parameter function whose captures move (`flattenedBindOf`, `liftedSelves`): its type is
    // the captures-moving lift, and a call through it is the lifted call, not the constant call of
    // a function of no ordinary parameter.
    const gc_node_ref_t heldLiftedCallee =
        valueOf[calleeValue] != rt::kInvalidNodeRef
            ? valueOf[calleeValue]
            : (knownClosure != rt::kInvalidNodeRef ? knownClosure : copyOf[calleeValue]);
    const bool calleeIsClosure =
        calleeFace != nullptr &&
        (calleeFace->kind == rt::GCNodeKind::Bind || calleeFace->kind == rt::GCNodeKind::Func ||
         calleeFace->kind == rt::GCNodeKind::Port);
    // A closure's answer holding a function member is lifted member by member; the call through
    // that member is the lifted-member case below, not the call of a closure whose lifted self is
    // the whole answer.
    // A closure with no ordinary parameter whose captures move is the lifted closure itself: its
    // source type has no ordinary parameter, so the call through it has no `with` list of its own
    // to build and nothing to lose by reading its value as the lift. A closure that takes an
    // argument is code the lift has not built for the call's `with` list; reading its lifted
    // value as the closure would hand on a lift of a different `with` list, so it stays with the
    // call path below.
    const bool calleeHoldsLift =
        calleeIsClosure && heldLiftedCallee != rt::kInvalidNodeRef &&
        liftedSelfOf(heldLiftedCallee) != rt::kInvalidNodeRef && calleeType != nullptr &&
        calleeType->normTypesCount() == 0 &&
        !holdsAFunction(calleeType != nullptr ? calleeType->exitType() : nullptr);
    // A call that hands a direction to a `with` parameter of the callee needs the callee's own
    // code lifted for that moving set (`liftSignature`), which is the next branch's reading: the
    // callee's value is its own lift here only when nothing about the call's `with` list moves.
    // A callee value the walk has already lifted is the same case: calling the lifted closure
    // would carry the direction of the captures the closure was made over and drop the one this
    // call hands its `with` parameter (`movingWith`), which is the branch below's reading.
    if (movingWith == 0 &&
        (calleeIsOwnLiftCall || calleeHoldsLift || valueOf[calleeValue] != rt::kInvalidNodeRef)) {
        FunctionType *liftedSignature = nullptr;
        if (calleeFaceIsLift) {
            // Its lifted signature is the type it already has; the moving set is the label the
            // type states (its low bits count the captures that move).
            liftedSignature = calleeType;
        } else {
            const LiftedShape calleeLift = liftedShapeOf(calleeType);
            if (calleeLift.type != nullptr && !calleeLift.pair) {
                liftedSignature = tt::as_ptr<FunctionType>(calleeLift.type);
            } else {
                // A closure of no ordinary parameter: the lift law names no lifted self for it by
                // its type alone. The closure this body made over captures that move is lifted as
                // the lifted code closed over the captures and their directions (`liftBind`,
                // `liftedBindOf`), and that lifted closure's own type is the signature its call
                // fills -- read it where the lift wrote the callee's lifted value. A closure whose
                // captures move and whose lifted value the walk did not write here is the same
                // lift of the closure's code, `liftSignature` with the captures moving.
                const gc_node_ref_t liftedCallee =
                    valueOf[calleeValue] != rt::kInvalidNodeRef
                        ? valueOf[calleeValue]
                        : (knownClosure != rt::kInvalidNodeRef ? knownClosure
                                                               : copyOf[calleeValue]);
                const rt::DraftNodeHeader *const liftedHeader =
                    liftedCallee != rt::kInvalidNodeRef ? transaction.edit().header(liftedCallee)
                                                        : nullptr;
                Type *const liftedCalleeType =
                    liftedHeader != nullptr ? const_cast<Type *>(liftedHeader->dataType) : nullptr;
                if (liftedCalleeType != nullptr && liftedCalleeType->code() == TypeCode::Function &&
                    (isLiftedCalleeType(tt::as_ptr<FunctionType>(liftedCalleeType)) ||
                     calleeHoldsLift)) {
                    liftedSignature = tt::as_ptr<FunctionType>(liftedCalleeType);
                } else if (movingClosureFills.contains(calleeValue)) {
                    if (FunctionType *liftedClosure = liftSignature(calleeType, kMovingCaptures)) {
                        liftedSignature = liftedClosure;
                    }
                }
            }
        }
        if (liftedSignature != nullptr) {
            size_t movedCount = 0;
            if (calleeFaceIsLift) {
                const std::optional<size_t> valueCount = jvpValueCountOf(liftedSignature);
                if (!valueCount.has_value()) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                movedCount = *valueCount > calleeType->normTypesCount()
                                 ? *valueCount - calleeType->normTypesCount()
                                 : 0;
            } else {
                const size_t valueSlots = liftedSignature->normTypesCount() / 2;
                movedCount              = valueSlots > calleeType->normTypesCount()
                                              ? valueSlots - calleeType->normTypesCount()
                                              : 0;
            }
            const uint32_t movedMask = movedCount > 0 && movedCount < 32
                                           ? (1U << static_cast<uint32_t>(movedCount)) - 1U
                                           : 0U;
            const gc_node_ref_t liftedSelf =
                valueOf[calleeValue] != rt::kInvalidNodeRef
                    ? valueOf[calleeValue]
                    : (knownClosure != rt::kInvalidNodeRef ? knownClosure : copyOf[calleeValue]);
            if (liftedSelf == rt::kInvalidNodeRef) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            if (const std::optional<bool> stop =
                    finishCall(liftedSelf, liftedSignature, movedMask)) {
                return stop;
            }
            return std::nullopt;
        }
    }
    // A call through a value that hands a direction to a `with` parameter of the callee: `jvp(v)`
    // keeps the `with` list as it stands (a `with` value takes no direction, `liftSignature`), so
    // the call has nowhere to put the direction -- unless the callee's **code is known** (a
    // closure this body built, a function constant). That code is lifted for the set of positions
    // that move, the same lift a direct call of it gets (`liftFuncValue`): the moving `with`
    // parameters stand after the ordinary ones in both halves (`liftSignature`), so the call hands
    // their values and directions as ordinary arguments and keeps the rest as carries; the lifted
    // closure is that lifted code closed over the captures this closure carries (and their
    // directions, when the captures move too -- `kMovingCaptures`). A callee whose code this
    // program holds only as another graph's answer (a closing function, `grad`'s answer) is lifted
    // by the operator below: the label states a **leading** prefix of `with` parameters moving, so
    // a direction handed to a later position is named by the smallest prefix that holds it, the
    // parameters in front of the moving ones moving with the zero direction when their values do
    // not move (below, `leadingWiths`).
    if (movingWith != 0) {
        const auto refuseBy = [&](const char *construct, std::string why) {
            refusal.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            refusal.stop.construct = construct;
            refusal.stop.why       = std::move(why);
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            discardBranches();
            return std::optional<bool>(fail(refusal));
        };
        // A callee whose code is known here -- a closure this body made, a function constant, a
        // function the value captured from outside -- is lifted as that code for the exact set of
        // `with` parameters that move, the same lift a direct call of it gets
        // (`liftFuncValue`, `liftedCapturedFunction`): the moving `with` parameters stand after
        // the ordinary ones in both halves (`liftSignature`), so the call hands their values and
        // directions as ordinary arguments and keeps the rest as carries, and the call goes
        // through no `Jvp<F, m>` label at all. The label names how many of the **leading**
        // `with` parameters move; the operator path below (`!codeIsTheClosure`, a value the
        // program holds only as the answer of another graph) keeps that limit and names the
        // moving positions by the smallest leading prefix that holds them.
        const auto bound     = bindOf(function, calleeValue);
        const GraphId codeId = bound ? bound->target : calleeIdAt(calleeValue);
        const rt::GCGraph *codeGraph = rt::isValid(codeId) && state.program() != nullptr
                                           ? state.program()->graph(codeId)
                                           : nullptr;
        // A function value the body captured from outside names its code in the closure table
        // (`capturedFunctionOf`), the same reading the call that moves no `with` argument takes;
        // its lifted code is bound over the captures the value carries
        // (`liftedCapturedFunction`).
        const ::Function *captured =
            codeGraph == nullptr ? capturedFunctionOf(calleeValue) : nullptr;
        const rt::GCGraph *capturedCode = captured != nullptr && captured->graph() != nullptr &&
                                                  captured->graph()->funcType() != nullptr &&
                                                  captured->graph()->funcType()->equals(calleeType)
                                              ? captured->graph()
                                              : nullptr;
        if (codeGraph == nullptr && capturedCode == nullptr) {
            return refuseBy(
                "a call that hands a value with a tangent to a `with` parameter of a function "
                "whose "
                "code this program does not hold",
                "the callee's graph is not among the graphs of the program the transform reads, so "
                "the lift cannot carry the direction into its `with` parameter; keep the "
                "function's "
                "code in the program, or call it directly so its graph is one of the program's "
                "own");
        }
        const rt::GCGraph *const closureCode = codeGraph != nullptr ? codeGraph : capturedCode;
        // A callee value whose code **is** the closure (a closure this body made, a function
        // constant) is lifted as that code, closed over the captures the value carries. A value
        // the program holds only as the **answer** of another graph -- a function that answers a
        // closure, `vjp::grad<<x>() => float>` applied to a function -- is not that code: the
        // closure's captures are computed inside that graph and are no nodes of this body. Its
        // lifted self is the operator applied to the value, typed `Jvp<F, m>` with the moved
        // count in the label (`liftSignature`); the run time lifts the closure's code with those
        // leading `with` parameters moving when the call runs (`jvpKernel` reads the count from
        // the label), and the prefix below is what the label names.
        const bool codeIsTheClosure =
            closureCode->funcType() != nullptr &&
            (closureCode->funcType() == calleeType || closureCode->funcType()->equals(calleeType));
        if (!codeIsTheClosure) {
            // The label of a lifted signature names how many of the **leading** `with`
            // parameters move (`Jvp<F, m>` expands `liftSignature(F, m)` to that prefix). A
            // direction handed to a later position is named by the smallest leading prefix that
            // holds every moving position (`leadingWiths`): a `with` parameter in that prefix
            // that does not move moves with the zero direction -- its value does not move, so the
            // zero of its tangent space is its direction (`zeroConstantFor`,
            // `zeroOfValueAtRunTime`, the same two places every other zero direction is read
            // from) -- and the call hands its value and that direction as ordinary arguments. The
            // signature and the label name that prefix; nothing else of the call changes. A `with`
            // parameter in the prefix that has no tangent space has no zero direction to hand in:
            // the call is refused, and the sentence names the parameter.
            uint32_t leadingWiths = 0;
            size_t lastMoving     = 0;
            for (size_t position = 0; position < 32 && (movingWith >> position) != 0U; ++position) {
                leadingWiths = (leadingWiths << 1) | 1U;
                if ((movingWith >> position & 1U) != 0) {
                    lastMoving = position;
                }
            }
            const auto withLabel = [&](size_t position) -> std::string {
                if (position + 1 < withInputs.size() &&
                    withInputs[position + 1] < function.nodeCount()) {
                    const std::string_view written = function.nodeName(withInputs[position + 1]);
                    if (!written.empty()) {
                        return std::format("`{}`", written);
                    }
                }
                return std::format("#{}", position);
            };
            const auto refuseCovered = [&](size_t position, const char *reason) {
                const std::string blocked = withLabel(position);
                return refuseBy(
                    "a call that hands a value with a tangent to a `with` parameter that is not "
                    "one of the leading ones",
                    std::format(
                        "the `with` parameter {} before the moving `with` parameter {} {}: a lift "
                        "of the callee names how many of its leading `with` parameters move, so "
                        "every parameter before the moving one moves too, and no zero direction "
                        "can stand in for {}; pass the value as an ordinary argument",
                        blocked,
                        withLabel(lastMoving),
                        reason,
                        blocked));
            };
            if ((movingWith >> 31) != 0U) {
                return refuseBy(
                    "a call that hands a value with a tangent to a `with` parameter that is not "
                    "one of the leading ones",
                    "a lift of a callee names how many of its leading `with` parameters move, and "
                    "this call hands a direction to a later one; pass the value as an ordinary "
                    "argument");
            }
            for (size_t position = 0; position < 32; ++position) {
                if ((leadingWiths >> position & 1U) == 0 || (movingWith >> position & 1U) != 0) {
                    continue;
                }
                Type *const withType = calleeType->withTypeAt(position);
                if (withType == nullptr || !camel::core::tangentSpaceOf(withType).hasSpace()) {
                    return refuseCovered(position, "has no tangent space");
                }
                const gc_node_ref_t input = position + 1 < withInputs.size()
                                                ? withInputs[position + 1]
                                                : rt::kInvalidNodeRef;
                if (input >= function.nodeCount() || !copied[input]) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                gc_node_ref_t direction = tangentOf[input];
                if (direction == rt::kInvalidNodeRef) {
                    direction = zeroConstantFor(withType);
                }
                if (direction == rt::kInvalidNodeRef) {
                    direction = zeroOfValueAtRunTime(copyOf[input], withType);
                }
                if (direction == rt::kInvalidNodeRef) {
                    return refuseCovered(
                        position,
                        "has no zero direction that can be written here");
                }
                tangentOf[input] = direction;
            }
            FunctionType *const liftedSignature = liftSignature(calleeType, leadingWiths);
            if (liftedSignature == nullptr) {
                refuseMovingWith(ref, codeGraph, 1, 0);
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const gc_node_ref_t operand = valueOf[calleeValue] != rt::kInvalidNodeRef
                                              ? valueOf[calleeValue]
                                              : copyOf[calleeValue];
            if (calleeValue >= function.nodeCount() || !copied[calleeValue] ||
                operand == rt::kInvalidNodeRef) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const gc_node_ref_t made =
                transaction.edit().addOperNode(liftedSignature, nullptr, "transforms:jvp");
            liftedSelves.insert(made);
            transaction.edit().setNormInputs(made, std::span<const gc_node_ref_t>(&operand, 1));
            if (const std::optional<bool> stop = finishCall(made, liftedSignature, leadingWiths)) {
                return stop;
            }
            return std::nullopt;
        }
        // A function value the body captured from outside: the lifted code is bound over the
        // captures the value carries (and their directions, `kMovingCaptures`), and the moving
        // `with` parameters are parameters of the lifted code in the same call.
        if (capturedCode != nullptr) {
            const uint32_t calleeMoving   = movingWith | kMovingCaptures;
            FunctionType *const movedType = liftSignature(capturedCode->funcType(), calleeMoving);
            if (movedType == nullptr) {
                refuseMovingWith(ref, capturedCode, 1, 0);
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            const std::optional<gc_node_ref_t> liftedValue =
                liftedCapturedFunction(captured, movedType, movingWith);
            if (!liftedValue.has_value()) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            if (const std::optional<bool> stop = finishCall(*liftedValue, movedType, movingWith)) {
                return stop;
            }
            return std::nullopt;
        }
        const bool capturesMove       = movingClosureFills.contains(calleeValue);
        const uint32_t calleeMoving   = movingWith | (capturesMove ? kMovingCaptures : 0U);
        FunctionType *const movedType = liftSignature(codeGraph->funcType(), calleeMoving);
        if (movedType == nullptr) {
            // The code has no forward transform for this moving set (its result has no tangent
            // space, or it has neither a parameter nor a moving capture): a direction handed to a
            // `with` parameter would be lost, which is the refusal this call normally answers.
            refuseMovingWith(ref, codeGraph, 1, 0);
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        const std::optional<GraphId> liftedCode = liftedCalleeFor(codeId, *codeGraph, calleeMoving);
        if (!liftedCode.has_value()) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        std::vector<gc_node_ref_t> values;
        if (bound) {
            values.reserve(bound->captures.size());
            for (const gc_node_ref_t member : bound->captures) {
                if (member >= function.nodeCount() || !copied[member]) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                values.push_back(
                    valueOf[member] != rt::kInvalidNodeRef ? valueOf[member] : copyOf[member]);
            }
        }
        // When the captures move (`kMovingCaptures`), the lifted code closes over the direction of
        // **every** capture after the values (`liftedCaptureLayoutOf`), each the capture's own
        // where the walk has one and the zero of its parameter-law slot otherwise.
        const auto directionOf = [&](size_t at) -> gc_node_ref_t {
            const gc_node_ref_t member   = bound->captures[at];
            const rt::GCNode *memberFace = nodeOf(function, member);
            Type *const memberType =
                memberFace != nullptr ? const_cast<Type *>(memberFace->dataType()) : nullptr;
            return captureDirectionOf(member, memberType);
        };
        const std::optional<std::vector<gc_node_ref_t>> captures =
            liftedClosureCaptureNodesOf(values, capturesMove, directionOf);
        if (!captures.has_value()) {
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
        const gc_node_ref_t liftedValue =
            transaction.edit().addBindNode(*liftedCode, movedType, *captures);
        liftedSelves.insert(liftedValue);
        transaction.edit().addDependency(*liftedCode);
        if (const std::optional<bool> stop = finishCall(liftedValue, movedType, movingWith)) {
            return stop;
        }
        return std::nullopt;
    }
    if (refuseMovingWith(ref, nullptr, 1, 0)) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // A callee whose answer has no tangent space is copied as it stands, the same
    // reading the pre-pass takes for the same reason: the call's contribution to the
    // derivative is nothing, and the value it answers is what the body reads. The
    // call is written as it was: the callee value first among its `with` inputs, its
    // arguments as ordinary inputs, each as the value it is; a pair never reaches
    // them, because nothing here moves.
    // An answer that lifts by component (`Lift<(T0..Tn)>`, a function member lifting to
    // its lifted function) is not a value with no tangent space: the law gives it a
    // lifted shape, and the call below is the lifted callee at the lifted arguments, as
    // for any answer that has one. It is the one definition `liftedShapeOf` states, read
    // here and not restated.
    const LiftedShape calleeAnswerShape =
        liftedShapeOf(const_cast<Type *>(static_cast<const Type *>(calleeType->exitType())));
    const bool answerLiftsByComponent =
        calleeAnswerShape.type != nullptr && !calleeAnswerShape.pair;
    if (!answerLiftsByComponent &&
        !camel::core::tangentSpaceOf(calleeType->exitType()).hasSpace() &&
        holdsADifferentiable(calleeType->exitType())) {
        bool anyMoves = false;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            anyMoves = anyMoves || (input < function.nodeCount() && mayMove[input]);
        }
        for (gc_node_ref_t input : function.withInputsOf(ref)) {
            anyMoves = anyMoves || (input < function.nodeCount() && mayMove[input]);
        }
        if (anyMoves) {
            refusal.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            refusal.stop.construct = "a call whose answer holds a value that moves";
            refusal.stop.why       = std::format(
                "the call answers a value of type {} that holds a differentiable value "
                "inside a type with no tangent space of its own, so the direction would "
                "be dropped without a word",
                calleeType->exitType()->toString());
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
    }
    if (!answerLiftsByComponent &&
        !camel::core::tangentSpaceOf(calleeType->exitType()).hasSpace()) {
        const auto valueHalfOf = [&](gc_node_ref_t input) {
            return valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
        };
        std::vector<gc_node_ref_t> callArguments;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            callArguments.push_back(valueHalfOf(input));
        }
        std::vector<gc_node_ref_t> callCarries;
        for (gc_node_ref_t input : function.withInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            callCarries.push_back(valueHalfOf(input));
        }
        const gc_node_ref_t made = transaction.edit().addCallNode(node->dataType());
        if (!callArguments.empty()) {
            transaction.edit().setNormInputs(made, callArguments);
        }
        transaction.edit().setWithInputs(made, callCarries);
        copyOf[ref] = made;
        copied[ref] = true;
        ++copiedKinds;
        return std::nullopt;
    }
    FunctionType *jvpType = liftedOperatorType(calleeType);
    if (jvpType == nullptr) {
        if (!answerLiftsByComponent && calleeType->normTypesCount() == 0) {
            // A closure this body made over a value that moves has no constant-call reading, even
            // though it takes no ordinary parameter: its captures are lifted with their directions
            // (`liftBind`, `kMovingCaptures`), so its lifted code answers a (value, tangent) pair
            // and the answer moves with the captures. The constant reading below copies the call
            // with the value half of each argument and the zero tangent, which would run the
            // lifted closure as a source-shaped callee and drop the answer's tangent -- a wrong
            // value with nothing said. The call is refused here by name instead; the cut that
            // would stand behind the lifted pair still has to reduce a lifted function value to
            // the primal the value half needs.
            if (movingClosureFills.contains(calleeValue)) {
                refusal.stop.origin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                refusal.stop.construct =
                    "a call of a closure made in the body over a value that moves, of no ordinary "
                    "parameter";
                refusal.stop.why =
                    "the closure's captures move, so its lifted code answers a (value, tangent) "
                    "pair whose tangent is not the zero of the answer; a call of a function value "
                    "of no ordinary parameter is a constant of this lift only when nothing the "
                    "callee holds moves, and this one's captures do";
                os << "REINTERP jvp function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            // A call through a function value of no ordinary parameter is a constant of this
            // lift, the same reading the pre-pass takes for a direct call to a function of no
            // ordinary parameters (`liftFuncValue`, `constantCalls`): the callee takes no tangent
            // to hand in, so nothing the call reads moves and the lift never needs the callee's
            // code. The call is copied, the value half of each argument as it is, and the
            // answer's tangent is the zero of its own type.
            //
            // This is the candidate reading of skeleton section 7 where it can be answered: a
            // callee with no ordinary parameter has the same constant value whichever function
            // the value names, so every candidate passes and none has to be refused. A call that
            // *can* move is lifted above as `jvp(v)`, which reads the graph the value names when
            // the call runs -- a function that arrives as a parameter has no callers in the
            // program facts and so no candidates at build time, and refusing that shape would
            // refuse the run-time lift the transform already writes (`jvp_lifts_a_call_through_a
            // _value`). Only a callee whose graph the program does not hold, or a body the walk
            // cannot lift at all, is refused, and it is refused by name where the walk stops.
            const auto valueHalfOf = [&](gc_node_ref_t input) {
                return valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
            };
            std::vector<gc_node_ref_t> callArguments;
            for (gc_node_ref_t input : function.normInputsOf(ref)) {
                if (input >= function.nodeCount() || !copied[input]) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                callArguments.push_back(valueHalfOf(input));
            }
            std::vector<gc_node_ref_t> callCarries;
            for (gc_node_ref_t input : function.withInputsOf(ref)) {
                if (input >= function.nodeCount() || !copied[input]) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                callCarries.push_back(valueHalfOf(input));
            }
            const gc_node_ref_t made = transaction.edit().addCallNode(node->dataType());
            if (!callArguments.empty()) {
                transaction.edit().setNormInputs(made, callArguments);
            }
            transaction.edit().setWithInputs(made, callCarries);
            copyOf[ref] = made;
            copied[ref] = true;
            ++copiedKinds;
            if (camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
                const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
                tangentOf[ref] = constantZero != rt::kInvalidNodeRef
                                     ? constantZero
                                     : zeroOfValueAtRunTime(made, node->dataType());
            }
            return std::nullopt;
        }
        // `jvp` takes a function of at least one ordinary parameter whose result has a
        // tangent space; a value outside that shape has no forward transform to reach,
        // and the operator says so itself where a program asks for it.
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    const auto *liftedType = tt::as_ptr<FunctionType>(jvpType->exitType());
    if (liftedType == nullptr) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    // The value the call goes through is the callee value's **lifted self**
    // (`liftedValueOf`, the one place the law is turned into a node): `jvp(v)` where
    // the value was carried as it is -- a parameter, a constant, a `with` value, a
    // closure -- because which graph `v` names is a question only the run time answers;
    // and the value itself where the walk already wrote its lift (an answer that lifts
    // to its lifted self, a member projection of one), where `jvp(v)` would lift the
    // lift. The call is that function at the lifted arguments either way -- `Lift<A =>
    // B>` applied to `Lift<a>` -- and the two shapes differ only in where the lifted
    // function came from.
    gc_node_ref_t liftedValue = knownClosure;
    if (liftedValue == rt::kInvalidNodeRef) {
        const ::Function *captured = capturedFunctionOf(calleeValue);
        if (captured != nullptr && captured->graph()->funcType() != nullptr &&
            captured->graph()->funcType()->equals(calleeType)) {
            // The closure the bind makes is the *lifted* closure, closed over the captures and
            // their directions (`liftedCapturedFunction`, `kMovingCaptures`), so its type is the
            // lifted signature the operator answers (`liftedType`), not the source type the
            // callee value was read as: in lifted code a function value has one form, the lifted
            // closure, and its signature lifts every parameter and result (nested-transforms 2.5;
            // the lift of a function value, 2.4), and a value is read by its `Lift<F>` type
            // (design principles 12.1). A lifted body that calls it asks this node's type for the
            // lift of its call (`liftCall`); a source-typed bind would ask for the first lift of
            // a closure that is already lifted -- the lift of the lift, which is one level short
            // of the arguments the call hands it.
            const bool hadRefusal = !refusal.stop.uri.empty() || !refusal.stop.why.empty() ||
                                    !refusal.stop.sentence.empty();
            const std::optional<gc_node_ref_t> bound =
                liftedCapturedFunction(captured, const_cast<FunctionType *>(liftedType));
            if (!bound.has_value()) {
                // The nested lift may have stopped at a primitive it has no rule for and named it
                // (its operator and the reason); that refusal stands where the primitive was
                // written and is the one the reader needs. The call site's sentence is for a
                // capture the lift simply cannot write a value for, and only when nothing inside
                // said why.
                if (!hadRefusal && (!refusal.stop.uri.empty() || !refusal.stop.why.empty() ||
                                    !refusal.stop.sentence.empty())) {
                    discardBranches();
                    return std::optional<bool>(fail(refusal));
                }
                const auto origin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                refusal.stop.origin    = origin;
                refusal.stop.construct = "a call through a captured function value";
                refusal.stop.why       = std::string(
                    "the captured function's code closes over a value this lift cannot name in "
                    "the lifted graph, so its lift has no capture to bind the call to");
                os << "REINTERP jvp function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                discardBranches();
                return std::optional<bool>(fail(refusal));
            }
            liftedValue = *bound;
        } else {
            liftedValue = liftedValueOf(calleeValue, calleeType);
        }
    }
    if (liftedValue == rt::kInvalidNodeRef) {
        discardBranches();
        return std::optional<bool>(fail(refusal));
    }
    if (const std::optional<bool> stop = finishCall(liftedValue, liftedType, 0)) {
        return stop;
    }
    return std::nullopt;
}

std::optional<bool> JvpLift::liftLoop(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A loop is a region of this graph: the rounds are the region's and the LOOP
    // node's value is the state. Lifting it is lifting the state into a pair -- the
    // node's type is the pair, the body's state port is a pair port (whose halves the
    // body reads through projections), and the region's result is the pair of the
    // body's new value and its tangent. The inputs and the region are wired after the
    // walk. The node names no graph: the rounds are the region (design
    // principles 4.3).
    //
    // A loop a producer gave collection slots has a value that is not the state alone:
    // it is `Tuple(state…, array…)` (`LoopView`), and only the state part is lifted.
    // `liftedLoopValueType` answers both cases, and the body's result is written by the
    // same rule, so the node's type and what its region yields say the same thing.
    if (function.loopRegionOf(ref, rt::GCRegionKind::LoopFilter) != 0) {
        // The filter is a region of its own; this lift copies the condition and the body and would
        // lift neither the filter's ports nor its nodes. Refused rather than lifted wrongly.
        complete = false;
        return std::nullopt;
    }
    const rt::GCLoopBody *read = nodeBodyOrNull<rt::GCLoopBody>(function, ref);
    rt::GCLoopBody body{};
    if (read != nullptr) {
        body = *read;
    }
    rt::GCLoopBody liftedBody = body;
    const size_t stateCount   = loopStateCountOf(ref, body);
    // A loop whose delivered sequence is read only by terminal readers keeps its state
    // terminal and its delivered element count, not the sequence of the rounds' states:
    // its node's value is the terminal record `(terminal state, delivered rounds)` and its
    // body result keeps the (lifted) states and the collections as they were written.
    // The readers then answer for the final state or for the count, and `split` never sees
    // the whole sequence.
    bool terminalMode =
        terminalLoopLiftable(ref, node->dataType(), stateCount, body.collectionCount);
    Type *terminalType = nullptr;
    if (terminalMode) {
        const std::vector<Type *> stateTypes =
            terminalLoopStateTypes(node->dataType(), stateCount, body.collectionCount);
        std::vector<Type *> terminalStateTypes;
        terminalStateTypes.reserve(stateCount);
        for (Type *stateType : stateTypes) {
            terminalStateTypes.push_back(terminalStateTypeOf(stateType));
        }
        if (terminalStateTypes.size() != stateCount) {
            terminalMode = false;
        } else if (stateCount == 1) {
            terminalType = terminalStateTypes.front();
        } else {
            terminalType = TupleType::create(std::move(terminalStateTypes));
        }
        if (terminalType == nullptr) {
            terminalMode = false;
        }
    }
    // A loop that collects values whose tangents exist collects the tangents too, in
    // slots of their own: the lifted loop has twice the collection slots. A terminal-mode
    // loop has no reader of the collected values, so it keeps the one collection layout
    // its body result already lifts for the states.
    const bool liftCollections = !terminalMode && loopLiftsCollections(ref, body, stateCount);
    if (liftCollections) {
        liftedBody.collectionCount =
            static_cast<decltype(liftedBody.collectionCount)>(body.collectionCount * 2);
    }
    Type *liftedValueType = nullptr;
    if (terminalMode) {
        const std::vector<Type *> recordParts{terminalType, Type::Int64()};
        liftedValueType = TupleType::create(recordParts);
    } else {
        liftedValueType = liftedLoopValueType(
            node->dataType(),
            body.collectionCount,
            stateCount,
            liftCollections);
    }

    if (liftedValueType == nullptr) {
        // A loop whose state this transform cannot pair: the copy would have the old
        // value type and a body yielding the pair, and the two would only disagree at
        // run time. Refused here instead (design principles: a wrong derivative that
        // looks like one is the expensive kind of wrong).
        complete = false;
        return std::nullopt;
    }
    copyOf[ref] = transaction.edit().addLoopNode(liftedBody, liftedValueType);
    if (terminalMode) {
        transaction.edit().markTerminalRecord(copyOf[ref]);
        terminalLoops.emplace(
            ref,
            TerminalLoop{
                copyOf[ref],
                terminalType,
                stateCount,
                body.collectionCount,
                stateCount,
                stateCount + body.collectionCount});
    }
    copied[ref] = true;
    ++copiedKinds;
    // The mark that says which of this loop's collection slots are the values and which are their
    // tangents (`loop_pairs.h`): a type cannot say it -- a loop collecting two arrays of one type
    // reads exactly like one value slot and its tangent slot -- so the lift says it on the loop it
    // built, and a reader that finds no mark treats the loop as the program's own. The loop the
    // program wrote may already carry attributes of its own (`repetition.ordered` of a
    // comprehension, which the builder wrote): the mark is added to them and never replaces them,
    // and they are carried over from the node this lift read, since a loop node built here starts
    // with none.
    if (liftCollections) {
        const gc_node_ref_t made             = copyOf[ref];
        const camel::core::attr::AttrKey key = tangentPairsKey();
        if (key != camel::core::attr::kNoKey) {
            const camel::core::attr::AttrSetId existing = function.nodeAttrs(ref);
            const camel::core::attr::AttrSetId united   = camel::core::attr::unite(
                existing,
                camel::core::attr::single(
                    key,
                    camel::core::attr::symbol(std::string(kValueThenTangent))));
            transaction.edit().setNodeAttrs(made, united);
        }
    }
    // What the node hands its readers. With one state the lifted value *is* that
    // state's pair, so a reader projects the two halves exactly as it does from a
    // lifted call. With more, the value is the tuple of the states' pairs -- component
    // j is
    // `(state_j, its tangent)` -- and a reader of one state (`t.0` of the value) or of
    // the whole thing at an exit wants the two halves back in tuple form: the value
    // tuple and the tangent tuple, filled from the components' halves. A loop that
    // keeps collection slots is left alone: its value carries the tapes, and no reader
    // wants half of a recording.
    if (!terminalMode && (body.collectionCount == 0 || liftCollections) &&
        interiorPairOf(node->dataType()) != nullptr) {
        if (stateCount == 1 && body.collectionCount == 0) {
            const gc_node_ref_t loopPair = copyOf[ref];
            const gc_node_ref_t half = transaction.edit().addMemberReadNode(node->dataType(), 0);
            transaction.edit().setNormInputs(half, std::span<const gc_node_ref_t>(&loopPair, 1));
            const gc_node_ref_t halfTangent =
                transaction.edit().addMemberReadNode(node->dataType(), 1);
            transaction.edit().setNormInputs(
                halfTangent,
                std::span<const gc_node_ref_t>(&loopPair, 1));
            valueOf[ref]   = half;
            tangentOf[ref] = halfTangent;
            pairIsTheCopy.insert(ref);
        } else if (liftedValueType->code() == camel::core::type::TypeCode::Tuple) {
            const auto *valueTuple = static_cast<TupleType *>(liftedValueType);
            // The components the program wrote: the states, then what the loop
            // collects. A lifted collection's tangents stand after all of them.
            const size_t count = stateCount + body.collectionCount;
            std::vector<gc_node_ref_t> values;
            std::vector<gc_node_ref_t> tangents;
            std::vector<size_t> slots(count);
            values.reserve(count);
            tangents.reserve(count);
            for (size_t j = 0; j < count; ++j) {
                slots[j]                      = j;
                const gc_node_ref_t loopValue = copyOf[ref];
                const gc_node_ref_t component = transaction.edit().addMemberReadNode(
                    valueTuple->typeAt(j),
                    static_cast<uint32_t>(j));
                transaction.edit().setNormInputs(
                    component,
                    std::span<const gc_node_ref_t>(&loopValue, 1));
                if (j >= stateCount) {
                    // A collected array and the array of its tangents.
                    const size_t at = count + (j - stateCount);
                    const gc_node_ref_t collectedTangent = transaction.edit().addMemberReadNode(
                        valueTuple->typeAt(at),
                        static_cast<uint32_t>(at));
                    transaction.edit().setNormInputs(
                        collectedTangent,
                        std::span<const gc_node_ref_t>(&loopValue, 1));
                    values.push_back(component);
                    tangents.push_back(collectedTangent);
                    continue;
                }
                const auto *pairType     = static_cast<const TupleType *>(valueTuple->typeAt(j));
                const gc_node_ref_t half =
                    transaction.edit().addMemberReadNode(pairType->typeAt(0), 0);
                transaction.edit().setNormInputs(
                    half,
                    std::span<const gc_node_ref_t>(&component, 1));
                const gc_node_ref_t halfTangent =
                    transaction.edit().addMemberReadNode(pairType->typeAt(1), 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&component, 1));
                values.push_back(half);
                tangents.push_back(halfTangent);
            }
            valueOf[ref]   = fillWithPayload(node->dataType(), slots, values);
            tangentOf[ref] = fillWithPayload(node->dataType(), slots, tangents);
            // A reader of one member answers that member's half; see `membersOfFill`.
            membersOfFill[valueOf[ref]]   = values;
            membersOfFill[tangentOf[ref]] = tangents;
        }
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftEach(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // The body of an EACH is one round, written in its own region over ports for the
    // round's elements (or the round number, for a tuple space). The forward lift runs
    // each round on the pair (element, direction) and hands its reader the value and the
    // direction as the same pair of arrays. An array the repetition walks is zipped with
    // its tangent array first; each round's element is the pair at its position. A round
    // whose body hands the element straight back therefore keeps its value and its zero
    // tangent (`each for x in xs do x`), and a computing body gets both halves from the
    // laws, with the captured values moved to zero as every other lift does.
    const auto refuseEach = [&](const char *construct, const char *why) -> std::optional<bool> {
        refusal.stop.origin    = function.nodeOrigin(ref);
        refusal.stop.construct = construct;
        refusal.stop.why       = why;
        return std::optional<bool>(fail(refusal));
    };
    const rt::GCEachBody each = function.eachBodyOf(ref);
    uint32_t bodyRegion       = 0;
    uint32_t condRegion       = 0;
    bool keyed                = false;
    for (uint32_t r = 1; r < function.regionCount(); ++r) {
        const rt::GCRegion *part = function.region(r);
        if (part == nullptr || part->owner != ref) {
            continue;
        }
        if (part->kind == rt::GCRegionKind::EachBody) {
            bodyRegion = r;
        } else if (part->kind == rt::GCRegionKind::EachCond) {
            condRegion = r;
        } else if (part->kind == rt::GCRegionKind::EachKey) {
            keyed = true;
        }
    }
    if (keyed) {
        return refuseEach(
            "an `each` whose rounds are keyed",
            "a keyed `each` groups rounds by a key the transform cannot pair a direction with");
    }
    if (each.join == rt::EachJoin::Arrived) {
        return refuseEach(
            "an `each arrived` comprehension",
            "its answers arrive in the order the rounds finish, not by position");
    }
    const auto norm = function.normInputsOf(ref);
    if (bodyRegion == 0 || norm.empty()) {
        return refuseEach(
            "an `each` without a body region or an iterated value",
            "the forward lift reads the rounds from the body region and the space");
    }
    const rt::GCNode *spaceNode =
        norm.front() < function.nodeCount() ? nodeOf(function, norm.front()) : nullptr;
    if (spaceNode == nullptr || spaceNode->dataType() == nullptr) {
        return refuseEach("an `each` over a value with no type", "the space is not in the graph");
    }
    Type *const spaceType = const_cast<Type *>(spaceNode->dataType());
    const bool arraySpace = each.spaceForm == 0;
    if (arraySpace && spaceType->code() == camel::core::type::TypeCode::Stream) {
        // A stream is delivered round by round, not indexed: its tangent is the array of its
        // elements' tangents, and there is no array beside the stream to zip it with. The
        // reverse walk's EACH carries a stream through the tape (its rounds still run in order);
        // the forward lift pairs an indexed array with its direction and does not pair a
        // delivered one.
        return refuseEach(
            "an `each` over a stream",
            "the forward lift pairs an indexed array with the array of its tangents; a stream's "
            "rounds are delivered, not indexed, so no array stands beside it to pair with");
    }
    if (each.spaceForm > 1 ||
        (arraySpace && spaceType->code() != camel::core::type::TypeCode::Array) ||
        (arraySpace && norm.size() != 1) || (!arraySpace && norm.empty())) {
        return refuseEach(
            "an `each` over a tuple space",
            "the forward lift zips one array with its tangent; a tuple space is not carried yet");
    }
    const auto *spaceArray = tt::as_ptr<camel::core::type::ArrayType>(spaceType);
    Type *const elementType =
        arraySpace && spaceArray != nullptr ? const_cast<Type *>(spaceArray->elemType()) : nullptr;
    const auto bodyPortsOld = function.regionPorts(bodyRegion);
    const rt::GCNode *bodyPortNode =
        bodyPortsOld.size() == 1 && bodyPortsOld.front() < function.nodeCount()
            ? nodeOf(function, bodyPortsOld.front())
            : nullptr;
    if ((arraySpace && elementType == nullptr) || bodyPortsOld.size() != 1 ||
        bodyPortNode == nullptr) {
        return refuseEach(
            "an `each` whose body does not take one element",
            "the body region takes exactly one element or round port");
    }
    const rt::GCRegion *const bodyPart = function.region(bodyRegion);
    const rt::GCNode *const bodyResultNode =
        bodyPart != nullptr && bodyPart->result < function.nodeCount()
            ? nodeOf(function, bodyPart->result)
            : nullptr;
    if (bodyResultNode == nullptr || bodyResultNode->dataType() == nullptr) {
        return refuseEach("an `each` whose body has no result", "the body region has no value");
    }
    Type *const bodyResultType = const_cast<Type *>(bodyResultNode->dataType());
    if (bodyResultType->code() == camel::core::type::TypeCode::Stream) {
        return refuseEach(
            "an `each` whose body answers a stream",
            "a stream has no tangent shape this lift can pair");
    }
    const gc_node_ref_t bodyResultOld  = bodyPart->result;
    const gc_node_ref_t bodyValueOld   = valueOf[bodyResultOld] != rt::kInvalidNodeRef
                                             ? valueOf[bodyResultOld]
                                             : copyOf[bodyResultOld];
    const gc_node_ref_t bodyTangentOld = tangentOf[bodyResultOld];
    TupleType *const resultPair        = pairTypeOf(bodyResultType);
    if (bodyValueOld == rt::kInvalidNodeRef) {
        return refuseEach("an `each` whose body has no lifted value", "the body was not lifted");
    }
    if (resultPair != nullptr && bodyTangentOld == rt::kInvalidNodeRef) {
        return refuseEach(
            "an `each` whose body result has no tangent",
            "the body's value moves but the walk produced no direction for it");
    }
    // The round's element, when it moves, is handed in as a pair: the array of values and
    // the array of their tangents, zipped. The body's element port is the pair port the
    // port lift made (and the condition's port, when the repetition filters).
    const bool pairedElement = pairTypeOf(const_cast<Type *>(bodyPortNode->dataType())) != nullptr;
    if (!arraySpace && pairedElement) {
        return refuseEach(
            "an `each` over a range whose round moves",
            "a range's round is its number, which has no tangent to pair");
    }
    std::vector<gc_node_ref_t> liftedNorm;
    for (gc_node_ref_t space : norm) {
        const gc_node_ref_t liftedSpace =
            valueOf[space] != rt::kInvalidNodeRef ? valueOf[space] : copyOf[space];
        if (liftedSpace == rt::kInvalidNodeRef) {
            return refuseEach(
                "an `each` whose space was not lifted",
                "the iteration space has no copy");
        }
        liftedNorm.push_back(liftedSpace);
    }
    const gc_node_ref_t spaceValueOld = liftedNorm.front();
    if (pairedElement) {
        const gc_node_ref_t spaceTangentOld = tangentOf[norm.front()];
        if (spaceTangentOld == rt::kInvalidNodeRef) {
            return refuseEach(
                "an `each` over an array that has no tangent",
                "the element's direction is the array element's, and the array carries none");
        }
        TupleType *const elementPair = pairTypeOf(elementType);
        if (elementPair == nullptr) {
            return refuseEach(
                "an `each` whose element has no pair",
                "the element cannot be paired");
        }
        Type *const zippedType = camel::core::type::ArrayType::create(elementPair);
        const gc_node_ref_t zipped =
            transaction.edit().addOperNode(zippedType, nullptr, camel::core::uri::StructZip);
        const std::array<gc_node_ref_t, 2> zippedInputs{spaceValueOld, spaceTangentOld};
        transaction.edit().setNormInputs(zipped, zippedInputs);
        liftedNorm.front() = zipped;
    }
    const gc_node_ref_t parentRegion = transaction.edit().insertRegion();
    const uint32_t liftedBodyRegion =
        bodyRegion < liftedRegion.size() ? liftedRegion[bodyRegion] : 0;
    const uint32_t liftedCondRegion =
        condRegion != 0 && condRegion < liftedRegion.size() ? liftedRegion[condRegion] : 0;
    if (liftedBodyRegion == 0) {
        return refuseEach("an `each` whose body has no lifted region", "the region was not cloned");
    }
    const auto liftedBodyPorts = eachRegionPorts.find(bodyRegion);
    if (liftedBodyPorts == eachRegionPorts.end() || liftedBodyPorts->second.empty()) {
        return refuseEach(
            "an `each` whose body ports were not lifted",
            "the element port is missing");
    }
    auto typeOfLiftedNode = [&](gc_node_ref_t made) -> Type * {
        const auto *madeNode = transaction.edit().node(made);
        return madeNode != nullptr ? madeNode->header.dataType : nullptr;
    };
    const auto paramsOf = [&](const std::vector<gc_node_ref_t> &ports) -> FunctionType * {
        camel::core::type::param_vec_t params;
        params.reserve(ports.size());
        for (gc_node_ref_t port : ports) {
            Type *portType = typeOfLiftedNode(port);
            if (portType == nullptr) {
                return nullptr;
            }
            params.push_back({portType, false});
        }
        return FunctionType::create(camel::core::type::param_vec_t{}, params, Type::Void());
    };
    // The new body result: the pair of the body's value and its tangent, or the value
    // alone when the body answers something with no tangent space.
    gc_node_ref_t newBodyResult = bodyValueOld;
    if (resultPair != nullptr) {
        const gc_node_ref_t saved = transaction.edit().insertRegion();
        transaction.edit().setInsertRegion(liftedBodyRegion);
        const std::array<gc_node_ref_t, 2> halves{bodyValueOld, bodyTangentOld};
        newBodyResult = fillTupleOf(resultPair, halves);
        transaction.edit().setInsertRegion(saved);
    }
    Type *const liftedResultType =
        resultPair != nullptr
            ? static_cast<Type *>(camel::core::type::ArrayType::create(resultPair))
            : const_cast<Type *>(node->dataType());
    const gc_node_ref_t lifted = transaction.edit().addEachNode(each, liftedResultType);
    transaction.edit().setRegionOwner(liftedBodyRegion, lifted, bodyPart->index);
    transaction.edit().setRegionPorts(liftedBodyRegion, liftedBodyPorts->second);
    const FunctionType *bodyParams = paramsOf(liftedBodyPorts->second);
    if (bodyParams == nullptr) {
        return refuseEach("an `each` whose body port has no type", "a lifted port has no type");
    }
    transaction.edit().setRegionParams(liftedBodyRegion, bodyParams);
    transaction.edit().setRegionResult(liftedBodyRegion, newBodyResult);
    gc_node_ref_t condResult = rt::kInvalidNodeRef;
    if (condRegion != 0) {
        const auto liftedCondPorts         = eachRegionPorts.find(condRegion);
        const rt::GCRegion *const condPart = function.region(condRegion);
        if (liftedCondPorts == eachRegionPorts.end() || liftedCondPorts->second.empty() ||
            condPart == nullptr || condPart->result >= function.nodeCount()) {
            return refuseEach(
                "an `each` whose condition was not lifted",
                "the condition port or result is missing");
        }
        condResult = valueOf[condPart->result] != rt::kInvalidNodeRef ? valueOf[condPart->result]
                                                                      : copyOf[condPart->result];
        if (condResult == rt::kInvalidNodeRef || liftedCondRegion == 0) {
            return refuseEach(
                "an `each` whose condition has no lifted value",
                "the condition was not lifted");
        }
        transaction.edit().setRegionOwner(liftedCondRegion, lifted, condPart->index);
        transaction.edit().setRegionPorts(liftedCondRegion, liftedCondPorts->second);
        const FunctionType *condParams = paramsOf(liftedCondPorts->second);
        if (condParams == nullptr) {
            return refuseEach(
                "an `each` whose condition port has no type",
                "a lifted port has no type");
        }
        transaction.edit().setRegionParams(liftedCondRegion, condParams);
        transaction.edit().setRegionResult(liftedCondRegion, condResult);
    }
    transaction.edit().setNormInputs(lifted, liftedNorm);
    std::vector<gc_node_ref_t> withInputs;
    withInputs.push_back(newBodyResult);
    if (condRegion != 0) {
        withInputs.push_back(condResult);
    }
    // The slot the rounds are counted in is a port the EACH owns beside its regions.
    const gc_node_ref_t countPort = transaction.edit().addPortNode(
        Type::Int64(),
        transaction.edit().allocateRuntimeSlot(Type::Int64()));
    transaction.edit().setNodeRegion(countPort, parentRegion);
    withInputs.push_back(countPort);
    transaction.edit().setWithInputs(lifted, withInputs);
    // The value and the tangent are read back from the pairs the rounds answer. Each
    // projection is an EACH over the array of pairs, so no reader sees the tape.
    auto projectComponent = [&](Type *componentType, uint32_t component) -> gc_node_ref_t {
        gc_node_ref_t made = rt::kInvalidNodeRef;
        if (resultPair == nullptr) {
            return made;
        }
        const gc_node_ref_t sourceTypeNode = lifted;
        const uint32_t saved               = transaction.edit().insertRegion();
        made                               = transaction.edit().addEachNode(
            rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
            camel::core::type::ArrayType::create(componentType));
        const uint32_t projectionRegion =
            transaction.edit().addRegion(rt::GCRegionKind::EachBody, parentRegion, made, 0);
        transaction.edit().setInsertRegion(projectionRegion);
        const gc_node_ref_t port = transaction.edit().addPortNode(
            resultPair,
            transaction.edit().allocateRuntimeSlot(resultPair));
        transaction.edit().setNodeRegion(port, projectionRegion);
        const std::array<gc_node_ref_t, 1> projectionPorts{port};
        transaction.edit().setRegionPorts(projectionRegion, projectionPorts);
        camel::core::type::param_vec_t projectionParams;
        projectionParams.push_back({resultPair, false});
        transaction.edit().setRegionParams(
            projectionRegion,
            FunctionType::create(camel::core::type::param_vec_t{}, projectionParams, Type::Void()));
        const gc_node_ref_t member = transaction.edit().addMemberReadNode(componentType, component);
        transaction.edit().setNormInputs(member, projectionPorts);
        transaction.edit().setRegionResult(projectionRegion, member);
        transaction.edit().setInsertRegion(saved);
        const std::array<gc_node_ref_t, 1> projectionInputs{sourceTypeNode};
        transaction.edit().setNormInputs(made, projectionInputs);
        const gc_node_ref_t countPort = transaction.edit().addPortNode(
            Type::Int64(),
            transaction.edit().allocateRuntimeSlot(Type::Int64()));
        transaction.edit().setNodeRegion(countPort, parentRegion);
        const std::array<gc_node_ref_t, 2> projectionWith{member, countPort};
        transaction.edit().setWithInputs(made, projectionWith);
        return made;
    };
    gc_node_ref_t valueResult   = lifted;
    gc_node_ref_t tangentResult = rt::kInvalidNodeRef;
    if (resultPair != nullptr) {
        valueResult   = projectComponent(resultPair->typeAt(0), 0);
        tangentResult = projectComponent(resultPair->typeAt(1), 1);
        if (valueResult == rt::kInvalidNodeRef || tangentResult == rt::kInvalidNodeRef) {
            return refuseEach(
                "an `each` whose pair was not projected",
                "the projection was not made");
        }
        tangentOf[ref] = tangentResult;
    }
    copyOf[ref]  = valueResult;
    valueOf[ref] = valueResult;
    copied[ref]  = true;
    ++copiedKinds;
    return std::nullopt;
}

/// The function value `value` applies `first_with_as_param` to, or `kInvalidNodeRef` when `value`
/// is not an application of it to one function. The wrapper only promotes a parameter; a reader
/// that wants the function behind it (the lift's refusal place, a direct call of a closure, the
/// split of a promoted code) asks here, and does not look the operator up by its name.
gc_node_ref_t firstWithAsParamOperandOf(const rt::GCGraph &function, gc_node_ref_t value) {
    if (value == rt::kInvalidNodeRef) {
        return rt::kInvalidNodeRef;
    }
    const auto *const body = nodeBodyOrNull<rt::GCOperBody>(function, value);
    if (body == nullptr ||
        body->oper != camel::transforms::primalOperator(
                          camel::transforms::LiftedOperatorKind::FirstWithAsParam)) {
        return rt::kInvalidNodeRef;
    }
    const auto args = function.normInputsOf(value);
    return args.size() == 1 ? args.front() : rt::kInvalidNodeRef;
}

/// Holds the function value `value` — a `::Function::create` whose reference the caller hands over
/// — across `body`, then releases that reference and answers what `body` answered. Every site that
/// makes a function value for a lift (create, hold, lift or run a primal kernel, release) holds it
/// through here, so the hold and the release are written once.
template <typename Body>
auto heldFunction(::Function *value, const char *holdName, Body &&body) -> decltype(body(value)) {
    mm::RootHandle root(mm::autoSpace(), value, value->graph()->funcType(), holdName);
    auto result = body(root.getAs<::Function>());
    root.getAs<::Function>()->releaseCount();
    return result;
}

/// Lifts the function value `value` the lift itself made (`::Function::create`), held by a root
/// through the lift's safepoints and released as the helper answers.
JvpGraph liftCreatedFunction(
    const camel::core::context::context_ptr_t &context, ::Function *value, std::ostream &os,
    const camel::core::RuleFamily &family, bool movingCaptures, uint32_t movingWith,
    const char *holdName) {
    return heldFunction(value, holdName, [&](::Function *held) {
        return buildJvpGraph(context, held, os, family, movingCaptures, movingWith);
    });
}

void JvpLift::recordWrittenAggregate(
    gc_node_ref_t ref, const rt::GCOperBody &body, const std::vector<gc_node_ref_t> &originals,
    std::vector<gc_node_ref_t> &inputs) {
    const bool writesArray = body.oper == camel::core::oper::SetIndex;
    const bool writesField = body.oper == camel::core::oper::SetField;
    if (!writesArray && !writesField) {
        return;
    }
    const gc_node_ref_t made = copyOf[ref];
    if (made == rt::kInvalidNodeRef || originals.size() < 3 || inputs.size() < 3 ||
        originals[0] >= function.nodeCount() || originals[1] >= function.nodeCount() ||
        originals[2] >= function.nodeCount() || !copied[originals[2]]) {
        return;
    }
    // The place a write names has to be a constant of the graph: a dynamic index says nothing
    // about which member the write replaced, so the written node gets no record and its readers
    // take no shortcut.
    const std::optional<slot_t> place = function.view().constantOf(originals[1]);
    if (!place.has_value()) {
        return;
    }
    const int64_t position = camel::core::rtdata::fromSlot<int64_t>(*place);
    if (position < 0) {
        return;
    }
    const gc_node_ref_t base =
        valueOf[originals[0]] != rt::kInvalidNodeRef ? valueOf[originals[0]] : copyOf[originals[0]];
    // The lifted value of the member the write stores: a function value is its lifted self, the
    // same reading `liftFill` records for a fill's member; anything else is the value the write
    // carries and its direction.
    const rt::GCNode *const valueFace = nodeOf(function, originals[2]);
    Type *const memberType =
        valueFace != nullptr ? const_cast<Type *>(valueFace->dataType()) : nullptr;
    const gc_node_ref_t plain =
        valueOf[originals[2]] != rt::kInvalidNodeRef ? valueOf[originals[2]] : copyOf[originals[2]];
    gc_node_ref_t memberValue = plain;
    if (memberType != nullptr && memberType->code() == TypeCode::Function) {
        const gc_node_ref_t lifted = liftedValueOf(originals[2], memberType);
        if (lifted != rt::kInvalidNodeRef) {
            memberValue = lifted;
        }
    }
    if (writesArray) {
        // An array's slots stay the source-shaped elements, as `liftFill` leaves them: the lifted
        // element is what the read's record hands the index read, not what the array stores.
        const auto at = arrayFillMembers.find(base);
        if (at == arrayFillMembers.end() || static_cast<size_t>(position) >= at->second.size()) {
            return;
        }
        std::vector<gc_node_ref_t> members     = at->second;
        members[static_cast<size_t>(position)] = memberValue;
        arrayFillMembers[made]                 = std::move(members);
        return;
    }
    const auto at = fieldsOfStructFill.find(base);
    if (at == fieldsOfStructFill.end() || static_cast<size_t>(position) >= at->second.size()) {
        return;
    }
    // A struct fill carries the lifted member in the field (`liftFill`), so the written struct
    // stores the same lifted value a fill would have: a reader that does not take the field's
    // record still reads a function the lift made, not a source closure the lifted call cannot
    // fill.
    inputs[2] = memberValue;
    transaction.edit().setNormInputs(made, inputs);
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> fields = at->second;
    fields[static_cast<size_t>(position)] = {memberValue, tangentOf[originals[2]]};
    fieldsOfStructFill[made]              = std::move(fields);
}

std::optional<bool> JvpLift::liftOper(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    if (const auto read = memberReadOf(function, ref);
        read.has_value() && read->kind == rt::MemberKind::TupleIndex) {
        const gc_node_ref_t base = rt::valueBehindGates(function, read->value);
        if (const auto at = terminalLoops.find(base);
            at != terminalLoops.end() &&
            static_cast<size_t>(read->place) >= at->second.sequenceStart &&
            (at->second.sequenceEnd == 0 ||
             static_cast<size_t>(read->place) < at->second.sequenceEnd)) {
            copyOf[ref] = at->second.record;
            copied[ref] = true;
            ++copiedKinds;
            return std::nullopt;
        }
    }
    {
        bool handled  = false;
        auto terminal = liftTerminalReader(ref, node, region, handled);
        if (handled) {
            return terminal;
        }
    }
    const auto *body = nodeBodyOrNull<camel::runtime::GCOperBody>(function, ref);
    if (body != nullptr && body->uri() == camel::core::uri::IndexArr) {
        // An array the body filled in this graph read at a constant index: the element is the
        // node the fill stored, not a read of the source-shaped array. A function element is
        // the lifted closure the fill's member value is (`liftFill`), so the read keeps the
        // captures' directions rather than handing on a source closure.
        const std::span<const gc_node_ref_t> operands = function.normInputsOf(ref);
        if (operands.size() >= 2 && operands.front() < function.nodeCount() &&
            operands.front() < copied.size() && copied[operands.front()] &&
            operands[1] < function.nodeCount()) {
            if (const auto at = arrayFillMembers.find(copyOf[operands.front()]);
                at != arrayFillMembers.end()) {
                if (const std::optional<slot_t> index = function.view().constantOf(operands[1]);
                    index.has_value()) {
                    const int64_t position = camel::core::rtdata::fromSlot<int64_t>(*index);
                    if (position >= 0 && static_cast<size_t>(position) < at->second.size() &&
                        at->second[static_cast<size_t>(position)] != rt::kInvalidNodeRef) {
                        const gc_node_ref_t element = at->second[static_cast<size_t>(position)];
                        // Only a closure element is read as the lifted closure itself: it is the
                        // value the fill stored, and it carries its captures' directions as one
                        // function value. An element with a tangent space of its own (a record,
                        // a tuple, an array) is not the pair the reader needs; it goes through
                        // the lifted index below so the element and its direction are both
                        // read.
                        const bool closureElement =
                            (node->dataType() != nullptr &&
                             node->dataType()->code() == TypeCode::Function) ||
                            liftedSelfOf(element) != rt::kInvalidNodeRef;
                        if (closureElement) {
                            copyOf[ref]  = element;
                            valueOf[ref] = element;
                            copied[ref]  = true;
                            ++copiedKinds;
                            return std::nullopt;
                        }
                    }
                }
            }
        }
    }
    // A transform this lift asks for a function value answers its refusal by name in the same
    // record the outer lift answers. Carry it up as this lift's refusal: a fallback to the
    // run-time operator would hand on a value the nested transform refused to build, and the
    // program would print a number its refusal said would not be answered. A nested build that
    // answered nothing without a record (a shape the lift does not have) is still a fallback.
    const auto carryNestedRefusal = [&](const WalkStop &stop) -> bool {
        if (stop.construct.empty() && stop.why.empty() && stop.sentence.empty() &&
            stop.uri.empty()) {
            return false;
        }
        refusal.stop = stop;
        // A nested lift writes its refusal against a code graph (a cut's half, a closure's
        // code) that carries no source place of its own. The place the reader knows is the node
        // that handed the function to the transform (`guard_capture_closure`: the closure inside
        // `grad(...)`), so the refusal takes that place when the nested stop has none -- and only
        // for the stop this lift writes itself (the captured lifted closure), because other
        // carried stops are raised by their own transform and keep their own sentence.
        if (refusal.stop.construct == kLiftedClosureCaptureConstruct) {
            // The closure the caller hands the transform: the operand of the node the transform
            // sits on, followed down through `first_with_as_param` and the transform wrappers to
            // the `Bind` that names its code (`guard_capture_closure`: `f`, closed over `g`).
            const auto closureOperand = [&]() -> gc_node_ref_t {
                const auto operands = function.normInputsOf(ref);
                if (operands.empty()) {
                    return rt::kInvalidNodeRef;
                }
                gc_node_ref_t inner = operands.front();
                for (int depth = 0; depth < 3; ++depth) {
                    const gc_node_ref_t promoted = firstWithAsParamOperandOf(function, inner);
                    if (promoted != rt::kInvalidNodeRef) {
                        inner = promoted;
                        continue;
                    }
                    if (nodeBodyOrNull<rt::GCOperBody>(function, inner) == nullptr) {
                        break;
                    }
                    const rt::GCGraph *const wrapper = calleeGraphOf(
                        function,
                        programOfGraph(),
                        inner,
                        state.program(),
                        &implCalleeAt);
                    if (wrapper == nullptr || !liftLeavesTransformWrapper(*wrapper)) {
                        break;
                    }
                    const auto args = function.normInputsOf(inner);
                    if (args.empty()) {
                        break;
                    }
                    inner = args.front();
                }
                return rt::bindOf(function, inner).has_value() ? inner : rt::kInvalidNodeRef;
            };
            const gc_node_ref_t closure = closureOperand();
            if (refusal.stop.origin == camel::source::kInvalidOriginId) {
                // The reader's place is the closure the caller wrote (the `func` inside
                // `grad(...)`), not the node the transform sits on: when the transform is the
                // library's `grad` body, its nodes carry the library's place (`vjp.cml`), and
                // `first_with_as_param` wraps the closure in a node of its own. The operand's own
                // place, then the node's, are the fallbacks.
                camel::source::origin_id_t origin =
                    closure != rt::kInvalidNodeRef
                        ? static_cast<camel::source::origin_id_t>(function.nodeOrigin(closure))
                        : camel::source::kInvalidOriginId;
                if (origin == camel::source::kInvalidOriginId) {
                    for (const gc_node_ref_t operand : function.normInputsOf(ref)) {
                        if (operand < function.nodeCount()) {
                            const camel::source::origin_id_t at =
                                static_cast<camel::source::origin_id_t>(
                                    function.nodeOrigin(operand));
                            if (at != camel::source::kInvalidOriginId) {
                                origin = at;
                                break;
                            }
                        }
                    }
                }
                if (origin == camel::source::kInvalidOriginId) {
                    origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                }
                if (origin != camel::source::kInvalidOriginId) {
                    refusal.stop.origin = origin;
                }
            }
            // The nested lift refused a capture of a code graph the transform built (a cut's half),
            // whose capture ports carry no source names: its `why` names the capture by its place
            // in the closure (`#0`). The closure's code (the graph the `Bind` names) has the
            // compiler's capture table -- the names the caller wrote, in the order the closure
            // carries them -- so those names replace the places; the `Bind`'s capture nodes are
            // the fallback when the code's table is empty.
            if (closure != rt::kInvalidNodeRef) {
                const auto bound              = rt::bindOf(function, closure);
                const rt::GCGraph *const code = bound.has_value() && state.program() != nullptr
                                                    ? state.program()->graph(bound->target)
                                                    : nullptr;
                std::vector<std::string> names;
                bool named = false;
                if (code != nullptr && !code->captureNames().empty()) {
                    names.reserve(code->captureNames().size());
                    for (const camel::core::SymId name : code->captureNames()) {
                        names.emplace_back(camel::core::symbolText(name));
                    }
                    named = !names.empty();
                    for (const std::string &name : names) {
                        named = named && !name.empty();
                    }
                }
                if (!named && bound.has_value() && !bound->captures.empty()) {
                    names.clear();
                    named = true;
                    for (const gc_node_ref_t capture : bound->captures) {
                        const std::string_view text = function.nodeName(capture);
                        names.emplace_back(text);
                        named = named && !text.empty();
                    }
                }
                if (named) {
                    for (size_t at = 0; at < names.size(); ++at) {
                        const std::string place = std::format("`#{}`", at);
                        for (size_t pos = refusal.stop.why.find(place); pos != std::string::npos;
                             pos        = refusal.stop.why.find(place, pos + 1)) {
                            refusal.stop.why.replace(
                                pos,
                                place.size(),
                                std::format("`{}`", names[at]));
                        }
                    }
                }
            }
        }
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Callee)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
        discardBranches();
        fail(refusal);
        return true;
    };
    // The operators whose lifts read the code of the function they are handed are one table, both
    // directions (`lifted_operator.h`): a node is one of them by the id the operator table gave
    // it, not by URI text, and a node that names no operator carries `kNoOper`, which is in none.
    // Only a primal is lifted here; a lifted operator already in the graph is copied like any
    // other operator. The pairs are lifted apart: the transpose's lift carries the transposed
    // code, the other two lift the code they read.
    const std::optional<camel::transforms::LiftedOperatorPair> liftPair =
        body != nullptr ? camel::transforms::liftPairOfPrimal(body->oper) : std::nullopt;
    if (liftPair.has_value() &&
        liftPair->kind == camel::transforms::LiftedOperatorKind::Transpose) {
        // `transpose(v)` is a function value, and its lift is not the transpose of the
        // lift of `v`: that would ask the transposed function for the values of
        // `v`'s captures, which a transposed signature does not carry. It is the
        // transposed member closed over `v`'s captures, lifted with them moving, and
        // the directions of those captures are the ones `v`'s lift carries
        // (nested-transforms 2.4). The operator reads both from the lifted `v`.
        const std::span<const gc_node_ref_t> operands = function.normInputsOf(ref);
        const rt::GCNode *operandFace =
            operands.size() == 1 && operands.front() < function.nodeCount()
                ? nodeOf(function, operands.front())
                : nullptr;
        if (operandFace != nullptr && copied[operands.front()] &&
            operandFace->dataType() != nullptr &&
            operandFace->dataType()->code() == camel::core::type::TypeCode::Function) {
            const LiftedShape answered = liftedShapeOf(const_cast<Type *>(node->dataType()));
            const gc_node_ref_t liftedOperand =
                liftedValueOf(operands.front(), const_cast<Type *>(operandFace->dataType()));
            if (answered.type != nullptr && !answered.pair &&
                liftedOperand != rt::kInvalidNodeRef) {
                const gc_node_ref_t lifted =
                    transaction.edit().addOperNode(answered.type, nullptr, liftPair->lifted);
                liftedSelves.insert(lifted);
                transaction.edit().setNormInputs(
                    lifted,
                    std::span<const gc_node_ref_t>(&liftedOperand, 1));
                copyOf[ref]  = lifted;
                valueOf[ref] = lifted;
                copied[ref]  = true;
                ++copiedKinds;
                return std::nullopt;
            }
        }
    }
    // `first_with_as_param(v)` and `split_transpose(g)` are function values whose lift is not the
    // operator applied to the lift: both read the code of the function they are handed, and the
    // code of a lifted function is the lifted code. The lift of either is the operator applied to
    // the primal closure the lifted operand was made from, and the lift of that answer closed over
    // the same captures and their directions: the operator reads both from the lifted operand
    // (`jvp_operator.cpp#liftFirstWithAsParamKernel`, `#liftSplitTransposeKernel`), as the
    // transpose's lift does (`nested-transforms` 2.4, 2.5).
    if (body != nullptr && node->dataType() != nullptr &&
        node->dataType()->code() == camel::core::type::TypeCode::Function) {
        // The lifts of `first_with_as_param` and `split_transpose`, from the one table
        // (`lifted_operator.h`); the transpose pair was lifted above.
        const bool liftsCode = liftPair.has_value() &&
                               liftPair->kind != camel::transforms::LiftedOperatorKind::Transpose;
        if (liftsCode) {
            const std::span<const gc_node_ref_t> operands = function.normInputsOf(ref);
            const rt::GCNode *operandFace =
                operands.size() == 1 && operands.front() < function.nodeCount()
                    ? nodeOf(function, operands.front())
                    : nullptr;
            if (operandFace != nullptr && copied[operands.front()] &&
                operandFace->dataType() != nullptr &&
                operandFace->dataType()->code() == camel::core::type::TypeCode::Function) {
                const LiftedShape answered = liftedShapeOf(const_cast<Type *>(node->dataType()));
                // A source operand whose code the lift can read at construction -- a closure the
                // source body made, or a `jvp(g)` of a named function with no captures -- is split
                // and lifted here, and its answer is the BIND of that lifted forward code over the
                // captures and directions the lifted operand carries. Only an operand whose code
                // exists solely at run time is left to the operator kernel.
                if (answered.type != nullptr && !answered.pair &&
                    liftPair->kind == camel::transforms::LiftedOperatorKind::SplitTranspose) {
                    const auto programGraph =
                        [&](rt::GraphId id, const rt::Program *&owner) -> const rt::GCGraph * {
                        const auto inProgram =
                            [&](const rt::Program *program) -> const rt::GCGraph * {
                            if (program == nullptr) {
                                return nullptr;
                            }
                            const rt::GCGraph *code = program->graph(id);
                            return code != nullptr && code->id() == id ? code : nullptr;
                        };
                        if (const rt::GCGraph *code = inProgram(programOfGraph());
                            code != nullptr) {
                            owner = programOfGraph();
                            return code;
                        }
                        if (const rt::GCGraph *code = inProgram(state.program()); code != nullptr) {
                            owner = state.program();
                            return code;
                        }
                        return nullptr;
                    };
                    const auto emitForwardBind = [&](const rt::GCGraph *sourceCode,
                                                     const rt::Program *sourceProgram,
                                                     std::span<const gc_node_ref_t>
                                                         captureNodes) -> bool {
                        if (sourceCode == nullptr || sourceProgram == nullptr) {
                            return false;
                        }
                        const auto sourceCaptures =
                            sourceCode->view().ports(camel::graph::PortGroup::Capture);
                        // The source code is lifted: its closure is `(values, directions)` and is
                        // what a forward split halves. The BIND the lift makes closes the lifted
                        // forward over the same captures and directions.
                        if (sourceCaptures.empty() != captureNodes.empty() ||
                            captureNodes.size() != sourceCaptures.size() ||
                            sourceCaptures.size() % 2 != 0) {
                            return false;
                        }
                        // The lift makes a forward bind of an already-bound lifted code that the
                        // lifted graph (itself cut by the caller's differentiation) executes: this
                        // is the **internal** cut. The forward half closes over the
                        // captures' values alone; the backward half takes the directions as
                        // parameters after the tangents, and the caller's backward half supplies
                        // them. The forward half of the *lift* (the Bind below) still closes over
                        // the whole lifted layout `(values, directions)`, because that is the
                        // layout the lift of a moving closure has.
                        SplitGraph split = buildSplitGraph(
                            context,
                            nullptr,
                            sourceProgram,
                            const_cast<rt::GCGraph *>(sourceCode),
                            os,
                            false);
                        const size_t forwardCaptures = forwardClosureIndexesOf(*sourceCode).size();
                        if (split.forward == nullptr || split.backward == nullptr ||
                            !split.program) {
                            if (carryNestedRefusal(split.stop)) {
                                return false;
                            }
                            return false;
                        }
                        rt::ProgramHold forwardProgram = stageSplitPullback(*context, split);
                        if (!forwardProgram) {
                            return false;
                        }
                        rt::GCGraph *forward = forwardProgram->graph(split.forward->id());
                        if (forward == nullptr) {
                            forward = split.forward;
                        }
                        if (forward == nullptr ||
                            forward->view().ports(camel::graph::PortGroup::Capture).size() !=
                                forwardCaptures) {
                            return false;
                        }
                        const camel::core::type::TupleType *forwardClosure =
                            forward->closureTupleType();
                        if (forwardClosure == nullptr ||
                            forwardClosure->size() != forwardCaptures) {
                            return false;
                        }
                        ::Function *forwardValue = ::Function::create(
                            forward,
                            forwardClosure,
                            mm::autoSpace(),
                            forwardProgram->enclosingTable(forward));
                        // The caller's lifted binding closes the forward over the captures **and
                        // their directions** (`liftedCaptureLayoutOf`), so the forward is lifted
                        // with its captures moving whenever the closure this cut's forward
                        // carries is the values alone -- the internal cut makes
                        // for a callee the caller is being cut against. An external cut's
                        // forward already carries the directions beside the values and is lifted
                        // with its captures standing still (`pairedCaptureDirectionsOf`).
                        const bool movingForward = captureNodes.size() != forwardClosure->size();
                        const JvpGraph liftedForward = liftCreatedFunction(
                            context,
                            forwardValue,
                            os,
                            state.family,
                            movingForward,
                            0,
                            "transforms.jvp.split_forward");
                        if (liftedForward.graph == nullptr &&
                            carryNestedRefusal(liftedForward.stop)) {
                            return false;
                        }
                        if (liftedForward.graph == nullptr ||
                            liftedForward.graph->funcType() == nullptr) {
                            return false;
                        }
                        Type *madeType = answered.type;
                        if (!liftedForward.graph->funcType()->equals(answered.type)) {
                            madeType = const_cast<FunctionType *>(liftedForward.graph->funcType());
                        }
                        session.adopt(*split.program);
                        for (const rt::ProgramHold &nested : split.nestedPrograms) {
                            session.adopt(*nested);
                        }
                        session.adopt(*forwardProgram);
                        session.adopt(*liftedForward.program);
                        // A lift of a closure with moving captures answers a layer whose exit calls
                        // the lifted member through a bind of the captures and their directions.
                        // The BIND this lift writes already closes over that layout, so bind the
                        // member itself and leave no layer for a later cut to read as a call's
                        // answer.
                        const rt::GCGraph *bindTarget = liftedForward.graph;
                        const rt::Program *bindOwner  = liftedForward.program.get();
                        if (const gc_node_ref_t exit = liftedForward.graph->exitNodeRef();
                            exit < liftedForward.graph->nodeCount()) {
                            if (liftedForward.graph->node(exit) != nullptr &&
                                liftedForward.graph->node(exit)->kind == rt::GCNodeKind::Call) {
                                const auto with = liftedForward.graph->withInputsOf(exit);
                                if (!with.empty()) {
                                    if (const auto bound =
                                            rt::bindOf(*liftedForward.graph, with.front());
                                        bound.has_value() && bindOwner != nullptr) {
                                        if (const rt::GCGraph *member =
                                                bindOwner->graph(bound->target);
                                            member != nullptr &&
                                            member->closureNodes().size() == captureNodes.size()) {
                                            bindTarget = member;
                                        }
                                    }
                                }
                            }
                        }
                        const gc_node_ref_t made = transaction.edit().addBindNode(
                            bindTarget->id(),
                            madeType,
                            captureNodes);
                        transaction.edit().addDependency(bindTarget->id());
                        liftedSelves.insert(made);
                        copyOf[ref]  = made;
                        valueOf[ref] = made;
                        copied[ref]  = true;
                        ++copiedKinds;
                        return true;
                    };
                    // The captures the lifted code of a bound function value closes over, as the
                    // lift of that code declares them: each capture's lifted value (`liftedValueOf`
                    // for a function capture) and its direction (`liftedCaptureLayoutOf`). This is
                    // the layout the forward split halves and the BIND the lift writes must close
                    // over, so it is the layout the operand's **code** has. The `with` inputs of
                    // the lifted value are not that layout when the value is a flattened bind
                    // (`liftBind`, `flattenedBindOf`): a capture that is a function value the body
                    // computed is flattened there to the moving slots that closure closes over (the
                    // lifted code of the flatten rebuilds the function value from those slots), and
                    // those slots are fewer and of other types than the captures of the code being
                    // split. Binding the forward over the flattened slots handed it a closure whose
                    // types the forward does not declare (`guard_capture_closure`: floats bound
                    // where the lifted forward's closure holds `(function, ())`).
                    const auto liftedCaptureNodesOf =
                        [&](gc_node_ref_t ref) -> std::vector<gc_node_ref_t> {
                        const auto bound = rt::bindOf(function, ref);
                        if (!bound.has_value() || bound->captures.empty()) {
                            return {};
                        }
                        std::vector<gc_node_ref_t> values;
                        values.reserve(bound->captures.size());
                        for (const gc_node_ref_t member : bound->captures) {
                            if (member >= function.nodeCount() || !copied[member]) {
                                return {};
                            }
                            gc_node_ref_t captured = valueOf[member] != rt::kInvalidNodeRef
                                                         ? valueOf[member]
                                                         : copyOf[member];
                            const rt::GCNode *face = nodeOf(function, member);
                            if (face != nullptr && face->dataType() != nullptr &&
                                face->dataType()->code() == TypeCode::Function) {
                                const gc_node_ref_t lifted =
                                    liftedValueOf(member, const_cast<Type *>(face->dataType()));
                                if (lifted != rt::kInvalidNodeRef) {
                                    captured = lifted;
                                }
                            }
                            values.push_back(captured);
                        }
                        const auto directionOf = [&](size_t at) -> gc_node_ref_t {
                            const gc_node_ref_t member = bound->captures[at];
                            const rt::GCNode *face     = nodeOf(function, member);
                            return captureDirectionOf(
                                member,
                                face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr);
                        };
                        const auto nodes = liftedClosureCaptureNodesOf(values, true, directionOf);
                        return nodes.has_value() ? *nodes : std::vector<gc_node_ref_t>{};
                    };
                    // A transform applied to a function value: the value carrying the transform's
                    // argument, with `first_with_as_param` unwrapped where it wraps the binding.
                    const auto appliedFunctionNode = [&](gc_node_ref_t g) -> gc_node_ref_t {
                        const gc_node_ref_t promoted = firstWithAsParamOperandOf(function, g);
                        return promoted != rt::kInvalidNodeRef ? promoted : g;
                    };
                    const auto appliedFunctionBinding =
                        [&](gc_node_ref_t g) -> std::optional<rt::BindPayload> {
                        return rt::bindOf(function, appliedFunctionNode(g));
                    };
                    // The forward split reads lifted code. A source closure's code is lifted here
                    // over its moving captures first; code that already is lifted (a `BIND` over
                    // captures and directions) is split as it stands. In both cases the BIND the
                    // lift makes closes the lifted forward over the operand's captures and
                    // directions.
                    const auto liftAndBindSource =
                        [&](const rt::GCGraph *gCode,
                            const rt::Program *gOwner,
                            const std::vector<gc_node_ref_t> &captureNodes) -> bool {
                        if (gCode == nullptr || gOwner == nullptr) {
                            return false;
                        }
                        const auto gCaptures =
                            gCode->view().ports(camel::graph::PortGroup::Capture);
                        if (captureNodes.empty()) {
                            return gCaptures.empty() &&
                                   emitForwardBind(gCode, gOwner, std::span<const gc_node_ref_t>{});
                        }
                        if (captureNodes.size() == gCaptures.size()) {
                            return emitForwardBind(gCode, gOwner, captureNodes);
                        }
                        if (gCaptures.empty() || captureNodes.size() != gCaptures.size() * 2 ||
                            gCode->closureTupleType() == nullptr) {
                            return false;
                        }
                        ::Function *gValue = ::Function::create(
                            const_cast<rt::GCGraph *>(gCode),
                            gCode->closureTupleType(),
                            mm::autoSpace(),
                            gOwner->enclosingTable(gCode));
                        const JvpGraph sourceLift = liftCreatedFunction(
                            context,
                            gValue,
                            os,
                            state.family,
                            true,
                            0,
                            "transforms.jvp.split_source_closure");
                        if (sourceLift.graph == nullptr && carryNestedRefusal(sourceLift.stop)) {
                            return false;
                        }
                        if (sourceLift.graph == nullptr) {
                            return false;
                        }
                        return emitForwardBind(
                            sourceLift.graph,
                            sourceLift.program.get(),
                            captureNodes);
                    };
                    // The source chain `jvp(first_with_as_param(g))`: the parameter promotion is a
                    // run-time operator whose code the lift reads; make the promoted code here,
                    // lift it with the captures moving, and split that lifted code's forward half
                    // so the BIND closes over `(captures, directions)`.
                    const auto splitFirstWithAsParamLift =
                        [&](const rt::GCGraph *gCode,
                            const rt::Program *gOwner,
                            const std::vector<gc_node_ref_t> &captureNodes) -> bool {
                        if (gCode == nullptr || gOwner == nullptr) {
                            return false;
                        }
                        const auto gCaptures =
                            gCode->view().ports(camel::graph::PortGroup::Capture);
                        const camel::core::type::TupleType *closureType = gCode->closureTupleType();
                        if (gCaptures.empty() || captureNodes.size() != gCaptures.size() * 2 ||
                            closureType == nullptr || closureType->size() != gCaptures.size()) {
                            return false;
                        }
                        const operator_t primal =
                            firstWithAsParamOperatorKernels().at("first_with_as_param");
                        ::Function *original = ::Function::create(
                            const_cast<rt::GCGraph *>(gCode),
                            closureType,
                            mm::autoSpace(),
                            gOwner->enclosingTable(gCode));
                        for (size_t i = 0; i < gCaptures.size(); ++i) {
                            original->tuple()->set<slot_t>(i, 0, closureType);
                        }
                        ::Function *applied = heldFunction(
                            original,
                            "transforms.jvp.split_first_with_as_param",
                            [&](::Function *held) {
                                SplitOneOperandView view(
                                    camel::core::rtdata::toSlot<::Function *>(held),
                                    held->graph()->funcType());
                                return camel::core::rtdata::fromSlot<::Function *>(
                                    primal(view, view, *context));
                            });
                        if (applied == nullptr || applied->graph() == nullptr) {
                            return false;
                        }
                        const JvpGraph lifted = liftCreatedFunction(
                            context,
                            applied,
                            os,
                            state.family,
                            true,
                            0,
                            "transforms.jvp.split_first_with_as_param");
                        if (lifted.graph == nullptr && carryNestedRefusal(lifted.stop)) {
                            return false;
                        }
                        if (lifted.graph == nullptr) {
                            return false;
                        }
                        return emitForwardBind(lifted.graph, lifted.program.get(), captureNodes);
                    };
                    bool emitted = false;
                    // A nested build that refused by name (`carryNestedRefusal`) recorded its stop
                    // on this lift. That stop ends the lift: the walk must not fall through to
                    // another emission or to the run-time operator, which would answer the value
                    // the refusal said it does not answer (`guard_capture_closure`: the lift
                    // refused the captured lifted closure and the operator left in place crashed at
                    // run time). A nested build that answered nothing without a record is still a
                    // fallback, as before.
                    const auto refusedNested = [&]() {
                        return !refusal.stop.construct.empty() || !refusal.stop.why.empty() ||
                               !refusal.stop.sentence.empty() || !refusal.stop.uri.empty();
                    };
                    if (operandFace->kind == rt::GCNodeKind::Bind) {
                        if (const auto bound = rt::bindOf(function, operands.front()); bound) {
                            const rt::Program *owner = nullptr;
                            if (const rt::GCGraph *code = programGraph(bound->target, owner)) {
                                const std::vector<gc_node_ref_t> captureNodes =
                                    bound->captures.empty()
                                        ? std::vector<gc_node_ref_t>{}
                                        : liftedCaptureNodesOf(operands.front());
                                emitted = liftAndBindSource(code, owner, captureNodes);
                                if (!emitted && refusedNested()) {
                                    return std::optional<bool>(fail(refusal));
                                }
                            }
                        }
                    } else if (operandFace->kind == rt::GCNodeKind::Oper) {
                        const auto *sourceBody =
                            function.nodeBodyAs<rt::GCOperBody>(operands.front());
                        if (sourceBody != nullptr && sourceBody->uri() == "transforms:jvp") {
                            const auto args = function.normInputsOf(operands.front());
                            if (args.size() == 1) {
                                if (const auto gBound = appliedFunctionBinding(args.front());
                                    gBound) {
                                    const rt::Program *gOwner = nullptr;
                                    if (const rt::GCGraph *gCode =
                                            programGraph(gBound->target, gOwner)) {
                                        if (gBound->captures.empty()) {
                                            if (gCode->view()
                                                    .ports(camel::graph::PortGroup::Capture)
                                                    .empty()) {
                                                auto *empty = camel::core::type::TupleType::create(
                                                    std::vector<camel::core::type::Type *>{});
                                                ::Function *gValue = ::Function::create(
                                                    const_cast<rt::GCGraph *>(gCode),
                                                    empty,
                                                    mm::autoSpace(),
                                                    gOwner->enclosingTable(gCode));
                                                const JvpGraph sourceLift = liftCreatedFunction(
                                                    context,
                                                    gValue,
                                                    os,
                                                    state.family,
                                                    false,
                                                    0,
                                                    "transforms.jvp.split_source");
                                                if (sourceLift.graph == nullptr &&
                                                    carryNestedRefusal(sourceLift.stop)) {
                                                    return false;
                                                }
                                                if (sourceLift.graph != nullptr) {
                                                    emitted = emitForwardBind(
                                                        sourceLift.graph,
                                                        sourceLift.program.get(),
                                                        std::span<const gc_node_ref_t>{});
                                                    if (!emitted && refusedNested()) {
                                                        return std::optional<bool>(fail(refusal));
                                                    }
                                                }
                                            }
                                        } else {
                                            const std::vector<gc_node_ref_t> captureNodes =
                                                liftedCaptureNodesOf(
                                                    appliedFunctionNode(args.front()));
                                            emitted =
                                                liftAndBindSource(gCode, gOwner, captureNodes);
                                            if (!emitted && refusedNested()) {
                                                return std::optional<bool>(fail(refusal));
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    } else if (operandFace->kind == rt::GCNodeKind::Func) {
                        // `jvp(g)` is a call of the transform's wrapper node, whose body is the
                        // wrapper reading g at run time. Its answer is the lifted g; when the
                        // argument is a known function value, that lift is built here and its
                        // forward split is what the BIND closes over. The wrapper itself is not
                        // evaluated.
                        const rt::GCGraph *const calledCode = calleeGraphOf(
                            function,
                            programOfGraph(),
                            operands.front(),
                            state.program(),
                            &implCalleeAt);
                        if (calledCode != nullptr && liftLeavesTransformWrapper(*calledCode)) {
                            const auto args = function.normInputsOf(operands.front());
                            // The wrapper takes the function and its closure tuple as two normal
                            // arguments (`(F, ()) => ...`); the function is the first one. A
                            // pattern that demanded exactly one argument left every such call to
                            // the run-time `lift_split_transpose` operator, though the closure
                            // argument is known here (its Bind names its code and closes over
                            // nothing) and the lift can make the BIND itself.
                            if (!args.empty()) {
                                const ::Function *g = knownFunctionValueInGraph(
                                    function,
                                    closureSlots,
                                    closureTypes,
                                    args.front());
                                if (g != nullptr && g->graph() != nullptr) {
                                    // A known closure carries its captured values. A closure-bound
                                    // graph writes those values as constants and erases the capture
                                    // ports, so the lift of the code has no captures to bind and
                                    // its forward split is the BIND's target. The value's own graph
                                    // and its callers stay as they are.
                                    JvpGraph sourceLift;
                                    if (g->tuple() != nullptr && g->tuple()->size() > 0) {
                                        camel::runtime::RuntimeGraphDraftSession sourceSession(
                                            context,
                                            *g);
                                        camel::runtime::RuntimeGraphDraftSession::RootScope
                                            sourceRoots(sourceSession);
                                        camel::runtime::GCGraph *const bound =
                                            camel::runtime::specializeClosureBoundGraphInDraft(
                                                sourceSession,
                                                g,
                                                sourceSession.nextSpecializationNonce());
                                        if (bound != nullptr) {
                                            if (bound != g->graph()) {
                                                sourceSession.noteMadeGraph(bound);
                                            }
                                            const camel::runtime::Program *const program =
                                                sourceSession.commit();
                                            if (program != nullptr) {
                                                const auto committed =
                                                    sourceSession.committedGraphs().find(bound);
                                                camel::runtime::GCGraph *const graph =
                                                    committed !=
                                                            sourceSession.committedGraphs().end()
                                                        ? committed->second
                                                        : program->graph(bound->id());
                                                if (graph != nullptr) {
                                                    auto *empty =
                                                        camel::core::type::TupleType::create(
                                                            std::vector<
                                                                camel::core::type::Type *>{});
                                                    ::Function *const value = ::Function::create(
                                                        graph,
                                                        empty,
                                                        mm::autoSpace(),
                                                        camel::runtime::holderTableOf(
                                                            *program,
                                                            graph));
                                                    sourceLift = liftCreatedFunction(
                                                        context,
                                                        value,
                                                        os,
                                                        state.family,
                                                        false,
                                                        0,
                                                        "transforms.jvp.known_closure");
                                                }
                                            }
                                        }
                                    } else {
                                        sourceLift =
                                            buildJvpGraph(context, g, os, state.family, false, 0);
                                    }
                                    if (sourceLift.graph == nullptr &&
                                        carryNestedRefusal(sourceLift.stop)) {
                                        return std::optional<bool>(false);
                                    }
                                    if (sourceLift.graph != nullptr) {
                                        emitted = emitForwardBind(
                                            sourceLift.graph,
                                            sourceLift.program.get(),
                                            std::span<const gc_node_ref_t>{});
                                        if (!emitted && refusedNested()) {
                                            return std::optional<bool>(fail(refusal));
                                        }
                                    }
                                }
                                if (!emitted) {
                                    // A lambda the body binds, closing over no value: the bind's
                                    // target graph is its code, and a Function value over it is the
                                    // value the call hands on.
                                    if (const auto gBound = appliedFunctionBinding(args.front());
                                        gBound && gBound->captures.empty()) {
                                        const rt::Program *gOwner = nullptr;
                                        if (const rt::GCGraph *gCode =
                                                programGraph(gBound->target, gOwner)) {
                                            if (gCode->view()
                                                    .ports(camel::graph::PortGroup::Capture)
                                                    .empty()) {
                                                auto *empty = camel::core::type::TupleType::create(
                                                    std::vector<camel::core::type::Type *>{});
                                                ::Function *gValue = ::Function::create(
                                                    const_cast<rt::GCGraph *>(gCode),
                                                    empty,
                                                    mm::autoSpace(),
                                                    gOwner->enclosingTable(gCode));
                                                const JvpGraph sourceLift = liftCreatedFunction(
                                                    context,
                                                    gValue,
                                                    os,
                                                    state.family,
                                                    false,
                                                    0,
                                                    "transforms.jvp.split_jsource");
                                                if (sourceLift.graph == nullptr &&
                                                    carryNestedRefusal(sourceLift.stop)) {
                                                    return std::optional<bool>(false);
                                                }
                                                if (sourceLift.graph != nullptr) {
                                                    emitted = emitForwardBind(
                                                        sourceLift.graph,
                                                        sourceLift.program.get(),
                                                        std::span<const gc_node_ref_t>{});
                                                    if (!emitted && refusedNested()) {
                                                        return std::optional<bool>(fail(refusal));
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                                if (!emitted) {
                                    // A function value the body binds over moving captures (through
                                    // `first_with_as_param` or as it stands): the forward split of
                                    // its code is lifted with those captures moving, and the BIND
                                    // closes over the lifted binding's `(captures, directions)`.
                                    // Binding the forward over the captures alone would leave the
                                    // directions out and the cut would see only the zero it can
                                    // write, not the values flowing through the closure.
                                    if (const auto gBound = appliedFunctionBinding(args.front());
                                        gBound && !gBound->captures.empty()) {
                                        const rt::Program *gOwner = nullptr;
                                        if (const rt::GCGraph *gCode =
                                                programGraph(gBound->target, gOwner)) {
                                            const std::vector<gc_node_ref_t> captureNodes =
                                                liftedCaptureNodesOf(
                                                    appliedFunctionNode(args.front()));
                                            const bool firstAsParam =
                                                firstWithAsParamOperandOf(function, args.front()) !=
                                                rt::kInvalidNodeRef;
                                            emitted = firstAsParam ? splitFirstWithAsParamLift(
                                                                         gCode,
                                                                         gOwner,
                                                                         captureNodes)
                                                                   : liftAndBindSource(
                                                                         gCode,
                                                                         gOwner,
                                                                         captureNodes);
                                            if (!emitted && refusedNested()) {
                                                return std::optional<bool>(fail(refusal));
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        if (emitted) {
                            return std::nullopt;
                        }
                        if (calledCode == nullptr || !liftLeavesTransformWrapper(*calledCode)) {
                            const rt::GCGraph *code = calleeGraphOf(
                                function,
                                programOfGraph(),
                                operands.front(),
                                state.program(),
                                &implCalleeAt);
                            const rt::Program *owner = nullptr;
                            if (code != nullptr) {
                                const auto hasCode = [&](const rt::Program *program) -> bool {
                                    return program != nullptr && program->graph(code->id()) == code;
                                };
                                if (hasCode(programOfGraph())) {
                                    owner = programOfGraph();
                                } else if (hasCode(state.program())) {
                                    owner = state.program();
                                }
                            } else if (
                                const camel::core::SymId name =
                                    function.calleeNameOf(operands.front());
                                name != camel::core::kEmptySym) {
                                for (const rt::Program *program :
                                     {programOfGraph(), state.program()}) {
                                    if (program == nullptr) {
                                        continue;
                                    }
                                    if (const rt::GCGraph *named =
                                            program->calleeOfName(program->rootTable(), name);
                                        named != nullptr) {
                                        code  = named;
                                        owner = program;
                                        break;
                                    }
                                }
                            }
                            if (code != nullptr && owner != nullptr) {
                                emitted =
                                    emitForwardBind(code, owner, std::span<const gc_node_ref_t>{});
                                if (!emitted && refusedNested()) {
                                    return std::optional<bool>(fail(refusal));
                                }
                            }
                        }
                    }
                    if (emitted) {
                        return std::nullopt;
                    }
                }
                // A `split_transpose` whose function value has no code the lift can read is a
                // function chosen at run time (a branch, an array index or a field). The run-time
                // operator answers a lifted function whose split the cut cannot recover and the
                // program then reads 0.0 for a derivative that has a value. Refuse the function
                // member by name instead: the lift can only lift code it can read.
                // A closure the body made over captures that move has a code the lift can name:
                // the operand's function is that closure, through `first_with_as_param` or as it
                // stands, and its `Bind` names the code graph. The run-time operator reads that
                // code from the closure the value carries, so the lift leaves the operator to it.
                const bool closureOperand = [&]() {
                    if (operandFace->kind != rt::GCNodeKind::Func) {
                        return false;
                    }
                    const rt::GCGraph *const wrapper = calleeGraphOf(
                        function,
                        programOfGraph(),
                        operands.front(),
                        state.program(),
                        &implCalleeAt);
                    if (wrapper == nullptr || !liftLeavesTransformWrapper(*wrapper)) {
                        return false;
                    }
                    const auto args = function.normInputsOf(operands.front());
                    if (args.empty()) {
                        return false;
                    }
                    gc_node_ref_t g = args.front();
                    if (const gc_node_ref_t promoted = firstWithAsParamOperandOf(function, g);
                        promoted != rt::kInvalidNodeRef) {
                        g = promoted;
                    }
                    const auto bound = rt::bindOf(function, g);
                    return bound.has_value() && !bound->captures.empty();
                }();
                if (!closureOperand && liftPair.has_value() &&
                    liftPair->kind == camel::transforms::LiftedOperatorKind::SplitTranspose &&
                    answered.type != nullptr && !answered.pair) {
                    refusal.stop.construct =
                        "a call through a function value whose code is chosen at run time";
                    refusal.stop.why =
                        "the lift of `transforms:lift_split_transpose` needs the code of the "
                        "function it is handed, and no edge makes that code known here (the "
                        "function value is chosen at run time, as a branch, an array index or a "
                        "field): the cut cannot recover the function the member stands for. It "
                        "refuses this member by name rather than leave it to the run-time "
                        "operator, which answers a lifted function whose derivative reads 0.0.";
                    return std::optional<bool>(fail(refusal));
                }
                const gc_node_ref_t liftedOperand =
                    liftedValueOf(operands.front(), const_cast<Type *>(operandFace->dataType()));
                if (answered.type != nullptr && !answered.pair &&
                    liftedOperand != rt::kInvalidNodeRef) {
                    const gc_node_ref_t lifted =
                        transaction.edit().addOperNode(answered.type, nullptr, liftPair->lifted);
                    liftedSelves.insert(lifted);
                    transaction.edit().setNormInputs(
                        lifted,
                        std::span<const gc_node_ref_t>(&liftedOperand, 1));
                    copyOf[ref]  = lifted;
                    valueOf[ref] = lifted;
                    copied[ref]  = true;
                    ++copiedKinds;
                    return std::nullopt;
                }
            }
        }
    }
    // An operator that answers a function value is carried as the lift of the function it answers
    // when a forward rule reads the value and answers its transform: `transforms:reinterp` with a
    // forward rule set applied to a lifted value is that value's next lift (`jvpKernel`, the
    // `jvp∘jvp` reading), so the copy is typed by the same law as every other answer
    // (`liftedShapeOf`) and recorded as the value's lifted self: a call through it is a call of
    // the lifted closure, not of the function the source named.
    //
    // The generic index read is the exception. An array's slots stay the source-shaped elements
    // (`liftFill`; the recorded write/read shortcut covers only a constant index into a fill the
    // body wrote, and a dynamic index or an unrecorded write takes no shortcut), so a generic
    // `index_arr` answers the source closure, not its lifted self. Typing it at the lifted
    // signature and handing it the lifted arguments is the `Runtime indirect call norm-arity
    // mismatch` that makes the call fail. Keep the
    // answer at the source type and leave `valueOf` empty; a caller or a fill lifts it where it is
    // used (`liftedValueOf` writes the run-time `jvp(v)`, as it does for a parameter).
    const bool answersFunction = node->dataType() != nullptr &&
                                 node->dataType()->code() == camel::core::type::TypeCode::Function;
    const LiftedShape functionAnswer =
        answersFunction ? liftedShapeOf(const_cast<Type *>(node->dataType())) : LiftedShape{};
    const bool sourceArrayAnswer = answersFunction && body->uri() == camel::core::uri::IndexArr;
    const bool liftedFunctionAnswer =
        answersFunction && functionAnswer.type != nullptr && !sourceArrayAnswer;
    const gc_node_ref_t made = transaction.edit().addOperNode(
        liftedFunctionAnswer ? functionAnswer.type : node->dataType(),
        nullptr,
        body->uri());
    if (liftedFunctionAnswer) {
        // The operator answers a function value: the copy is that function's lifted self, made by
        // this lift (the answer `jvp(v)` of the lifted body is the lift of `v`).
        liftedSelves.insert(made);
    }
    std::vector<gc_node_ref_t> originals;
    std::vector<gc_node_ref_t> inputs;
    for (gc_node_ref_t input : function.normInputsOf(ref)) {
        // A primitive whose input was not copied cannot be reproduced: the copy would
        // name a node that is not there, and the transform would answer with a graph
        // that computes something else. The build says so and gives nothing.
        if (input >= function.nodeCount() || !copied[input]) {
            complete = false;
            break;
        }
        originals.push_back(input);
        inputs.push_back(valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
    }
    // Where the data inputs end: everything appended past this is a `<>` argument, a
    // static slot of the operator rather than a value the node passes as data. The list
    // stays one list in port order; this number is what tells the two roles apart when
    // a rule's parameters are lined up with it (`portsTakeOperands`).
    const size_t dataOperandCount = originals.size();
    copyOf[ref]                   = made;
    copied[ref]                   = true;
    ++copiedKinds;
    if (!complete) {
        return std::nullopt;
    }
    // A struct fill carries the member's lifted self in the field, and a recorded write stores
    // the same lifted self (`liftFill`, `recordWrittenAggregate`). A `set_field`
    // whose base is not a fill the body wrote has no record, so the generic copy itself stores the
    // lifted member; a reader of that written node then sees a closure the lifted call can fill.
    // An array's slots stay the source-shaped elements, so `set_index` keeps the written value as
    // it is and the index read lifts it where it is read (`sourceArrayAnswer` above).
    if (body->oper == camel::core::oper::SetField && originals.size() >= 3 && inputs.size() >= 3 &&
        originals[2] < function.nodeCount()) {
        const rt::GCNode *const written = nodeOf(function, originals[2]);
        Type *const writtenType =
            written != nullptr ? const_cast<Type *>(written->dataType()) : nullptr;
        if (writtenType != nullptr &&
            writtenType->code() == camel::core::type::TypeCode::Function) {
            const gc_node_ref_t lifted = liftedValueOf(originals[2], writtenType);
            if (lifted != rt::kInvalidNodeRef) {
                inputs[2] = lifted;
            }
        }
    }
    if (!inputs.empty()) {
        transaction.edit().setNormInputs(made, inputs);
    }
    // The operator's `<>` arguments are ports of the same node, in the same order and
    // after the normal ones (`OpDef::params` written `withAfterNorm`; `dataPortsOf` and
    // `portRoleOf` in camel/runtime/transaction.edit().h are that one list). A rule's parameters
    // follow the port order too -- `modules/transforms/vmap.cpp` states the protocol
    // where it builds a call, "a `with` argument is a rule's argument too" -- so a copy
    // that dropped them would be a *different operator*: `softmax<1>(x)` copied without
    // its axis is `softmax(x)`, which reads the last axis, and `mean<0, true>(x)`
    // copied without its two is a mean with the default axis and no kept dimension.
    // That is a wrong number, not a missing one, so they are copied and attached as the
    // normal ones are. They are appended to `originals`/`inputs` so that everything
    // below -- the cotangents the rule is handed, the types it is asked about, and the
    // values it reads -- sees one port list in port order.
    std::vector<gc_node_ref_t> contextInputs;
    for (gc_node_ref_t input : function.withInputsOf(ref)) {
        if (input >= function.nodeCount() || !copied[input]) {
            complete = false;
            break;
        }
        originals.push_back(input);
        contextInputs.push_back(
            valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
        inputs.push_back(contextInputs.back());
    }
    if (!complete) {
        return std::nullopt;
    }
    if (!contextInputs.empty()) {
        transaction.edit().setWithInputs(made, contextInputs);
    }
    // The `sync` block's chain, copied edge for edge: a statement is executed because
    // it sits on that chain, and an effect whose result nobody reads is dropped at run
    // time without it.
    {
        std::vector<gc_node_ref_t> waits;
        for (const camel::graph::NodeRef edge :
             function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            if (edge < function.nodeCount() && copied[edge]) {
                waits.push_back(copyOf[edge]);
            }
        }
        if (!waits.empty()) {
            transaction.edit().setSyncInputs(made, waits);
        }
        const camel::graph::NodeRef chainPrev = function.view().chainPrevOf(ref);
        if (chainPrev != camel::graph::kNoNode && chainPrev < function.nodeCount() &&
            copied[chainPrev]) {
            transaction.edit().setChainPrev(made, copyOf[chainPrev]);
        }
    }
    if (!camel::core::tangentSpaceOf(node->dataType()).hasSpace() &&
        holdsADifferentiable(node->dataType())) {
        bool anyMoves = false;
        for (gc_node_ref_t original : originals) {
            anyMoves = anyMoves || (original < function.nodeCount() && mayMove[original]);
        }
        if (anyMoves) {
            refusal.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
            refusal.stop.construct = "an operator whose answer holds a value that moves";
            refusal.stop.why       = std::format(
                "`{}` answers a value of type {} that holds a differentiable value inside "
                "a type with no tangent space of its own, so the direction would be "
                "dropped without a word",
                std::string(body->uri()),
                node->dataType()->toString());
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            discardBranches();
            return std::optional<bool>(fail(refusal));
        }
    }
    if (!camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
        // A discrete value -- a comparison's `bool`, a count's `int` -- has no tangent:
        // it is copied so the nodes that read it have their operand, and no rule is
        // asked to produce a derivative for it (design principles 12.1: a discrete
        // value's derivative is zero by definition, and a zero nobody reads is not
        // worth a node). Whether a value has a tangent at all is `tangentSpaceOf`'s
        // answer, not a comparison with `float`: an array of floats is its own tangent
        // space, and it is walked like a float -- by the rule filed under its operator.
        if (liftedFunctionAnswer) {
            valueOf[ref] = made;
        }
        recordWrittenAggregate(ref, *body, originals, inputs);
        return std::nullopt;
    }
    const std::string_view uri = body->uri();
    // An operator with an external effect and no forward law (a print, the clock, the profiler) is
    // executed as written, and its derivative is zero: asking the rule table where there is no law
    // for it would ask the lift to differentiate a write to the outside world, and the honest
    // answer -- "there is no such rule" -- would stop a program whose effect the lift has no
    // business touching. The copy keeps the operator and its inputs, so the effect runs the same
    // number of times it ran before. The record's answer is read here (`Effectful` reaches outside
    // the program, and a clause nobody stated is read the same way).
    //
    // A law changes the question. When the family holds a forward law for the operator and its
    // operand count, the law is the operator's own statement of its tangent, and the lift must ask
    // it: `debug::print` is the first, an observed write that gives its operand back and whose laws
    // say the derivative is the identity (`lib/rulesets/jvp.cml#jvp_print`). Its forward copy
    // still runs in the value half, while the law supplies the direction. An effectful operator
    // with no law still takes the zero below; an effectful operator with a law whose law does not
    // fit the node is refused by the rule path, not silently given a derivative of zero.
    const camel::core::sem::Effect effect = camel::core::OperatorTable::instance().effectOf(uri);
    // What the record states decides, and nothing else: an operator whose effect reaches outside
    // the program and declares no forward law has no derivative, whatever its operands do. Its copy
    // is the statement itself, it runs once, in the forward half -- the half that holds the values,
    // which is what `inputs` above already reads (`valueOf`, never the pair) -- and no direction is
    // produced for it. A derivative must not depend on whether a program printed something: the
    // same body with and without the print has to answer the same numbers, which is why the
    // operand moving is not a reason to refuse.
    //
    // The two readings that stay conservative are the ones where the record does not say the
    // operator reaches outside: a clause nobody stated, and one that calls a function it is handed.
    // There a value with a direction and a result with a space is differentiated by its rule or
    // refused by name, because a zero would be a derivative nobody computed (`:mark/reduce_arr`
    // answered zeros that way).
    const bool hasForwardLaw  = effect == camel::core::sem::Effect::Effectful &&
                                !state.family.rulesOf(std::string(uri), dataOperandCount).empty();
    bool readsAMovingValue    = false;
    bool callsAHandedFunction = false;
    for (const gc_node_ref_t original : originals) {
        const rt::GCNode *operand = nodeOf(function, original);
        callsAHandedFunction =
            callsAHandedFunction ||
            (operand != nullptr && operand->dataType() != nullptr &&
             operand->dataType()->code() == camel::core::type::TypeCode::Function);
    }
    if (effect == camel::core::sem::Effect::Undeclared || callsAHandedFunction) {
        for (const gc_node_ref_t original : originals) {
            const gc_node_ref_t direction =
                original < tangentOf.size() ? tangentOf[original] : rt::kInvalidNodeRef;
            readsAMovingValue =
                readsAMovingValue ||
                (direction != rt::kInvalidNodeRef &&
                 !isStructuralZeroTangent(transaction.edit().view(), zeroMade, direction));
        }
        readsAMovingValue =
            readsAMovingValue && camel::core::tangentSpaceOf(node->dataType()).hasSpace();
    }
    if ((effect == camel::core::sem::Effect::Effectful && !callsAHandedFunction &&
         !hasForwardLaw) ||
        (effect == camel::core::sem::Effect::Undeclared && !readsAMovingValue)) {
        if (pairOf(node->dataType()) != nullptr) {
            tangentOf[ref] = zeroConstantFor(node->dataType());
        }
        return std::nullopt;
    }
    std::vector<gc_node_ref_t> tangents;
    for (gc_node_ref_t original : originals) {
        // An operand with no tangent space -- the `i` of `xs[i]`, a branch's condition
        // -- contributes no slot: the rule is handed the tangents of the operands that
        // have one, in their own order (design principles 12.1, and the same "no slot"
        // the `Tangent<bool> = ()` reading uses -- a slot that does not exist, not a
        // zero that does).
        const rt::GCNode *input = nodeOf(function, original);
        if (input != nullptr && !camel::core::tangentSpaceOf(input->dataType()).hasSpace()) {
            continue;
        }
        if (tangentOf[original] == rt::kInvalidNodeRef) {
            complete = false;
            break;
        }
        tangents.push_back(tangentOf[original]);
    }
    if (!complete) {
        return std::nullopt;
    }
    // An operator none of whose operands has a tangent space -- a `zeros` of a shape
    // list, a shape query, a constructor of numbers -- cannot move with a parameter:
    // nothing it reads has a direction, so the tangent of its answer is the zero of the
    // answer's own space, the same reading a call of no differentiable parameter gets
    // (the `Func` case above). No rule is asked, because there is none to write: the
    // zero is a fact about the operands' types and not a law of the operator.
    if (tangents.empty() && camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
        const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
        tangentOf[ref] = constantZero != rt::kInvalidNodeRef
                             ? constantZero
                             : zeroOfValueAtRunTime(copyOf[ref], node->dataType());
        if (tangentOf[ref] != rt::kInvalidNodeRef) {
            return std::nullopt;
        }
    }
    // A conversion between element types of a value that has a tangent space is linear: the tangent
    // of `xs as f32[]` is the same conversion of the tangent, into the tangent space of the answer.
    // The operator is the table's constructed `cast` -- one operator for every pair of types, so a
    // rule has no spelling to be filed under -- and it is named here by the id the table gave it,
    // not by URI text (`constructedOperators().cast`, camel/core/operator_table.h).
    const camel::core::OperId castOper = camel::core::constructedOperators().cast;
    if (body->oper == castOper && tangents.size() == 1) {
        const camel::core::TangentSpaceAnswer answer =
            camel::core::tangentSpaceOf(node->dataType());
        if (answer.hasSpace() && answer.space != nullptr) {
            const gc_node_ref_t converted =
                transaction.edit().addOperNode(answer.space, nullptr, castOper);
            transaction.edit().setNormInputs(
                converted,
                std::span<const gc_node_ref_t>(&tangents.front(), 1));
            tangentOf[ref] = converted;
            return std::nullopt;
        }
    }
    std::string ruleName;
    std::string ruleWhy;
    // The tangents whose zero is a fact about this graph rather than a number a program
    // produced: the ones `zeroConstantFor` wrote for a value that cannot move, and a
    // constant zero a law of its own wrote. The rule's right side is expanded with them
    // named, so the term one of them multiplies is omitted instead of computed
    // (`rule_expand.cpp#expandRuleRightSide`).
    std::unordered_set<gc_node_ref_t> structurallyZero;
    for (const gc_node_ref_t tangent : tangents) {
        if (isStructuralZeroTangent(transaction.edit().view(), zeroMade, tangent)) {
            structurallyZero.insert(tangent);
        }
    }
    std::vector<std::string> omitted;
    // The types the operator's ports have, in the order the rule is handed them: what a
    // candidate's ports have to match before anything is built. The list is the node's
    // ports -- the data inputs, then the `<>` ones -- and `dataOperandCount` is kept so
    // that the comparison can tell a value the node passes from a slot its own left
    // side writes. The rule is asked for at the *element* type of the operand
    // (`rule_types.h`), and that answer is about the element, not about the shape:
    // `:op/at od` takes a `float[]` and the scalar law `jvp_dtod` is an instance at
    // `float`, so a candidate whose ports say `float` may be offered operands that are
    // `float[]`.
    std::vector<camel::core::type::Type *> operandTypes;
    for (gc_node_ref_t original : originals) {
        const rt::GCNode *input = nodeOf(function, original);
        operandTypes.push_back(input != nullptr ? input->dataType() : nullptr);
    }
    // The rule is generic in the element of the operand it was matched on: `+` over
    // `f32` is a rule at `f32`, and `sum_axis` over a `float[]` is one at `float`
    // (the array's rows are the batch, not the type of the rule). `rule_types.h` is
    // that answer, and it is the same one `vmap` asks for.
    Type *ruleElementType = camel::transforms::rules::ruleElementTypeOf(
        camel::transforms::rules::firstOperandTypeOf(function.view(), ref));
    // The configuration the node carries, port for port, so a law that wrote a `<>`
    // value of its own is checked against it (`rule_expand.h#chooseRuleAmong`): a port
    // the node passes a value to is `nullopt`, and a port its `<>` configuration fills
    // is the value in this graph's static area. Without this a law written for
    // `reshape<[2, 2]>` answers a `reshape<[8, 2, 8]>` node and its right side writes
    // `[2, 2]` into the tangent, as `probes/06_layout.cml` does.
    std::vector<std::optional<slot_t>> portValues;
    {
        const std::span<const slot_t> staticSlots = function.staticSlots();
        portValues.reserve(operandTypes.size());
        for (const gc_node_ref_t original : originals) {
            const rt::GCNode *originalNode = nodeOf(function, original);
            const camel::runtime::gc_slot_idx_t index =
                originalNode != nullptr ? originalNode->dataIndex : 0;
            if (index < 0) {
                const auto slot = static_cast<size_t>(-index);
                portValues.push_back(
                    slot < staticSlots.size() ? std::optional<slot_t>{staticSlots[slot]}
                                              : std::optional<slot_t>{});
            } else {
                portValues.push_back(std::nullopt);
            }
        }
    }
    // A step every tangent of which is structurally zero has nothing to ask a law for: a derivative
    // is linear, so the answer is the zero of the answer's own space, and asking would write the
    // reading of a rule handed zeros (`REINTERP jvp rule=… omit=structurally-zero-tangent`, which
    // names the term the expansion did *not* copy, not a derivative). The write is the same pair
    // the fallback below makes -- `zeroConstantFor`, a constant of the tangent space known before
    // anything runs, and the run-time zero for a type whose zero is an operator -- so which path
    // answered cannot be told from the value; what differs is that no law was consulted.
    {
        // The shared shape asks whether any operand carries a direction. The operands here are the
        // tangents this lift has already written, so a direction is a tangent outside the zeros it
        // made -- finer than "the operand is a literal", because a value the walk proved cannot
        // move has a zero too, and the answer is the same: nothing to ask.
        const bool nothingMoves =
            !tangents.empty() && camel::core::tangentSpaceOf(node->dataType()).hasSpace() &&
            !anyOperandWithADirection(tangents, [&](gc_node_ref_t tangent) {
                return !isStructuralZeroTangent(transaction.edit().view(), zeroMade, tangent);
            });
        if (nothingMoves) {
            const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
            tangentOf[ref] = constantZero != rt::kInvalidNodeRef
                                 ? constantZero
                                 : zeroOfValueAtRunTime(copyOf[ref], node->dataType());
            if (tangentOf[ref] != rt::kInvalidNodeRef) {
                return std::nullopt;
            }
        }
    }
    tangentOf[ref] = buildRuleTangent(
        *context,
        state.session.ruleGroup(),
        transaction,
        state.family,
        uri,
        inputs,
        tangents,
        ruleElementType,
        operandTypes,
        dataOperandCount,
        ruleName,
        ruleWhy,
        &structurallyZero,
        &omitted,
        &portValues,
        &state.helperVariants);
    if (!omitted.empty()) {
        // The reading of the omission, in the rule's own words: these are the places
        // the expansion did *not* copy, because they fed only a product whose tangent
        // is structurally zero. A case that pins this line goes red the day the term is
        // computed again -- it names absence, not a number that happens to be zero.
        std::string uris;
        for (const std::string &uri : omitted) {
            uris += (uris.empty() ? "" : ",") + uri;
        }
        os << "REINTERP jvp rule=" << ruleName
           << " omit=structurally-zero-tangent nodes=" << omitted.size() << " uris=" << uris
           << '\n';
    }
    if (tangentOf[ref] == rt::kInvalidNodeRef && !tangents.empty() &&
        camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
        // No rule answers, and nothing the operator reads moves (every operand's zero is a fact
        // about this graph: a literal, a value the walk knows cannot move): the answer cannot move
        // either, and its tangent is the zero of its own space -- `[1.0, 2.0] as f64[]` has no rule
        // to write.
        bool nothingMoves = true;
        for (const gc_node_ref_t tangent : tangents) {
            nothingMoves = nothingMoves &&
                           isStructuralZeroTangent(transaction.edit().view(), zeroMade, tangent);
        }
        if (nothingMoves) {
            const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
            tangentOf[ref] = constantZero != rt::kInvalidNodeRef
                                 ? constantZero
                                 : zeroOfValueAtRunTime(copyOf[ref], node->dataType());
        }
    }
    if (tangentOf[ref] == rt::kInvalidNodeRef) {
        // Named, not guessed: the transform has no derivative for this operator, and
        // the refusal carries the place the primitive was written -- the node's origin,
        // which the kernel turns into a fault at that `file:line` -- so the error names
        // the operator in `f`, not the call that asked for `jvp`.
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Rule)
           << " uri=" << uri << " reason=" << ruleWhy << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Rule).atUri(uri));
        JvpGraph refused;
        refused.stop.origin = static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
        refused.stop.uri    = std::string(uri);
        refused.stop.why    = ruleWhy;
        return std::optional<bool>(fail(refusal, std::move(refused)));
    }
    if (std::find(usedRules.begin(), usedRules.end(), ruleName) == usedRules.end()) {
        usedRules.push_back(ruleName);
        // The forward half's answer to the same question the reverse walk records:
        // which law computed this step, at which operator.
        noteLawApplied(LawReading{"jvp", name, ruleName, uri});
    }
    return std::nullopt;

    return std::nullopt;
}

std::optional<bool> JvpLift::liftBind(
    [[maybe_unused]] gc_node_ref_t ref, [[maybe_unused]] const rt::GCNode *node,
    [[maybe_unused]] uint32_t region, [[maybe_unused]] NodeCase nodeCase) {
    // A closure made in this body: the code it names and the values it captured. It is copied as
    // the closure it is, over the copies of what it captured, and a function value's lift is
    // written where the value is read (`liftedValueOf`). A closure whose captures move is the
    // lifted code over the captures and, after them, each capture's direction -- in the order the
    // code's capture ports list them (`kMovingCaptures`, nested-transforms 2.5).
    const auto bound = bindOf(function, ref);
    if (!bound) {
        return std::nullopt;
    }
    std::vector<gc_node_ref_t> values;
    values.reserve(bound->captures.size());
    for (const gc_node_ref_t member : bound->captures) {
        if (member >= function.nodeCount() || !copied[member]) {
            return std::nullopt;
        }
        gc_node_ref_t captured =
            valueOf[member] != rt::kInvalidNodeRef ? valueOf[member] : copyOf[member];
        // A capture of function type is the lifted closure in lifted code: the fill's code takes
        // it as a lifted parameter (`liftSignature`), so the value the fill closes over is its
        // lifted self and not the closure the source held.
        const rt::GCNode *captureFace = nodeOf(function, member);
        if (captureFace != nullptr && captureFace->dataType() != nullptr &&
            captureFace->dataType()->code() == TypeCode::Function) {
            const gc_node_ref_t lifted =
                liftedValueOf(member, const_cast<Type *>(captureFace->dataType()));
            if (lifted != rt::kInvalidNodeRef) {
                captured = lifted;
            }
        }
        values.push_back(captured);
    }
    GraphId target = bound->target;
    Type *bindType = const_cast<Type *>(node->dataType());
    const bool capturesMove = movingClosureFills.contains(ref);
    // A closure whose captures move closes over the direction of **every** capture after the
    // values (`liftedCaptureLayoutOf`): the capture's own direction where the walk has one, the
    // zero of its parameter-law slot otherwise (`captureDirectionOf`).
    const auto directionOf = [&](size_t at) -> gc_node_ref_t {
        const gc_node_ref_t member   = bound->captures[at];
        const rt::GCNode *memberFace = nodeOf(function, member);
        Type *const memberType =
            memberFace != nullptr ? const_cast<Type *>(memberFace->dataType()) : nullptr;
        return captureDirectionOf(member, memberType);
    };
    const std::optional<std::vector<gc_node_ref_t>> captures =
        liftedClosureCaptureNodesOf(values, capturesMove, directionOf);
    if (!captures.has_value()) {
        return std::nullopt;
    }
    std::vector<gc_node_ref_t> captureNodes = *captures;
    if (capturesMove) {
        target = movingClosureConstants.at(ref).lifted;
        // A capture that is a function value the body computed closes over the body's moving
        // values: the closure is made over those values themselves (`flattenedCaptureOf`), not
        // over the function place whose direction is the empty tangent. The bind holds the
        // flattened slots, and the lifted code rebuilds the function value from them.
        std::vector<gc_node_ref_t> captureDirections(bound->captures.size());
        for (size_t at = 0; at < captureDirections.size(); ++at) {
            captureDirections[at] = directionOf(at);
        }
        if (const auto flattened = flattenedBindOf(*bound, values, captureDirections);
            flattened.has_value()) {
            const camel::runtime::Program *const graphProgram = programOfGraph();
            const rt::GCGraph *codeGraph =
                graphProgram != nullptr ? graphProgram->graph(bound->target) : nullptr;
            if (codeGraph != nullptr) {
                if (const std::optional<GraphId> liftedCode = liftedCalleeFor(
                        bound->target,
                        *codeGraph,
                        kMovingCaptures,
                        &flattened->spec);
                    liftedCode.has_value()) {
                    target       = *liftedCode;
                    captureNodes = flattened->captureNodes;
                }
            }
        }
        // The lifted fill is typed by the lifted code's own signature (`liftSignature` with the
        // captures moving): the value the body holds is the lifted closure, whose type is the
        // lifted signature, not the source closure type it was made from.
        if (auto *code =
                state.program() != nullptr ? state.program()->graph(bound->target) : nullptr;
            code != nullptr && code->funcType() != nullptr) {
            if (FunctionType *liftedClosure = liftSignature(code->funcType(), kMovingCaptures)) {
                bindType = liftedClosure;
            }
        }
    }
    copyOf[ref] = transaction.edit().addBindNode(target, bindType, captureNodes);
    if (movingClosureFills.contains(ref) && bindType != nullptr &&
        bindType->code() == TypeCode::Function) {
        // A closure the lifted code made over moving captures is the lifted self of the closure the
        // source made (`liftSignature` with the captures moving): the lift's own lifted closure.
        liftedSelves.insert(copyOf[ref]);
    }
    transaction.edit().addDependency(target);
    copied[ref] = true;
    ++copiedKinds;
    return std::nullopt;
}

bool JvpLift::run() {
    copiedKinds = 0;
    seenKinds   = 0;
    transaction.edit().setFuncType(signature);
    transaction.edit().addLineageRef(source);
    // The primal's declaration facts go with the lift for the same reason `first_with_as_param`
    // copies them: a graph built from a declaration is still about that declaration, and
    // `#recompute` is what `split` asks of the graph a derivative cuts.
    transaction.edit().setDeclarationFacts(function.declarationFacts());
    parameterCount = sourceType->normTypesCount();
    withCount      = function.funcType() != nullptr ? function.funcType()->withTypesCount() : 0;
    originalWith   = function.view().ports(camel::graph::PortGroup::Context);
    valueTypes.reserve(parameterCount);
    for (size_t i = 0; i < parameterCount; ++i) {
        valueTypes.push_back(sourceType->normTypeAt(i));
    }
    for (size_t i = 0; i < withCount; ++i) {
        if ((movingWith >> i & 1U) != 0) {
            valueTypes.push_back(function.funcType()->withTypeAt(i));
        }
    }
    valuePorts.reserve(valueTypes.size());
    tangentPorts.reserve(valueTypes.size());
    for (camel::core::type::Type *valueType : valueTypes) {
        // The port's type is the value's own: a function-typed value is the lifted closure the
        // signature declares (`liftedValueTypeOf`, the same reading `liftSignature` wrote the
        // signature's value places with). The tangent port's is that value's tangent space
        // -- `tangentSpaceOf`'s answer, not `float`: a `float[]` parameter's tangent is an
        // array of the same shape, and a rule that consumes it (`index_into`) takes it whole.
        // The element's tangent only appears one layer down, at `xs[i]`.
        camel::core::type::Type *const portType = liftedValueTypeOf(valueType);
        const gc_node_ref_t value               = transaction.edit().addPortNode(
            portType,
            transaction.edit().allocateRuntimeSlot(portType));
        transaction.edit().appendNormPort(value);
        if (portType != valueType) {
            // The port the walk made for a function-typed value is typed its lifted self: the
            // lift made it, and it is the lifted closure the lifted signature's value place names.
            liftedSelves.insert(value);
        }
        valuePorts.push_back(value);
    }
    for (camel::core::type::Type *valueType : valueTypes) {
        const camel::core::TangentSpaceAnswer tangentSpace = camel::core::tangentSpaceOf(valueType);
        // A value with no tangent space takes a `()` slot here too, and the slot is a port: the
        // two halves keep their places position by position, so a reader that walks them
        // together never has to know which values were left out. What such a value does *not*
        // get is a tangent to walk with -- `tangentPorts` holds the invalid ref, so the chain
        // below reads "nothing to differentiate" and answers a zero contribution rather than a
        // `()`-typed node where a direction belongs.
        // The slot's type is the signature's, from the one answer `liftSignature` writes
        // (`liftTangentOf`): a port so that the graph and the declared type line up position by
        // position, and whether the chain may *read* it is still the machinery's question
        // (`tangentPorts` below keeps the invalid ref when no direction can be handed in). The
        // signature and the port ask the same question, so one cannot call a slot typed while
        // the other calls it empty.
        camel::core::type::Type *const tangentType = liftTangentOf(valueType);
        const gc_node_ref_t slot                   = transaction.edit().addPortNode(
            tangentType,
            transaction.edit().allocateRuntimeSlot(tangentType));
        transaction.edit().appendNormPort(slot);
        // A model with an integer field has no tangent space as a whole, and a tangent of its
        // own type all the same (`hasPartialTangent`): the weights' part is read from it.
        tangentPorts.push_back(
            tangentSpace.hasSpace() || camel::core::hasPartialTangent(valueType)
                ? slot
                : rt::kInvalidNodeRef);
    }
    originalPorts = function.view().ports(camel::graph::PortGroup::Normal);
    for (size_t i = 0; i < originalPorts.size(); ++i) {
        parameterOf[originalPorts[i]] = i;
    }
    {
        size_t next = parameterCount;
        for (size_t i = 0; i < withCount && i < originalWith.size(); ++i) {
            if ((movingWith >> i & 1U) != 0) {
                parameterOf[originalWith[i]] = next++;
            }
        }
    }
    // A capture whose own type already is a lifted closure (`Jvp`, `JvpTangent`): lifting the
    // capture would lift that closure one level further, and the lift has no value for a closure
    // lifted twice -- its caller only ever holds the closure lifted once (`guard_capture_closure`:
    // the lift of a cut's forward half closes over `jvp(g)`, and `liftedCaptureTypeOf` made the
    // closure port `jvp(jvp(g))` for a bind that can hand it only `jvp(g)`). Refuse by name where
    // the capture is read, saying which function and which capture, instead of building a port
    // one lift level above every value the caller can bind to it.
    const auto refuseLiftedClosureCapture = [&](gc_node_ref_t capture,
                                                std::string_view captureName) -> bool {
        const rt::GCNode *face              = nodeOf(function, capture);
        const camel::core::type::Type *type = face != nullptr ? face->dataType() : nullptr;
        camel::source::origin_id_t origin =
            static_cast<camel::source::origin_id_t>(function.nodeOrigin(capture));
        if (origin == camel::source::kInvalidOriginId && function.nodeCount() > 0) {
            origin = static_cast<camel::source::origin_id_t>(
                function.nodeOrigin(function.nodeCount() - 1));
        }
        refusal.stop.origin    = origin;
        refusal.stop.construct = std::string(kLiftedClosureCaptureConstruct);
        refusal.stop.why       = std::format(
            "the function `{}` captures `{}`, whose value is already a lifted closure ({}): "
            "lifting that capture would lift the closure one level further, and the lift has no "
            "value for a closure lifted twice; pass the function as an argument instead of "
            "capturing it",
            name,
            captureName,
            type != nullptr ? type->toString() : std::string("?"));
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Callee)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
        discardBranches();
        return true;
    };
    const auto captureNameOf = [&](gc_node_ref_t capture, size_t index) -> std::string {
        const std::span<const camel::core::SymId> names = function.captureNames();
        if (index < names.size()) {
            const std::string_view text = camel::core::symbolText(names[index]);
            if (!text.empty()) {
                return std::string(text);
            }
        }
        const std::string_view node = function.nodeName(capture);
        if (!node.empty()) {
            return std::string(node);
        }
        return std::format("#{}", index);
    };
    {
        for (size_t i = 0; i < withCount && i < originalWith.size(); ++i) {
            camel::core::type::Type *withType = function.funcType()->withTypeAt(i);
            if (withType == nullptr || (movingWith >> i & 1U) != 0) {
                continue;
            }
            if (function.funcType()->withIsVarAt(i)) {
                if (camel::core::type::Type *value = camel::core::type::valueTypeOf(withType)) {
                    withType = value;
                }
            }
            const gc_node_ref_t port = transaction.edit().addPortNode(
                withType,
                transaction.edit().allocateRuntimeSlot(withType));
            transaction.edit().appendWithPort(port);
            withPortOf[originalWith[i]] = port;
        }
        // The variables the body captures and its callers hand over as `with` arguments, after
        // the declared ones (the capture ports are the with-ports past the declared ones). They
        // are ports of the lifted graph in the same place and at the same type: a function
        // capture is the lifted closure the fill closes over (`liftedValueTypeOf`,
        // `liftedClosureTypeOf`), every other capture its own value.
        for (size_t i = withCount; i < originalWith.size(); ++i) {
            const rt::GCNode *face               = nodeOf(function, originalWith[i]);
            camel::core::type::Type *captureType = face != nullptr ? face->dataType() : nullptr;
            if (captureType == nullptr) {
                continue;
            }
            const camel::core::type::Type *const sourceCaptureType = captureType;
            if (captureType->code() == TypeCode::Function &&
                isLiftedCalleeType(tt::as_ptr<FunctionType>(captureType)) &&
                refuseLiftedClosureCapture(
                    originalWith[i],
                    captureNameOf(originalWith[i], i - withCount))) {
                return false;
            }
            captureType              = liftedCaptureTypeOf(captureType);
            const gc_node_ref_t port = transaction.edit().addPortNode(
                captureType,
                transaction.edit().allocateRuntimeSlot(captureType));
            transaction.edit().appendWithPort(port);
            if (captureType != sourceCaptureType) {
                // A function-typed capture's port is the lifted closure the lift closes over: the
                // lift made the port, and it is the capture's lifted self.
                liftedSelves.insert(port);
            }
            withPortOf[originalWith[i]] = port;
        }
        // The extra ports are the original's captures, and the graph says so by its table of
        // capture names: it is what tells a `with` port past the declared ones from a declared
        // one, and so which resource a write through the port is a write of (the effect the
        // lifted type declares is the original's, `liftSignature`).
        if (originalWith.size() > withCount) {
            const std::span<const camel::core::SymId> names = function.captureNames();
            transaction.edit().setCaptureNames(names);
        }
    }
    {
        const std::vector<gc_node_ref_t> captures =
            function.view().ports(camel::graph::PortGroup::Capture);
        if (flatten != nullptr && flatten->captureCount == captures.size()) {
            // The closure this lift was made over with flattened captures: the closure slots the
            // parent named are the ports (`FlattenedClosure`), and the capture a slot stands for
            // is the lifted value rebuilt from them in this graph -- the parent's lifted graph is
            // copied here, its leaves the new ports. The capture table of the code is the same as
            // any other lift of it; what it closes over is the moving values themselves.
            const auto &parentEdit = state.session.create(flatten->parent).edit();
            const size_t slots     = flatten->slotValues.size();
            std::vector<gc_node_ref_t> slotValues;
            std::vector<gc_node_ref_t> slotDirections;
            slotValues.reserve(slots);
            slotDirections.reserve(slots);
            for (size_t i = 0; i < slots; ++i) {
                camel::core::type::Type *const valueType = flatten->slotValueTypes[i];
                if (valueType == nullptr) {
                    continue;
                }
                const gc_node_ref_t port = transaction.edit().addPortNode(
                    valueType,
                    transaction.edit().allocateRuntimeSlot(valueType));
                transaction.edit().appendClosureNode(port);
                if (valueType != flatten->slotSourceTypes[i]) {
                    // A value slot that is a lifted self (a function value the closure closed
                    // over without flattening it): the port is the lifted closure itself.
                    liftedSelves.insert(port);
                }
                slotValues.push_back(port);
            }
            for (size_t i = 0; i < slots; ++i) {
                camel::core::type::Type *const directionType = flatten->slotDirectionTypes[i];
                if (directionType == nullptr) {
                    continue;
                }
                const gc_node_ref_t port = transaction.edit().addPortNode(
                    directionType,
                    transaction.edit().allocateRuntimeSlot(directionType));
                transaction.edit().appendClosureNode(port);
                slotDirections.push_back(port);
            }
            const auto failFlatten = [&]() {
                refusal.stop.construct = "a closure over a computed function value";
                refusal.stop.why       = "the lifted graph of a function value the body computed "
                                         "could not be rebuilt in the lift of its code";
                return false;
            };
            if (slotValues.size() != slots || slotDirections.size() != slots) {
                return failFlatten();
            }
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> valuePortOfLeaf;
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> directionPortOfLeaf;
            for (size_t i = 0; i < slots; ++i) {
                valuePortOfLeaf.emplace(flatten->slotValues[i], slotValues[i]);
                directionPortOfLeaf.emplace(flatten->slotDirections[i], slotDirections[i]);
            }
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> rebuiltOf;
            const auto remap = [&](gc_node_ref_t in) -> gc_node_ref_t {
                if (const auto leaf = valuePortOfLeaf.find(in); leaf != valuePortOfLeaf.end()) {
                    return leaf->second;
                }
                if (const auto leaf = directionPortOfLeaf.find(in);
                    leaf != directionPortOfLeaf.end()) {
                    return leaf->second;
                }
                const auto at = rebuiltOf.find(in);
                return at != rebuiltOf.end() ? at->second : rt::kInvalidNodeRef;
            };
            for (const gc_node_ref_t p : flatten->dag) {
                const rt::DraftNode *const pn = parentEdit.node(p);
                if (pn == nullptr) {
                    return failFlatten();
                }
                const rt::DraftNodeHeader &header = pn->header;
                std::vector<gc_node_ref_t> norm;
                std::vector<gc_node_ref_t> with;
                for (const gc_node_ref_t in : parentEdit.normInputsOf(p)) {
                    const gc_node_ref_t mapped = remap(in);
                    if (mapped == rt::kInvalidNodeRef) {
                        return failFlatten();
                    }
                    norm.push_back(mapped);
                }
                for (const gc_node_ref_t in : parentEdit.withInputsOf(p)) {
                    const gc_node_ref_t mapped = remap(in);
                    if (mapped == rt::kInvalidNodeRef) {
                        return failFlatten();
                    }
                    with.push_back(mapped);
                }
                gc_node_ref_t made = rt::kInvalidNodeRef;
                switch (header.kind) {
                case rt::GCNodeKind::Data: {
                    if (header.dataIndex >= 0 || header.dataType == nullptr) {
                        return failFlatten();
                    }
                    const auto index = static_cast<size_t>(-static_cast<int32_t>(header.dataIndex));
                    if (index >= parentEdit.staticSlots().size()) {
                        return failFlatten();
                    }
                    made = transaction.edit().materializeBorrowedStaticValue(
                        parentEdit.staticSlots()[index],
                        header.dataType,
                        header.runtimeFlags);
                    break;
                }
                case rt::GCNodeKind::Oper: {
                    const auto *const oper = rt::DraftNodeView::payloadAs<rt::GCOperBody>(pn);
                    if (oper == nullptr) {
                        return failFlatten();
                    }
                    made =
                        transaction.edit()
                            .addOperNode(header.dataType, nullptr, oper->uri(), 0, oper->signature);
                    break;
                }
                case rt::GCNodeKind::Func: {
                    made = transaction.edit().addFuncNode(
                        parentEdit.namedGraphOf(p),
                        header.dataType,
                        header.runtimeFlags,
                        transaction.edit().allocateRuntimeSlot(header.dataType));
                    break;
                }
                case rt::GCNodeKind::Bind: {
                    made = transaction.edit().addBindNode(
                        parentEdit.namedGraphOf(p),
                        header.dataType,
                        with);
                    break;
                }
                default:
                    return failFlatten();
                }
                if (made == rt::kInvalidNodeRef) {
                    return failFlatten();
                }
                if (header.kind == rt::GCNodeKind::Oper || header.kind == rt::GCNodeKind::Func) {
                    transaction.edit().setNormInputs(made, norm);
                    if (!with.empty()) {
                        transaction.edit().setWithInputs(made, with);
                    }
                }
                rebuiltOf.emplace(p, made);
            }
            for (size_t at = 0; at < captures.size(); ++at) {
                const gc_node_ref_t original = captures[at];
                captureRefs.push_back(original);
                captureIndexOf[original] = at;
                if (flatten->captureRebuilt[at] != rt::kInvalidNodeRef) {
                    const auto rebuilt = rebuiltOf.find(flatten->captureRebuilt[at]);
                    if (rebuilt == rebuiltOf.end()) {
                        return failFlatten();
                    }
                    capturePortOf[original] = rebuilt->second;
                    // The rebuilt value is the lifted self of the function value this capture
                    // stands for (`liftedValueOf` hands it on where the body calls through it).
                    liftedSelves.insert(rebuilt->second);
                } else {
                    const size_t slot = flatten->captureSlot[at];
                    if (slot >= slots) {
                        return failFlatten();
                    }
                    capturePortOf[original]        = slotValues[slot];
                    captureTangentPortOf[original] = slotDirections[slot];
                }
            }
        } else {
            const bool capturesMove = (movingWith & kMovingCaptures) != 0;
            const camel::core::type::TupleType *const closureType = function.closureType();
            const camel::core::type::TupleType *const layout =
                capturesMove && closureType != nullptr && closureType->size() == captures.size()
                    ? liftedCaptureLayoutOf(closureType, true)
                    : nullptr;
            for (size_t at = 0; at < captures.size(); ++at) {
                gc_node_ref_t original = captures[at];
                captureRefs.push_back(original);
                captureIndexOf[original]      = at;
                const rt::GCNode *captureNode = nodeOf(function, original);
                camel::core::type::Type *captureType =
                    captureNode != nullptr ? captureNode->dataType() : nullptr;
                if (captureType == nullptr) {
                    continue;
                }
                // The capture's port is a value place of the lifted code: a function capture is the
                // lifted closure the lift closes it over (`liftedValueTypeOf`, the closure layout
                // `liftedCaptureLayoutOf` declares), a capture of any other type its own value.
                const camel::core::type::Type *const sourceCaptureType = captureType;
                if (captureType->code() == TypeCode::Function &&
                    isLiftedCalleeType(tt::as_ptr<FunctionType>(captureType)) &&
                    refuseLiftedClosureCapture(original, captureNameOf(original, at))) {
                    return false;
                }
                const camel::core::type::Type *const liftedType =
                    layout != nullptr ? layout->typeAt(at) : liftedCaptureTypeOf(captureType);
                if (liftedType == nullptr) {
                    continue;
                }
                captureType              = const_cast<camel::core::type::Type *>(liftedType);
                const gc_node_ref_t port = transaction.edit().addPortNode(
                    captureType,
                    transaction.edit().allocateRuntimeSlot(captureType));
                transaction.edit().appendClosureNode(port);
                if (captureType != sourceCaptureType) {
                    liftedSelves.insert(port);
                }
                capturePortOf[original] = port;
            }
            // The captures keep the names the source graph gave them: the closure ports are the
            // capture table a later split copies (`half.draft.setCaptureNames(source's)`) and a
            // refusal on a capture reads (`guard_capture_closure`: `g`). A lift that dropped the
            // names left the next lift able to say only `#0` for the capture it refused.
            if (!captures.empty() && originalWith.size() <= withCount &&
                function.captureNames().size() <= captures.size()) {
                transaction.edit().setCaptureNames(function.captureNames());
            }
            // The captures that move: **every** capture gets a direction port after the captured
            // values, in the same order, so the lifted closure tuple is `(captures...,
            // directions...)` and halves by position (`liftedCaptureLayoutOf`). The direction's
            // type is the parameter law's (`liftTangentOf`): the tangent space where the capture
            // has one, its own type where it is discrete, and `()` where the user's gradient has no
            // place.
            if (capturesMove) {
                for (size_t at = 0; at < captures.size(); ++at) {
                    gc_node_ref_t original        = captures[at];
                    const rt::GCNode *captureNode = nodeOf(function, original);
                    camel::core::type::Type *captureType =
                        captureNode != nullptr ? captureNode->dataType() : nullptr;
                    if (captureType == nullptr) {
                        continue;
                    }
                    const camel::core::type::Type *const directionType =
                        layout != nullptr ? layout->typeAt(captures.size() + at)
                                          : liftTangentOf(captureType);
                    if (directionType == nullptr) {
                        continue;
                    }
                    camel::core::type::Type *const direction =
                        const_cast<camel::core::type::Type *>(directionType);
                    const gc_node_ref_t port = transaction.edit().addPortNode(
                        direction,
                        transaction.edit().allocateRuntimeSlot(direction));
                    transaction.edit().appendClosureNode(port);
                    captureTangentPortOf[original] = port;
                }
            }
        }
    }
    loopGiveUp = nullptr;
    complete   = true;
    liftedRegion =
        std::vector<uint32_t>(function.regionCount() > 0 ? function.regionCount() : 1, 0);
    beginBranchesIn(0, 0);
    for (uint32_t r = 1; r < function.regionCount(); ++r) {
        const rt::GCRegion *from = function.region(r);
        if (from == nullptr) {
            continue;
        }
        const uint32_t parent = from->parent < liftedRegion.size() ? liftedRegion[from->parent] : 0;
        if (from->kind == rt::GCRegionKind::Arm) {
            // The branch's own region, made in arm order: `addArm` writes the same kind, the
            // same parent and the same number the generic clone below writes, and names the
            // owner the clone left unset.
            const auto branchAt = branchOfPick.find(from->owner);
            GUARD(
                branchAt != branchOfPick.end(),
                "an arm region whose branch is not a branch of this graph");
            liftedRegion[r] = branchAt->second.addArm(parent);
            beginBranchesIn(r, liftedRegion[r]);
            continue;
        }
        liftedRegion[r] =
            transaction.edit().addRegion(from->kind, parent, rt::kInvalidNodeRef, from->index);
        beginBranchesIn(r, liftedRegion[r]);
    }
    struct DiscardOnExit {
        JvpLift &lift;
        ~DiscardOnExit() { lift.discardBranches(); }
    } discardOnExit{*this};
    mayMove   = movingValuesOf(function, [&](gc_node_ref_t port) {
        return parameterOf.contains(port) ||
               (!withPortOf.contains(port) && !capturePortOf.contains(port)) ||
               captureTangentPortOf.contains(port);
    });
    walkOrder = dependencyOrderOf(function);
    rankOf    = std::vector<size_t>(function.nodeCount(), 0);
    for (size_t at = 0; at < walkOrder.size(); ++at) {
        rankOf[walkOrder[at]] = at;
    }
    for (const camel::graph::NodeRef ref : function.view().nodes()) {
        const auto bound = bindOf(function, ref);
        if (!bound) {
            continue;
        }
        // A closure whose captures move is lifted over the lifted code, which takes each capture
        // and its direction (`kMovingCaptures`). Every capture has a direction slot
        // (`liftedCaptureLayoutOf`), so a moving capture is enough whatever its type: a discrete
        // capture's direction is the zero of its own type and does not make the closure stay a
        // source closure.
        for (const gc_node_ref_t member : bound->captures) {
            const rt::GCNode *captured =
                member < function.nodeCount() ? nodeOf(function, member) : nullptr;
            if (captured == nullptr || !mayMove[member] || captured->dataType() == nullptr) {
                continue;
            }
            const camel::runtime::Program *const graphProgram = programOfGraph();
            const rt::GCGraph *codeGraph =
                graphProgram != nullptr ? graphProgram->graph(bound->target) : nullptr;
            if (codeGraph == nullptr) {
                break;
            }
            const std::optional<GraphId> lifted =
                liftedCalleeFor(bound->target, *codeGraph, kMovingCaptures);
            if (!lifted.has_value()) {
                return false;
            }
            movingClosureConstants[ref] = {*lifted, codeGraph->closureType()};
            movingClosureFills.insert(ref);
            break;
        }
    }
    for (const camel::graph::NodeRef ref : function.view().nodes()) {
        if (nodeCaseOf(function, ref) == NodeCase::Oper) {
            const auto *oper = nodeBodyOrNull<rt::GCOperBody>(function, ref);
            if (oper == nullptr) {
                continue;
            }
            const auto &bodies = implBodiesOf(state);
            const auto found   = bodies.find(std::string(oper->uri()));
            if (found == bodies.end()) {
                continue;
            }
            std::string reason;
            const rt::GCGraph *body = found->second.front();
            if (found->second.size() > 1) {
                // Two `#impl` functions name this one kernel, and a call site shows only the
                // kernel: which body the call means is not in the graph, and taking one is a
                // choice this transform may not make.
                reason = std::format(
                    "{} `#impl` functions implement the kernel `{}`, and the call shows only "
                    "the "
                    "kernel, so which body it means is not in the graph",
                    found->second.size(),
                    oper->uri());
            } else if (
                function.withInputsOf(ref).size() + function.normInputsOf(ref).size() !=
                body->funcType()->withTypesCount() + body->funcType()->normTypesCount()) {
                reason = std::format(
                    "the kernel `{}` is called with a different number of arguments than the "
                    "body of its `#impl` function `{}` has ports",
                    oper->uri(),
                    body->name());
            }
            if (!reason.empty()) {
                refusal.stop.origin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                refusal.stop.construct = "a call of an `#impl` function";
                refusal.stop.why       = reason;
                os << "REINTERP jvp function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                return false;
            }
            implCalleeAt[ref] = body->id();
        } else if (function.view().kindOf(ref) != camel::graph::NodeKind::Func) {
            continue;
        }
        if (terminalReaderCall(ref)) {
            // The call is lifted where it stands, as a final state and a count; lifting its callee
            // first would ask that callee's body for a lift of the collection it casts.
            continue;
        }
        if (!liftFuncValue(ref)) {
            // Kept, not replaced: when the callee's own lift refused it left its refusal here
            // (`refusal = sub` above, a named construct and the node it stands at), and
            // building an empty one from nothing would report "this function has no forward
            // transform" about a shape the transform can name.
            return false;
        }
    }
    for (std::uint8_t kind = 0; kind <= static_cast<std::uint8_t>(rt::GCNodeKind::Gate); ++kind) {
        bool seen = false;
        for (camel::runtime::gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            const rt::GCNode *node = nodeOf(function, ref);
            if (node != nullptr && static_cast<std::uint8_t>(node->kind) == kind) {
                seen = true;
                break;
            }
        }
        if (seen) {
            ++seenKinds;
        }
    }
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        const rt::GCNode *node = nodeOf(function, ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Loop) {
            continue;
        }
        const auto *loopBody = nodeBodyOrNull<rt::GCLoopBody>(function, ref);
        if (loopBody == nullptr || loopBody->kind == camel::core::LoopKind::While) {
            continue;
        }
        for (uint32_t region = 0; region < function.regionCount(); ++region) {
            const rt::GCRegion *part = function.region(region);
            if (part == nullptr || part->owner != ref || part->kind != rt::GCRegionKind::LoopBody) {
                continue;
            }
            const std::vector<gc_node_ref_t> ports = idListOf(function.regionPorts(region));
            if (!ports.empty()) {
                loopElementPorts.insert(ports.front());
                // An array that can carry a direction hands its body the element **and** that
                // element's tangent: the loop walks the two arrays together, one pair a round.
                const std::span<const gc_node_ref_t> loopInputsOf = function.normInputsOf(ref);
                const rt::GCNode *portNode                        = nodeOf(function, ports.front());
                if (!loopInputsOf.empty() && loopInputsOf.front() < function.nodeCount() &&
                    loopBody->kind == camel::core::LoopKind::For && mayMove[loopInputsOf.front()] &&
                    portNode != nullptr && portNode->dataType() != nullptr &&
                    interiorPairOf(portNode->dataType()) != nullptr) {
                    const Type *iterableType = valueTypeOf(loopInputsOf.front());
                    // The array hands one element a round, and the element is the array's own
                    // (a number of a vector, a record of an array of records): a tensor of a
                    // higher rank hands a row, and the zip of two such tensors is not an array
                    // of the pairs of rows.
                    if (iterableType != nullptr &&
                        iterableType->code() == camel::core::type::TypeCode::Array &&
                        static_cast<const ArrayType *>(iterableType)->elemType() ==
                            portNode->dataType() &&
                        static_cast<const ArrayType *>(iterableType)->extents().size() <= 1) {
                        liftedElementPorts.insert(ports.front());
                        liftedElementLoops.insert(ref);
                    }
                }
            }
        }
    }
    for (uint32_t region = 1; region < function.regionCount(); ++region) {
        const rt::GCRegion *part = function.region(region);
        if (part == nullptr || (part->kind != rt::GCRegionKind::LoopBody &&
                                part->kind != rt::GCRegionKind::LoopCond)) {
            continue;
        }
        if (region < liftedRegion.size()) {
            transaction.edit().setInsertRegion(liftedRegion[region]);
        }
        for (gc_node_ref_t port : function.regionPorts(region)) {
            if (port >= function.nodeCount() || copied[port]) {
                continue;
            }
            const rt::GCNode *portNode = nodeOf(function, port);
            if (portNode == nullptr || portNode->kind != rt::GCNodeKind::Port) {
                continue;
            }
            Type *portType = portNode->dataType();
            if (loopElementPorts.contains(port) && liftedElementPorts.contains(port)) {
                // The round's element and its tangent, as one pair the zipped arrays hand in.
                TupleType *elementPair = pairOf(portType);
                copyOf[port]           = transaction.edit().addPortNode(
                    elementPair,
                    transaction.edit().allocateRuntimeSlot(elementPair));
                const gc_node_ref_t pairOfElement = copyOf[port];
                const gc_node_ref_t half = transaction.edit().addMemberReadNode(portType, 0);
                transaction.edit().setNormInputs(
                    half,
                    std::span<const gc_node_ref_t>(&pairOfElement, 1));
                const gc_node_ref_t halfTangent = transaction.edit().addMemberReadNode(portType, 1);
                transaction.edit().setNormInputs(
                    halfTangent,
                    std::span<const gc_node_ref_t>(&pairOfElement, 1));
                valueOf[port]   = half;
                tangentOf[port] = halfTangent;
            } else if (loopElementPorts.contains(port)) {
                // The round's element: a value the array hands in, with no tangent of its own.
                copyOf[port] = transaction.edit().addPortNode(
                    portType,
                    transaction.edit().allocateRuntimeSlot(portType));
                if (interiorPairOf(portType) != nullptr) {
                    tangentOf[port] = zeroConstantFor(portType);
                }
            } else {
                // A carried state: the port takes the pair, and the body reads the two halves
                // through projections -- the one shape a lifted loop's region can have.
                TupleType *statePair = interiorPairOf(portType);
                Type *type   = statePair != nullptr ? static_cast<Type *>(statePair) : portType;
                copyOf[port]         = transaction.edit().addPortNode(
                    type,
                    transaction.edit().allocateRuntimeSlot(type));
                if (statePair != nullptr) {
                    const gc_node_ref_t pairOfState = copyOf[port];
                    const gc_node_ref_t half = transaction.edit().addMemberReadNode(portType, 0);
                    transaction.edit().setNormInputs(
                        half,
                        std::span<const gc_node_ref_t>(&pairOfState, 1));
                    const gc_node_ref_t halfTangent =
                        transaction.edit().addMemberReadNode(portType, 1);
                    transaction.edit().setNormInputs(
                        halfTangent,
                        std::span<const gc_node_ref_t>(&pairOfState, 1));
                    valueOf[port]   = half;
                    tangentOf[port] = halfTangent;
                }
            }
            copied[port] = true;
            ++copiedKinds;
        }
    }
    transaction.edit().setInsertRegion(0);
    emptyTangent = rt::kInvalidNodeRef;
    stoppedAt    = rt::kInvalidNodeRef;
    walkingOn    = rt::kInvalidNodeRef;
    for (const gc_node_ref_t ref : walkOrder) {
        if (!complete && stoppedAt == rt::kInvalidNodeRef) {
            stoppedAt = walkingOn;
        }
        walkingOn              = ref;
        const rt::GCNode *node = nodeOf(function, ref);
        if (node == nullptr) {
            continue;
        }
        // A node written inside an arm is copied into that arm: the arms stay arms, and an
        // operator only one arm uses is not computed for the arm that was not taken.
        const uint32_t region = function.nodeRegion(ref);
        transaction.edit().setInsertRegion(
            region != 0 && region < liftedRegion.size() ? liftedRegion[region] : 0);
        // The four families read as ordinary operators (a conversion, a copy, a construction,
        // a member read) are cases by operator; every other kind is a case by its kind
        // (`node_operator.h`).
        const NodeCase nodeCase =
            implCalleeAt.contains(ref) ? NodeCase::Func : nodeCaseOf(function, ref);
        if (node != nullptr && node->kind == rt::GCNodeKind::Oper && ref >= 20) {
        }
        switch (nodeCase) {
        case NodeCase::Port:
            if (const std::optional<bool> stop = liftPort(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Data:
            if (const std::optional<bool> stop = liftData(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Bind:
            if (const std::optional<bool> stop = liftBind(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Fill:
            if (const std::optional<bool> stop = liftFill(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Access:
            if (const std::optional<bool> stop = liftAccs(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Pick:
            if (const std::optional<bool> stop = liftPick(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Gate:
            if (const std::optional<bool> stop = liftGate(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Func:
            if (const std::optional<bool> stop = liftFunc(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Call:
            if (const std::optional<bool> stop = liftCall(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Loop:
            if (const std::optional<bool> stop = liftLoop(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Each:
            if (const std::optional<bool> stop = liftEach(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        case NodeCase::Cast:
        case NodeCase::Copy:
        case NodeCase::Oper:
            if (const std::optional<bool> stop = liftOper(ref, node, region, nodeCase)) {
                return *stop;
            }
            break;
        default:
            break;
        }
    }
    if (!complete) {
        if (stoppedAt == rt::kInvalidNodeRef) {
            stoppedAt = walkingOn;
        }
        // Name where the walk stopped: the step, and the inputs of it the lift had not made. A
        // reader of "no forward transform for this function" is owed which operator, and which
        // of the values it reads is the one nothing produced.
        if (refusal.stop.construct.empty() && stoppedAt != rt::kInvalidNodeRef) {
            const auto describe = [&](gc_node_ref_t at) -> std::string {
                const rt::GCNode *face = nodeOf(function, at);
                if (face == nullptr) {
                    return std::format("node {}", at);
                }
                if (const auto *oper = face->kind == rt::GCNodeKind::Oper
                                           ? nodeBodyOrNull<rt::GCOperBody>(function, at)
                                           : nullptr) {
                    return std::format("the operator `{}`", std::string(oper->uri()));
                }
                static constexpr const char *kinds[] = {
                    "a constant",
                    "a parameter",
                    "?",
                    "?",
                    "a construction",
                    "a member read",
                    "a branch",
                    "a join",
                    "a call",
                    "?",
                    "a function value",
                    "an operator",
                    "?",
                    "a gate",
                    "?",
                    "a loop"};
                const auto kind = static_cast<size_t>(face->kind);
                return kind < std::size(kinds) ? std::string(kinds[kind]) : std::string("a node");
            };
            std::string unmade;
            // A variable the step reads or writes whose content has a tangent space: it may
            // hold a value derived from the differentiated parameter, and no direction flows
            // through a variable (a cell has no tangent of its own). Named by what the program
            // called it.
            std::string variableRead;
            bool variableSeen = false;
            const auto note   = [&](std::span<const gc_node_ref_t> inputs) {
                for (const gc_node_ref_t input : inputs) {
                    if (input >= function.nodeCount()) {
                        continue;
                    }
                    const rt::GCNode *face = nodeOf(function, input);
                    if (!variableSeen && face != nullptr && face->dataType() != nullptr) {
                        camel::core::type::Type *content = camel::core::type::valueTypeOf(
                            const_cast<camel::core::type::Type *>(face->dataType()));
                        if (content != face->dataType() &&
                            camel::core::tangentSpaceOf(content).hasSpace()) {
                            const std::string_view written = function.nodeName(input);
                            variableRead =
                                written.empty() ? std::string() : std::format(" `{}`", written);
                            variableSeen = true;
                        }
                    }
                    const bool noTangent =
                        copied[input] && face != nullptr &&
                        camel::core::tangentSpaceOf(face->dataType()).hasSpace() &&
                        tangentOf[input] == rt::kInvalidNodeRef;
                    if (!copied[input] || noTangent) {
                        unmade += std::format(
                            "{}{} of type {}{}",
                            unmade.empty() ? "" : ", ",
                            describe(input),
                            face != nullptr && face->dataType() != nullptr
                                ? face->dataType()->toString()
                                : std::string("?"),
                            noTangent ? " (made, with no tangent)" : " (not made)");
                    }
                }
            };
            note(function.normInputsOf(stoppedAt));
            note(function.withInputsOf(stoppedAt));
            refusal.stop.origin =
                static_cast<camel::source::origin_id_t>(function.nodeOrigin(stoppedAt));
            refusal.stop.construct =
                std::format("{} that reads a value the lift could not make", describe(stoppedAt));
            refusal.stop.why =
                unmade.empty() ? std::string("a step of it gave up before it wrote its tangent")
                               : std::format("its input(s) {} have no lifted form here", unmade);
            if (variableSeen) {
                refusal.stop.construct = "a variable that may hold a value derived from the "
                                         "differentiated parameter";
                refusal.stop.why       = std::format(
                    "{} reads or writes the variable{}. Gradients do not flow through "
                    "variables: use the value itself, or read the variable before it is "
                    "assigned",
                    describe(stoppedAt),
                    variableRead);
            }
        }
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Body)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Body));
        discardBranches();
        return fail(refusal);
    }
    transaction.edit().setInsertRegion(0);
    for (gc_node_ref_t ref = 0; complete && ref < function.nodeCount(); ++ref) {
        const rt::GCNode *node = nodeOf(function, ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Pick) {
            continue;
        }
        const auto *body         = nodeBodyOrNull<rt::GCPickBody>(function, ref);
        const gc_node_ref_t pick = copyOf[ref];
        if (body == nullptr || pick == rt::kInvalidNodeRef) {
            complete = false;
            break;
        }
        // The selector is the branch's first normal input; the others are the values its arms
        // hand on, which the close writes from the arms' results below.
        const auto normals = function.normInputsOf(ref);
        if (normals.empty() || normals.front() >= function.nodeCount() ||
            !copied[normals.front()]) {
            complete = false;
            break;
        }
        const gc_node_ref_t condition = copyOf[normals.front()];
        std::vector<gc_node_ref_t> armResults;
        for (rt::gc_cnt_t k = 0; k < body->armCount; ++k) {
            const rt::GCRegion *arm = nullptr;
            uint32_t armRegion      = 0;
            for (uint32_t r = 1; r < function.regionCount(); ++r) {
                const rt::GCRegion *candidate = function.region(r);
                if (candidate != nullptr && candidate->kind == rt::GCRegionKind::Arm &&
                    candidate->owner == ref && candidate->index == static_cast<uint32_t>(k)) {
                    arm       = candidate;
                    armRegion = r;
                    break;
                }
            }
            // An arm's result is the pair when its type has a tangent space and the value alone
            // when it does not: an arm of a loop's condition answers the condition (a `bool`),
            // and a branch whose arms answer a value with no space has no tangent to join --
            // refusing it refused every loop over a range, whose condition is a region of the
            // function's own graph. The Join's type is decided the same way, from `pairOf`
            // (`liftedJoin`, made before the walk), so the two cannot disagree.
            const bool armHasSpace =
                arm != nullptr && arm->result != rt::kInvalidNodeRef &&
                camel::core::tangentSpaceOf(valueTypeOf(arm->result)).hasSpace();
            if (arm == nullptr || arm->result == rt::kInvalidNodeRef || !copied[arm->result] ||
                (armHasSpace && tangentOf[arm->result] == rt::kInvalidNodeRef)) {
                if (arm == nullptr) {
                    branchGiveUp = "an arm of the branch is not a region of the graph";
                } else if (arm->result == rt::kInvalidNodeRef) {
                    branchGiveUp = "an arm of the branch yields no value";
                } else if (!copied[arm->result]) {
                    const rt::GCNode *rn = nodeOf(function, arm->result);
                    const auto *oper     = rn != nullptr && rn->kind == rt::GCNodeKind::Oper
                                               ? function.nodeBodyAs<rt::GCOperBody>(arm->result)
                                               : nullptr;
                    branchGiveUp         = std::format(
                        "arm {} of the branch yields a value the lift did not copy ({}), so "
                        "the "
                        "walk stopped before the arm was built",
                        k,
                        oper != nullptr ? std::format("the operator {}", oper->uri())
                                        : std::format(
                                              "a node of kind {}",
                                              rn != nullptr ? static_cast<int>(rn->kind) : -1));
                } else {
                    branchGiveUp = std::format(
                        "arm {} of the branch yields a value that has a tangent space and the "
                        "lift made no tangent for it",
                        k);
                }
                complete = false;
                break;
            }
            transaction.edit().setInsertRegion(liftedRegion[armRegion]);
            // The value leg is the value of the arm's result: where the walk carries a value as
            // its two halves, `copyOf` is the pair (a call's answer, a loop state) and `valueOf`
            // is the half, so a pair built from the copy would hold a pair where the value goes.
            const gc_node_ref_t armValue = valueOf[arm->result] != rt::kInvalidNodeRef
                                               ? valueOf[arm->result]
                                               : copyOf[arm->result];
            const gc_node_ref_t pair =
                armHasSpace ? liftedPair(valueTypeOf(arm->result), armValue, tangentOf[arm->result])
                            : copyOf[arm->result];
            transaction.edit().setRegionResult(liftedRegion[armRegion], pair);
            transaction.edit().setInsertRegion(0);
            armResults.push_back(pair);
            // The handle keeps its own arm table: the close reads it, so the result is
            // recorded where the close will look for it, not only in this vector.
            branchOfPick.at(ref).setArmResult(liftedRegion[armRegion], pair);
        }
        if (!complete) {
            break;
        }
        // The close: the type the arms write, the condition that chooses, the arm count. The
        // arms' results were written into the Join here, one per arm, in arm order.
        branchOfPick.at(ref).finishBranch(joinTypeOfPick.at(ref), condition);
    }
    if (!complete) {
        if (refusal.stop.construct.empty()) {
            // Nothing named why the lift stopped inside a branch, and an empty refusal prints
            // as `jvp has no forward transform for this function`, which says nothing about
            // this one. The construct is the branch; the reason is the arm the walk could not
            // build.
            refusal.stop.construct = "a branch the forward lift could not rebuild";
            refusal.stop.why = branchGiveUp.empty() ? std::string(
                                                          "the walk stopped before the arms of "
                                                          "the branch were built")
                                                    : branchGiveUp;
        }
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Branch)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Branch));
        discardBranches();
        return fail(refusal);
    }
    for (gc_node_ref_t ref = 0; complete && ref < function.nodeCount(); ++ref) {
        const rt::GCNode *node = nodeOf(function, ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Loop) {
            continue;
        }
        const gc_node_ref_t loopCopy = copyOf[ref];
        if (loopCopy == rt::kInvalidNodeRef) {
            complete = false;
            break;
        }
        // The statements the loop waits for (a write of a module variable, a print written
        // before it): the copy waits for the copies of the same nodes in the same kinds, or the
        // loop runs and they never do -- an effect nobody reads is dropped at run time without
        // its place on the chain.
        {
            std::vector<gc_node_ref_t> order, sync;
            for (const camel::graph::NodeRef pred :
                 function.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
                if (pred < function.nodeCount() && copied[pred]) {
                    order.push_back(copyOf[pred]);
                }
            }
            for (const camel::graph::NodeRef pred :
                 function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                if (pred < function.nodeCount() && copied[pred]) {
                    sync.push_back(copyOf[pred]);
                }
            }
            if (!order.empty()) {
                transaction.edit().setOrderInputs(loopCopy, order);
            }
            if (!sync.empty()) {
                transaction.edit().setSyncInputs(loopCopy, sync);
            }
            const camel::graph::NodeRef chainPrev = function.view().chainPrevOf(ref);
            if (chainPrev != camel::graph::kNoNode && chainPrev < function.nodeCount() &&
                copied[chainPrev]) {
                transaction.edit().setChainPrev(loopCopy, copyOf[chainPrev]);
            }
        }
        // How many values this loop collects into arrays each round: the shape of its value and
        // of its body's result (`LoopView::collectionCount`). Read here as well as in the walk,
        // from the one node, so the two readings are the same reading.
        const rt::GCLoopBody *read = nodeBodyOrNull<rt::GCLoopBody>(function, ref);
        rt::GCLoopBody body{};
        if (read != nullptr) {
            body = *read;
        }
        const size_t stateCount    = loopStateCountOf(ref, body);
        const bool terminalMode    = terminalLoops.find(ref) != terminalLoops.end();
        const bool liftCollections = !terminalMode && loopLiftsCollections(ref, body, stateCount);
        // The body region comes first: its result is the pair the state becomes, and the loop
        // node's *first with-input* is that same result (LoopView::bodyResult reads it there),
        // so it has to be the pair and not the copy of the old exit.
        gc_node_ref_t newState = rt::kInvalidNodeRef;
        for (uint32_t r = 1; r < function.regionCount(); ++r) {
            const rt::GCRegion *part = function.region(r);
            if (part == nullptr || part->owner != ref || part->kind != rt::GCRegionKind::LoopBody) {
                continue;
            }
            transaction.edit().setRegionOwner(liftedRegion[r], loopCopy, part->index);
            std::vector<gc_node_ref_t> ports;
            for (gc_node_ref_t port : function.regionPorts(r)) {
                if (port >= function.nodeCount() || !copied[port]) {
                    complete   = false;
                    loopGiveUp = "a port of the loop's body has no lifted copy";
                    break;
                }
                ports.push_back(copyOf[port]);
            }
            if (!complete) {
                break;
            }
            if (!ports.empty()) {
                transaction.edit().setRegionPorts(liftedRegion[r], ports);
            }
            const gc_node_ref_t exit = part->result;
            if (exit == rt::kInvalidNodeRef || !copied[exit]) {
                complete   = false;
                loopGiveUp = "the body's result has no lifted copy";
                break;
            }
            transaction.edit().setInsertRegion(liftedRegion[r]);
            // The body's result may be a **gate** rather than the value itself: a statement of the
            // body -- a print among them -- is a statement because it sits on the order that hands
            // the round's state on, and that order is the effect. The walk reads a gate as what it
            // forwards (`reinterp_walk` skips the node: "a gate only forwards"), so the pair is
            // made from that value, and the gate is rebuilt over the pair with the same waits
            // (`addCopiedGate`). That is what keeps the effect where the design puts it: it runs
            // once per round, in the lifted forward half, and no tangent is made for it -- dropping
            // the gate instead would run a statement nobody wrote, or none at all.
            const gc_node_ref_t exitValue = rt::valueBehindGates(function, exit);
            const bool exitIsAGate        = exitValue != exit;
            const auto liftTheBodyState   = [&](gc_node_ref_t value) -> gc_node_ref_t {
                if (body.collectionCount == 0 && stateCount == 1) {
                    // A loop that collects nothing and carries one state yields that state and
                    // nothing else, so its body's result *is* the value: the exit becomes the pair
                    // of it and its tangent, which is the path this lift has always taken.
                    if (tangentOf[value] == rt::kInvalidNodeRef) {
                        // A state whose type has **no tangent space** -- the loop over a range
                        // keeps its iterator in the state -- has no pair: its lifted value is the
                        // value, which is what the loop node's own value type already says
                        // (`liftedLoopValueType`, read in the walk). Without this the body's exit
                        // has no tangent to pair it with and the whole loop was refused, which is
                        // how a range loop's `jvp` gave no answer at all.
                        if (valueTypeOf(value) != nullptr &&
                            !camel::core::tangentSpaceOf(valueTypeOf(value)).hasSpace()) {
                            return copyOf[value];
                        }
                        return rt::kInvalidNodeRef;
                    }
                    return liftedPair(valueTypeOf(value), copyOf[value], tangentOf[value]);
                }
                // More than one state, or a tape: the body yields `Tuple(next state…, value per
                // collection slot)`, the state part is lifted component by component and the
                // collection parts are spliced back as they are -- the same split the loop's
                // own value type went through (`liftedLoopValueType`). Both halves are written,
                // or neither is: a body yielding the pairs while the node's type still says
                // `Tuple(state, array)` is a graph that builds and fails only at run time.
                return liftedLoopBodyResult(
                    value,
                    body.collectionCount,
                    stateCount,
                    liftCollections);
            };
            newState = liftTheBodyState(exitValue);
            if (newState != rt::kInvalidNodeRef && exitIsAGate) {
                // The gate forwards what the loop body actually yields, which for a loop with
                // collection slots is the flat lifted tuple `(state pairs…, values…, tangents…)`
                // and not the pair of the original tuple. Its type is the type the lifted result
                // was given, the same rule `newState` was made by; pairing the original value
                // type again would invent a nested pair the result does not have.
                Type *gateType = transaction.edit().node(newState)->header.dataType;
                if (gateType == nullptr) {
                    gateType = valueTypeOf(exitValue);
                }
                newState = addCopiedGate(exit, gateType, newState);
            }
            if (newState == rt::kInvalidNodeRef && exitIsAGate && complete) {
                loopGiveUp = "the gate that hands the round's state on has no lifted copy";
            }

            if (newState == rt::kInvalidNodeRef) {
                // The reason the walk gave up is the one worth printing: a `complete` that is
                // already false carries why (a port, a result, a nested lift), and this node's own
                // shape is only the fallback for a state nothing above explained.
                complete = false;
                if (loopGiveUp == nullptr) {
                    loopGiveUp = "the next round's state has no lifted form";
                }
                break;
            }
            transaction.edit().setRegionResult(liftedRegion[r], newState);
            transaction.edit().setInsertRegion(0);
        }
        // A loop the source program wrote with a `while` also states a **condition**, in a
        // region of its own that the lifted loop owns in the same way and the same place. Its
        // ports are the loop's states, made before the walk like the body's: the pair for a
        // state that carries a tangent, the plain value for one that does not, and a read of
        // a pair goes through the value half the walk registered for the port. A condition is
        // a test on the values, so it decides the rounds from the values alone: lifting the
        // loop does not change how many there are.
        for (uint32_t r = 1; r < function.regionCount(); ++r) {
            const rt::GCRegion *part = function.region(r);
            if (part == nullptr || part->owner != ref || part->kind != rt::GCRegionKind::LoopCond) {
                continue;
            }
            std::vector<gc_node_ref_t> ports;
            for (gc_node_ref_t port : function.regionPorts(r)) {
                if (port >= function.nodeCount() || !copied[port]) {
                    complete   = false;
                    loopGiveUp = "a port of the loop's condition has no lifted copy";
                    break;
                }
                ports.push_back(copyOf[port]);
            }
            if (!complete) {
                break;
            }
            transaction.edit().setRegionOwner(liftedRegion[r], loopCopy, part->index);
            if (!ports.empty()) {
                transaction.edit().setRegionPorts(liftedRegion[r], ports);
            }
            if (part->result == rt::kInvalidNodeRef || !copied[part->result]) {
                complete   = false;
                loopGiveUp = "the walk stopped inside the loop";
                break;
            }
            transaction.edit().setRegionResult(liftedRegion[r], copyOf[part->result]);
        }
        if (!complete || newState == rt::kInvalidNodeRef) {
            // As above: what the walk already said it could not do is the reading worth printing,
            // and this node's own shape is only the fallback for a state nothing above explained.
            complete = false;
            if (loopGiveUp == nullptr) {
                loopGiveUp = "the next round's state has no lifted form";
            }
            break;
        }
        std::vector<gc_node_ref_t> loopInputs;
        // The values a loop starts from are those of the place the loop sits in: a state
        // pair's value reads the state the round carries, so a loop inside another loop's
        // round builds its inputs in that round, not at the function's own region.
        const uint32_t loopParentRegion = function.nodeRegion(ref);
        transaction.edit().setInsertRegion(
            loopParentRegion < liftedRegion.size() ? liftedRegion[loopParentRegion] : 0);
        // The inputs are the state values and, before them, the array a `for` loop walks
        // (`LoopView::iterable` and `LoopView::initialState` name the two). The array is not a
        // state: the loop still iterates the values it was given, and no derivative flows
        // through the array itself. Pairing it would hand the loop a pair where it asks for an
        // array -- and `pairOf` pairs it once an array of floats answers `Self`, which is why
        // this one input is named instead of being left to the type. An array that *does*
        // carry a tangent is refused where it is read (below), because the element's tangent
        // has no place in this shape and answering its zero is a wrong number.
        size_t inputIndex       = 0;
        const size_t stateStart = camel::core::loopHasIterable(body.kind) ? 1 : 0;
        for (gc_node_ref_t input : function.normInputsOf(ref)) {
            if (input >= function.nodeCount() || !copied[input]) {
                complete   = false;
                loopGiveUp = "an input of the loop has no lifted copy";
                break;
            }
            const rt::GCNode *in     = nodeOf(function, input);
            const gc_node_ref_t copy = copyOf[input];
            if (inputIndex++ < stateStart) {
                // The array a `for` loop walks (`LoopView::iterable`). It is copied as it
                // stands, so the element the body is handed has no tangent -- right for a
                // sequence nobody differentiates (`[1.0, 10.0]`, whose tangent this transform
                // writes as the zero of its space) and wrong for one that carries a tangent,
                // where the element's tangent is the array's element: `jvp(f)` of
                // `f(xs) = loop s = 0.0 for e in xs do s + e` at `xs = [1.0, 2.0]` with
                // `dxs = [1.0, 1.0]` answers the value 3.0 and the tangent 0.0, where the sum
                // of the tangents is 2.0. The transform has
                // no place to put that tangent, so it says so instead of answering the zero of
                // the space: a loop over a value with a tangent is refused, and a loop over a
                // sequence stays exactly as it was.
                const gc_node_ref_t iterableTangent = tangentOf[input];
                if (liftedElementLoops.contains(ref)) {
                    // The values and their tangents, zipped: the array of the pairs the body's
                    // element port takes.
                    const gc_node_ref_t valueArray =
                        valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copy;
                    if (iterableTangent == rt::kInvalidNodeRef) {
                        complete   = false;
                        loopGiveUp = "the array the loop walks has no tangent";
                        break;
                    }
                    const auto *arrayType  = static_cast<const ArrayType *>(in->dataType());
                    Type *elementType      = const_cast<Type *>(arrayType->elemType());
                    TupleType *elementPair = pairOf(elementType);
                    Type *zippedType       = ArrayType::create(elementPair);
                    const gc_node_ref_t zipped = transaction.edit().addOperNode(
                        zippedType,
                        nullptr,
                        camel::core::uri::StructZip);
                    const std::array<gc_node_ref_t, 2> zipArguments{valueArray, iterableTangent};
                    transaction.edit().setNormInputs(zipped, zipArguments);
                    loopInputs.push_back(zipped);
                    continue;
                }
                if (iterableTangent != rt::kInvalidNodeRef && !zeroMade.contains(iterableTangent)) {
                    refusal.stop.origin =
                        static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                    refusal.stop.construct = "a loop over a value that has a tangent";
                    refusal.stop.why =
                        "the element the loop hands its body has the tangent of the array's "
                        "element, and no tangent of an element is carried";
                    return false;
                }
                loopInputs.push_back(copy);
                continue;
            }
            if (in != nullptr && interiorPairOf(in->dataType()) != nullptr) {
                if (tangentOf[input] == rt::kInvalidNodeRef) {
                    complete   = false;
                    loopGiveUp = "the state has no lifted pair (no tangent)";
                    break;
                }
                // A loop's state input is the pair of the value it starts from and that
                // value's tangent.  A state the round carries is copied as its pair, so the
                // value half is the half the body reads, not the pair again.
                const gc_node_ref_t stateValue =
                    valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copy;
                loopInputs.push_back(liftedPair(in->dataType(), stateValue, tangentOf[input]));
            } else {
                loopInputs.push_back(copy);
            }
        }
        if (!complete) {
            break;
        }
        if (!loopInputs.empty()) {
            transaction.edit().setNormInputs(loopCopy, loopInputs);
        }
        // The first with-input is the body's result -- the new state; the rest (a round index,
        // what the body reads from outside) are copied as they are.
        std::vector<gc_node_ref_t> loopWith;
        loopWith.push_back(newState);
        const auto loopWithOriginals = function.withInputsOf(ref);
        for (size_t i = 1; i < loopWithOriginals.size(); ++i) {
            const gc_node_ref_t input = loopWithOriginals[i];
            if (input >= function.nodeCount() || !copied[input]) {
                complete   = false;
                loopGiveUp = "an input of the loop has no lifted copy";
                break;
            }
            loopWith.push_back(copyOf[input]);
        }
        if (!complete) {
            break;
        }
        transaction.edit().setWithInputs(loopCopy, loopWith);
        transaction.edit().setInsertRegion(0);
    }
    if (!complete) {
        if (refusal.stop.construct.empty()) {
            // The walk stopped inside a loop and nothing said why, so the refusal it carries is
            // empty -- and an empty refusal prints as `jvp has no forward transform for this
            // function`, which is true of every refusal and therefore says nothing about this
            // one. Name the construct here, where the loop is the only thing that failed, and
            // leave the place alone: this transform has no node of its own to point at inside
            // the loop, so the fault stays where `jvp` was called (which `jvp_operator.cpp`
            // prints, and which a plan entry pins).
            refusal.stop.construct = "a loop the forward lift could not rebuild";
            refusal.stop.why =
                loopGiveUp != nullptr ? loopGiveUp : "the walk stopped inside the loop";
        }
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Loop)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Loop));
        discardBranches();
        return fail(refusal);
    }
    const gc_node_ref_t oldValue = valueBehindGates(function, function.exitNodeRef());
    if (oldValue >= function.nodeCount() || !copied[oldValue]) {
        os << "REINTERP jvp function=" << name << " skip=" << refusalCauseName(RefusalCause::Value)
           << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Value));
        discardBranches();
        return fail(refusal);
    }
    const gc_node_ref_t chainValue = copyOf[oldValue];
    gc_node_ref_t chainTangent     = tangentOf[oldValue];
    // A loop whose value mixes states with a tangent space and states without one is carried as the
    // tuple of its members' lifts (`mixedMemberTypeOf`); the function answers the pair of that
    // value, so the exit reads the members apart: the value of each state, and the tangent of the
    // ones that have one, the zero of its own type for the others.
    if (chainTangent == rt::kInvalidNodeRef) {
        if (const std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>> parts =
                pairOfMixedLoopValue(oldValue)) {
            valueOf[oldValue]   = parts->first;
            chainTangent        = parts->second;
            tangentOf[oldValue] = chainTangent;
        }
    }
    const rt::DraftNodeHeader *chain = transaction.edit().header(chainValue);
    TupleType *exitPair              = pairOf(valueTypeOf(oldValue));
    const LiftedShape exitShape      = liftedShapeOf(valueTypeOf(oldValue));
    const bool exitClosureMoves = exitShape.type == nullptr && valueTypeOf(oldValue) != nullptr &&
                                  valueTypeOf(oldValue)->code() == TypeCode::Function &&
                                  answerClosureMoves(function);
    const bool exitIsLiftedValue =
        (exitShape.type != nullptr && !exitShape.pair) || exitClosureMoves;
    const bool alreadyLifted = chain != nullptr && exitPair != nullptr &&
                               chain->dataType == exitPair && pairIsTheCopy.contains(oldValue);
    if (chainTangent == rt::kInvalidNodeRef && !alreadyLifted && !exitIsLiftedValue) {
        // A **discrete** answer -- a comparison's `bool`, a count's `int` -- is the one shape
        // where the walk has no tangent to hand over and the answer is still the law's: the
        // user's rule gives such a value a gradient of its own type, at zero (design
        // principles 12.1, `gradientTypeOf`), while the machinery's rule gives it no tangent
        // space at all, which is why the walk copied it without one (a zero nobody read was
        // not worth a node). The pair the lifted signature promises is closed here with that
        // zero, written as the constant its own type states -- the same zero the reverse
        // transform writes for a discrete member (`camel::core::discreteZeroSlot`).
        //
        // The condition is exactly that disagreement, not "the tangent is missing": a `float`
        // whose tangent the walk failed to make is a defect, and it is still refused below.
        Type *exitValueType = valueTypeOf(oldValue);
        const bool discreteWithUserGradient =
            exitValueType != nullptr && camel::core::gradientTypeOf(exitValueType) != nullptr &&
            !camel::core::tangentSpaceOf(exitValueType).hasSpace();
        if (discreteWithUserGradient) {
            if (const std::optional<slot_t> zero = camel::core::discreteZeroSlot(exitValueType)) {
                chainTangent = transaction.edit().materializeStaticValue(*zero, exitValueType, 0);
            }
        }
    }
    if (chainTangent == rt::kInvalidNodeRef && !alreadyLifted && !exitIsLiftedValue) {
        os << "REINTERP jvp function=" << name
           << " skip=" << refusalCauseName(RefusalCause::Tangent) << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Tangent));
        discardBranches();
        return fail(refusal);
    }
    const rt::GCNode *exitSource = nodeOf(function, oldValue);
    const bool exitIsApplication =
        exitSource != nullptr &&
        (exitSource->kind == rt::GCNodeKind::Call || exitSource->kind == rt::GCNodeKind::Func ||
         implCalleeAt.contains(oldValue));
    const bool hydrateExitPair = alreadyLifted && exitIsApplication &&
                                 valueOf[oldValue] != rt::kInvalidNodeRef &&
                                 tangentOf[oldValue] != rt::kInvalidNodeRef;
    const gc_node_ref_t exitValue =
        !alreadyLifted && valueOf[oldValue] != rt::kInvalidNodeRef ? valueOf[oldValue] : chainValue;
    const gc_node_ref_t exitLiftedValue =
        exitIsLiftedValue ? liftedValueOf(oldValue, valueTypeOf(oldValue)) : rt::kInvalidNodeRef;
    if (exitIsLiftedValue && exitLiftedValue == rt::kInvalidNodeRef) {
        discardBranches();
        return fail(refusal);
    }
    const gc_node_ref_t out =
        exitIsLiftedValue
            ? exitLiftedValue
            : (hydrateExitPair
                   ? liftedPair(valueTypeOf(oldValue), valueOf[oldValue], tangentOf[oldValue])
                   : (alreadyLifted ? chainValue
                                    : liftedPair(valueTypeOf(oldValue), exitValue, chainTangent)));
    gc_node_ref_t exit               = out;
    const gc_node_ref_t originalExit = function.exitNodeRef();
    if (originalExit < function.nodeCount() && nodeOf(function, originalExit) != nullptr &&
        nodeOf(function, originalExit)->kind == rt::GCNodeKind::Gate) {
        Type *gateType =
            exitShape.type != nullptr
                ? exitShape.type
                : (exitPair != nullptr ? static_cast<Type *>(exitPair) : valueTypeOf(oldValue));
        // The same order the original exit gate carried, in the same kinds (`copyGateOrder`).
        // Its waits are what keeps a `sync` block's effect -- a print among them -- from being
        // dropped as an effect whose result nobody reads; an order that could not be copied is
        // a body this lift will not run in an order nobody wrote.
        const gc_node_ref_t gate = addCopiedGate(originalExit, gateType, out);
        if (gate == rt::kInvalidNodeRef) {
            discardBranches();
            return fail(refusal);
        }
        exit = gate;
    }
    transaction.edit().setExitNode(exit);
    transaction.edit().setOutputNode(exit);
    transaction.edit().setReturnNode(exit, rt::GCReturnKind::Self);
    std::string rules;
    for (const std::string &rule : usedRules) {
        rules += (rules.empty() ? "" : ",") + rule;
    }
    os << "REINTERP jvp function=" << name << " graph="
       << rt::toValue(member)
       // The graph the lift was asked about. A run-time lift knows it -- it is the callee graph
       // the call named -- and prints its id there. A build-time lift does not and cannot: the
       // callee's runtime id is handed out when the program is encoded, which is after this
       // build, and a number here would read as the id of some graph. So the reading is a word
       // for "not assigned yet" rather than a number that looks like an answer.
       << " lineage="
       << (rt::isValid(source) ? std::to_string(rt::toValue(source)) : std::string("unassigned"))
       << " type=" << signature->toString() << " nodes=" << function.nodeCount()
       << " kinds=" << copiedKinds << '/' << seenKinds
       << " exit=Tuple{chain,tangent} tangent=computed source=ruleset rules="
       << (rules.empty() ? "-" : rules) << '\n';
    os << "REINTERP jvp built graph=" << rt::toValue(member)
       << " nodes=" << transaction.edit().nodeCount() << " exit=" << exit
       << " regions=" << transaction.edit().regionCount() << " function=" << name << '\n';
    for (auto &entry : branchOfPick) {
        if (entry.second.state() == rt::BranchState::Open) {
            discardBranches();
            return fail(refusal);
        }
    }
    return true;
}

/// Whether `callee`'s body names `callee` itself: a function that calls itself has no finite body
/// to stand in its caller's, so a call whose answer it makes and its caller calls is refused by
/// name instead (`inlinedAnswerCallsOf`).
bool answersItself(const rt::GCGraph &callee, const rt::Program *program) {
    if (program == nullptr) {
        return false;
    }
    for (gc_node_ref_t node = 0; node < callee.nodeCount(); ++node) {
        const rt::GCNode *face = callee.node(node);
        if (face != nullptr && face->kind == rt::GCNodeKind::Func &&
            calleeGraphOf(callee, program, node) == &callee) {
            return true;
        }
    }
    return false;
}

/// The name a reader knows a callee by: the source graph its lift came from when it is a lifted
/// graph, so the reader is told `build` and not `jvp_of_build`.
std::string answersNameOf(const rt::GCGraph &callee, const rt::Program *program) {
    const rt::GraphId from = callee.lineage();
    if (rt::isValid(from) && program != nullptr) {
        if (const rt::GCGraph *const source = program->graph(from); source != nullptr) {
            return std::string(source->name());
        }
    }
    return std::string(callee.name());
}

std::vector<bool>
movingValuesOf(const rt::GCGraph &function, const std::function<bool(gc_node_ref_t)> &portMoves) {
    std::vector<bool> moves(function.nodeCount(), false);
    const std::vector<gc_node_ref_t> order = dependencyOrderOf(function);
    std::vector<size_t> rankOf(function.nodeCount(), 0);
    for (size_t at = 0; at < order.size(); ++at) {
        rankOf[order[at]] = at;
    }
    std::unordered_set<gc_node_ref_t> movingPorts;
    if (!portMoves) {
        for (const gc_node_ref_t port : function.normPorts()) {
            movingPorts.insert(port);
        }
    }
    for (const gc_node_ref_t ref : order) {
        if (function.node(ref) == nullptr) {
            continue;
        }
        if (nodeCaseOf(function, ref) == NodeCase::Port) {
            moves[ref] = portMoves ? portMoves(ref) : movingPorts.contains(ref);
            continue;
        }
        const auto reads = [&](std::span<const gc_node_ref_t> inputs) {
            for (gc_node_ref_t input : inputs) {
                if (input < function.nodeCount() && rankOf[input] < rankOf[ref] && moves[input]) {
                    return true;
                }
            }
            return false;
        };
        bool moves_ = reads(function.normInputsOf(ref)) || reads(function.withInputsOf(ref));
        for (const camel::graph::NodeRef edge :
             function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            moves_ = moves_ ||
                     (edge < function.nodeCount() && rankOf[edge] < rankOf[ref] && moves[edge]);
        }
        moves[ref] = moves_;
    }
    return moves;
}

bool answerClosureMoves(const rt::GCGraph &function) {
    if (function.funcType() == nullptr || function.funcType()->exitType() == nullptr ||
        function.funcType()->exitType()->code() != TypeCode::Function) {
        return false;
    }
    const std::optional<rt::BindPayload> bound = rt::bindOf(function, function.exitNodeRef());
    if (!bound.has_value()) {
        return false;
    }
    const std::vector<bool> moves = movingValuesOf(function);
    for (const gc_node_ref_t capture : bound->captures) {
        if (capture < moves.size() && moves[capture]) {
            return true;
        }
    }
    return false;
}

/// One call whose answer is a function value that the same body calls, where the value comes from a
/// function the program holds, and the callee graph that answers it.
struct AnswerCallSite {
    gc_node_ref_t answer      = rt::kInvalidNodeRef;
    gc_node_ref_t call        = rt::kInvalidNodeRef;
    const rt::GCGraph *callee = nullptr;
};

/// The calls in `function` whose answer is a function value that the same body calls, when the
/// value comes from a graph the program holds (`Func` node naming a callee whose exit answers a
/// function) and something the call reads moves (`movingValuesOf`): the closure the callee's body
/// made is then a value the call lands on with a direction, and the lift has no forward transform
/// to read the call through it by (the answer is a closure of no ordinary parameter, for which
/// the lift law names no lifted self).
std::vector<AnswerCallSite> answerCallsOf(
    const rt::GCGraph &function, const rt::Program *program, const std::vector<bool> &moves) {
    std::vector<AnswerCallSite> sites;
    if (program == nullptr || function.funcType() == nullptr) {
        return sites;
    }
    std::unordered_set<gc_node_ref_t> calledAnswers;
    for (gc_node_ref_t call = 0; call < function.nodeCount(); ++call) {
        const rt::GCNode *face = function.node(call);
        if (face == nullptr || face->kind != rt::GCNodeKind::Call) {
            continue;
        }
        const std::span<const gc_node_ref_t> with = function.withInputsOf(call);
        if (with.empty()) {
            continue;
        }
        const gc_node_ref_t answer = with.front();
        if (answer >= function.nodeCount() || answer >= moves.size() || !moves[answer]) {
            continue;
        }
        const rt::GCNode *answerFace = function.node(answer);
        if (answerFace == nullptr || answerFace->kind != rt::GCNodeKind::Func ||
            answerFace->dataType() == nullptr ||
            answerFace->dataType()->code() != TypeCode::Function) {
            continue;
        }
        const rt::GCGraph *callee = calleeGraphOf(function, program, answer);
        if (callee == nullptr || callee == &function || callee->funcType() == nullptr ||
            callee->funcType()->exitType() == nullptr ||
            callee->funcType()->exitType()->code() != TypeCode::Function) {
            continue;
        }
        calledAnswers.insert(answer);
        sites.push_back(AnswerCallSite{answer, call, callee});
    }
    // A closure answer that is not called in this body but handed to something else -- captured by
    // another closure the body makes, stored in a struct, an array, or passed to another callee --
    // is a value the lift has to rebuild from its captures: an answer call left standing is an
    // opaque function value, and its captures' directions have nowhere to enter the lift through.
    // Inline it at the node that answers it exactly as a called answer is inlined, so the closure
    // becomes one the body made (`Bind`), whose captures this lift reads like any other.
    for (gc_node_ref_t answer = 0; answer < function.nodeCount(); ++answer) {
        if (calledAnswers.contains(answer) || answer >= moves.size()) {
            continue;
        }
        const rt::GCNode *answerFace = function.node(answer);
        if (answerFace == nullptr || answerFace->kind != rt::GCNodeKind::Func ||
            answerFace->dataType() == nullptr ||
            answerFace->dataType()->code() != TypeCode::Function) {
            continue;
        }
        const rt::GCGraph *callee = calleeGraphOf(function, program, answer);
        if (callee == nullptr || callee == &function || callee->funcType() == nullptr ||
            callee->funcType()->exitType() == nullptr ||
            callee->funcType()->exitType()->code() != TypeCode::Function ||
            callee->funcType()->exitType() != answerFace->dataType()) {
            continue;
        }
        if (!answerClosureMoves(*callee)) {
            continue;
        }
        sites.push_back(AnswerCallSite{answer, answer, callee});
    }
    return sites;
}

/// A copy of `function` with every call whose answer is a function value that the same body calls
/// inlined at the node that answers it (`inlineCallableInDraft`, the splice the optimizer and the
/// layer inlining share): the lift then reads a body that calls the closure `Bind` the answer is,
/// like any closure the body made, and not a call whose answer it can only carry as a value. An
/// answer that is only passed out stays a call. `graph` is null when there is no such call;
/// `refused` names a callee whose answer cannot be inlined: one that calls itself, or a body the
/// splice does not copy.
struct AnswerBody {
    rt::ProgramHold program;
    const rt::GCGraph *graph = nullptr;
    std::string refused;
    bool recursive                    = false;
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
};

AnswerBody inlinedAnswerCallsOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    AnswerBody made;
    if (context == nullptr || program == nullptr || function.funcType() == nullptr) {
        return made;
    }
    const std::vector<AnswerCallSite> sites =
        answerCallsOf(function, program, movingValuesOf(function));
    if (sites.empty()) {
        return made;
    }
    const auto refuse = [&](const AnswerCallSite &site, bool recursive) {
        made.refused   = answersNameOf(*site.callee, program);
        made.recursive = recursive;
        made.origin    = static_cast<camel::source::origin_id_t>(function.nodeOrigin(site.call));
    };
    for (const AnswerCallSite &site : sites) {
        if (answersItself(*site.callee, program)) {
            refuse(site, true);
            return made;
        }
    }
    rt::RuntimeGraphDraftSession session(context, program, const_cast<rt::GCGraph *>(&function));
    rt::GraphBuildSession build(context, program);
    const rt::GraphId member = build.declare(
        std::string(function.name()),
        const_cast<FunctionType *>(function.funcType()));
    rt::GraphTransaction &transaction      = build.create(member);
    const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &function);
    if (cloned.exitNode == rt::kInvalidNodeRef) {
        refuse(sites.front(), false);
        return made;
    }
    {
        auto &draft = transaction.edit();
        draft.setDeclarationFacts(function.declarationFacts());
    }
    for (const AnswerCallSite &site : sites) {
        if (site.answer >= cloned.sourceToCloned.size()) {
            refuse(site, false);
            return made;
        }
        const gc_node_ref_t answer = cloned.sourceToCloned[site.answer];
        if (answer == rt::kInvalidNodeRef) {
            refuse(site, false);
            return made;
        }
        const rt::DraftInlineResult splice =
            rt::inlineCallableInDraft(session, transaction, answer);
        if (splice.valueExit == rt::kInvalidNodeRef) {
            refuse(site, false);
            return made;
        }
    }
    build.adopt(session.work());
    build.commit();
    made.graph   = build.graph(member);
    made.program = rt::ProgramHold(*context, build.program());
    return made;
}

bool liftGraph(
    LiftState &state, const camel::runtime::GCGraph &function, std::string_view name,
    camel::runtime::GraphId source, camel::runtime::GraphId member, std::ostream &os,
    JvpGraph &refusal, uint32_t movingWith, bool helpersInlined, const ::Function *closure,
    const ::Function *codeValue, bool answersInlined, const FlattenedClosure *flatten) {
    // The program the graph being lifted belongs to is the one its references (a callee graph, a
    // closed-over function value code) resolve in: the lift of a graph the run time built for a
    // captured function value reads the program that value names, not the one the lift started
    // in. The rule graph and the family stay the build own (`state.program()`).
    const camel::runtime::Program *ownProgram = state.program();
    if (codeValue != nullptr && codeValue->graph() != nullptr && state.context != nullptr) {
        if (const camel::runtime::Program *owner =
                camel::core::context::ContextRuntimeFacts(*state.context)
                    .programOfRuntimeGraphForFacts(*codeValue->graph(), codeValue->envTable());
            owner != nullptr) {
            ownProgram = owner;
        }
    }
    // A closure the lift is made over with flattened captures (`FlattenedClosure`) is lifted as its
    // code stands: a rewrite of the body (an inlined answer, a loop form) changes which ports the
    // code's captures are, and the flatten names the capture each slot stands for by its place in
    // the code's closure layout.
    // A call whose answer is a function value the same body calls: the body is lifted as the body
    // the answer closure is called in (`inlinedAnswerCallsOf`), so the call is a call through the
    // closure the callee's body made, like any closure this body made, and the lift reads it by
    // the closure rule. An answer that is only passed out stays a call; a callee that calls itself,
    // or whose body the splice does not copy, is refused here, by name.
    if (!answersInlined && flatten == nullptr) {
        AnswerBody inlined = inlinedAnswerCallsOf(state.context, ownProgram, function);
        if (!inlined.refused.empty()) {
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            refusal.stop.origin    = inlined.origin;
            refusal.stop.construct = "a call through a function value";
            refusal.stop.why       = inlined.recursive
                                         ? std::format(
                                               "`{}` answers a function value that this body "
                                               "calls, and its body calls itself, so there is no "
                                               "finite body to stand at the call of the answer and "
                                               "the closure it answers has no forward transform of "
                                               "its own; write the recursion in a function whose "
                                               "answer is called outside the body that calls it",
                                               inlined.refused)
                                         : std::format(
                                               "`{}` answers a function value that this body "
                                               "calls, and its body cannot be copied into this body "
                                               "to inline the call, so the closure it answers has "
                                               "no forward transform of its own",
                                               inlined.refused);
            return fail(refusal);
        }
        if (inlined.graph != nullptr) {
            os << "REINTERP jvp function=" << name << " answers=inlined\n";
            const rt::GCGraph &body = *inlined.graph;
            // The bodies the splice copied and the graphs it specialized for the spliced call
            // (`inlineCallableInDraft`) are the inliner's program's; the lift reads its source's
            // callees in its own program, so the copies are made visible there first
            // (`GraphDraftGroup::adopt`).
            state.session.adopt(*inlined.program);
            state.loopForms.push_back(std::move(inlined.program));
            return liftGraph(
                state,
                body,
                name,
                source,
                member,
                os,
                refusal,
                movingWith,
                helpersInlined,
                closure,
                codeValue,
                true);
        }
    }
    // A function with a `var` parameter answers its result and then the final value of each such
    // parameter, which the caller rebinds. The lifted signature is the pair of the declared result,
    // so the lift would answer a different shape than the graph, and the type a gradient function
    // would have to carry for the caller's variable to be rebound (a parameter pack with its `var`
    // flags) is not written yet: it is refused here, by name.
    if (const FunctionType *declared = function.funcType()) {
        for (size_t i = 0; i < declared->normTypesCount(); ++i) {
            if (declared->normIsVarAt(i)) {
                refusal.stop.construct = "a `var` parameter";
                refusal.stop.why       = std::format(
                    "`{}` writes its parameter {} back to the caller, so its answer is the result "
                    "and the parameter's final value, and a gradient function does not carry "
                    "that variable to rebind",
                    function.name(),
                    i);
                os << "REINTERP jvp function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Signature) << '\n';
                noteRefusal(RefusalReading("jvp", name, RefusalCause::Signature));
                return fail(refusal);
            }
        }
    }
    // A tail-recursive function is lifted as the loop it is: the loop form computes the same
    // function and is what the cut and the transposition know how to walk.
    if (TailLoop loopForm =
            flatten != nullptr ? TailLoop{} : tailLoopOf(state.context, ownProgram, function);
        loopForm.graph != nullptr) {
        os << "REINTERP jvp function=" << name << " tail=loop states=" << loopForm.states
           << " invariants=" << loopForm.invariants << '\n';
        const camel::runtime::GCGraph &loop = *loopForm.graph;
        state.loopForms.push_back(std::move(loopForm.program));
        return liftGraph(
            state,
            loop,
            name,
            source,
            member,
            os,
            refusal,
            movingWith,
            false,
            closure,
            codeValue,
            answersInlined);
    } else if (!loopForm.why.empty() && function.regionCount() > 1) {
        os << "REINTERP jvp function=" << name << " tail=no why=" << loopForm.why << '\n';
    }
    // A function that calls itself more than once in one call is a tree recursion (design
    // principles, "tree recursion"): its tangent is a tree of the same size as its calls, and a
    // tail loop cannot be made of it. It is refused by that name, so the reason is not read off
    // whatever the walk happened to stop at.
    {
        // The calls one run of the body makes, counted by region: the calls in a region, and for
        // each branch in it the arm that makes the most (only one arm runs). A loop body counts as
        // it stands.
        std::vector<size_t> direct(function.regionCount(), 0);
        camel::runtime::gc_node_ref_t lastCall = camel::runtime::kInvalidNodeRef;
        for (camel::runtime::gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            const camel::runtime::GCNode *at = function.node(ref);
            if (at == nullptr || (at->kind != camel::runtime::GCNodeKind::Func &&
                                  at->kind != camel::runtime::GCNodeKind::Call)) {
                continue;
            }
            camel::runtime::GraphId directCallee = camel::runtime::kInvalidGraphId;
            if (at->kind == camel::runtime::GCNodeKind::Func) {
                const camel::runtime::GCGraph *callee = calleeGraphOf(function, ownProgram, ref);
                directCallee = callee != nullptr ? callee->id() : function.calleeIdOf(ref);
            }
            if (directCallee == source) {
                const size_t region = function.nodeRegion(ref);
                if (region < direct.size()) {
                    ++direct[region];
                }
                lastCall = ref;
            }
        }
        const std::function<size_t(uint32_t)> executed = [&](uint32_t region) -> size_t {
            size_t total = direct[region];
            std::unordered_map<uint32_t, size_t> bestArmOf;
            for (uint32_t r = 1; r < function.regionCount(); ++r) {
                const camel::runtime::GCRegion *child = function.region(r);
                if (child == nullptr || child->parent != region) {
                    continue;
                }
                const size_t inside = executed(r);
                if (child->kind == camel::runtime::GCRegionKind::Arm) {
                    size_t &best = bestArmOf[child->owner];
                    best         = std::max(best, inside);
                } else {
                    total += inside;
                }
            }
            for (const auto &[owner, best] : bestArmOf) {
                (void)owner;
                total += best;
            }
            return total;
        };
        const size_t selfCalls = lastCall == camel::runtime::kInvalidNodeRef ? 0 : executed(0);
        if (selfCalls >= 2) {
            refusal.stop.origin =
                static_cast<camel::source::origin_id_t>(function.nodeOrigin(lastCall));
            refusal.stop.construct = "a tree recursion";
            refusal.stop.why       = std::format(
                "`{}` calls itself {} times in one call, so its derivative is a tree of as many "
                "calls and has no loop form to walk: a tree recursion is not differentiated",
                std::string(function.name())
                    .substr(0, std::string(function.name()).find("__first_with_as_param")),
                selfCalls);
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
            return false;
        }
    }
    // A branch arm or a loop round holds no call to a helper function: the arithmetic of the helper
    // stands in the arm or the round, as the same arithmetic written there would
    // (`inlinedHelpersOf`). The lift of a body whose helpers were just inlined does not inline them
    // again: the flag says so, not the graph's name.
    if (TailLoop inlined =
            helpersInlined ? TailLoop{} : inlinedHelpersOf(state.context, ownProgram, function);
        inlined.graph != nullptr) {
        os << "REINTERP jvp function=" << name << " helpers=inlined\n";
        const camel::runtime::GCGraph &body = *inlined.graph;
        // The body was copied into the inliner's program, and the calls it still reads are the
        // inliner's graphs: make them visible where the lift reads its callees
        // (`GraphDraftGroup::adopt`).
        state.session.adopt(*inlined.program);
        state.loopForms.push_back(std::move(inlined.program));
        return liftGraph(
            state,
            body,
            name,
            source,
            member,
            os,
            refusal,
            movingWith,
            true,
            closure,
            codeValue,
            answersInlined,
            flatten);
    }
    // The one lifted signature: `f`'s `with` list stays its own in every lift, so the graph a
    // callee gets and the type a call site fills in are the same list.
    FunctionType *const sourceType = function.funcType();
    FunctionType *signature = liftSignature(sourceType, movingWith, answerClosureMoves(function));
    if (signature == nullptr) {
        // A graph with no lift of its own is refused **here**, and the refusal says so. What the
        // transform refused, it says (`readings.h`), and a caller one level up must not be handed
        // an empty refusal: `liftFuncValue` keeps what it is given, and an empty one reaches the
        // kernel as "this function has no forward transform", with no place, no cause and no
        // reading. The shape that first needed this is the loop operator `prelude::__iter__`, whose
        // answer is a stream: a function with no lift of its own sat in the body of a function that
        // has one, and the whole body was reported as unreadable -- the red case's own fault named
        // the caller's line and nothing else.
        //
        // The place is the refused graph's last node, its exit, because that is the line the graph
        // is written on (`operator for(r: Range)`'s `return`): a reader who asked `jvp` about their
        // own function has to be told which of its callees refused, not only that something did.
        os << "REINTERP jvp function=" << name
           << " skip=" << refusalCauseName(RefusalCause::Signature) << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Signature));
        JvpGraph refused;
        if (function.nodeCount() > 0) {
            refused.stop.origin = static_cast<camel::source::origin_id_t>(
                function.nodeOrigin(function.nodeCount() - 1));
        }
        refused.stop.construct = "a function whose result has no tangent space";
        refused.stop.why       = std::format(
            "`{}` answers a value with no tangent space, so it has no forward transform of its own",
            name);
        return fail(refusal, std::move(refused));
    }
    if (rt::isValid(source)) {
        // The call site fills its arguments in from this: the order and the length of the value
        // half are what `liftSignature` decided, and nothing else has to know them.
        state.calleeTypes[calleeKey(source, movingWith)] = signature;
    }
    JvpLift lift(
        state,
        function,
        name,
        source,
        member,
        os,
        refusal,
        movingWith,
        sourceType,
        signature,
        closure,
        codeValue,
        flatten);
    return lift.run();
}

} // namespace

namespace {

/// Whether an operator wrapper graph is a transform whose call this lift must leave in place:
/// `transforms::jvp<F>` is the operator's own wrapper (its body is the `transforms:reinterp`
/// reading of `F`), and a call to it is not a known function value the lift can specialize away.
bool liftLeavesTransformWrapper(const camel::runtime::GCGraph &graph) {
    for (camel::runtime::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const camel::runtime::GCNode *const node = graph.node(ref);
        if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Oper) {
            continue;
        }
        if (const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(ref);
            body != nullptr && body->uri() == "transforms:reinterp") {
            return true;
        }
    }
    return false;
}

/// Whether any actual of a call has function type. A call whose actuals hold no function value
/// has nothing the closure-bound specialization can bind, and is left to the direct path.
bool hasFunctionTypedActual(
    const camel::runtime::GraphTransaction &transaction, camel::runtime::gc_node_ref_t callRef) {
    const camel::runtime::GraphDraft &draft = transaction.graph();
    const auto isFunction                   = [&](camel::runtime::gc_node_ref_t actual) {
        const auto *node = draft.header(actual);
        return node != nullptr && node->dataType != nullptr &&
               node->dataType->code() == camel::core::type::TypeCode::Function;
    };
    for (const camel::runtime::gc_node_ref_t actual : draft.normInputsOf(callRef)) {
        if (isFunction(actual)) {
            return true;
        }
    }
    for (const camel::runtime::gc_node_ref_t actual : draft.withInputsOf(callRef)) {
        if (isFunction(actual)) {
            return true;
        }
    }
    return false;
}

/// A working copy of `function` with every call of its body that passes a known function value
/// specialized once, and the Function value over that copy. The source function and its callers
/// stay as they are (design principles 11.3): the copy is what the lift walks, so the lift sees
/// the specialized callee graph at the call (a new graph id, which its `(calleeId, moving)` cache
/// already separates). A call of a transform wrapper is left in place: the lift reads the wrapper's
/// argument, it does not evaluate the transform.
std::optional<JvpGraph> specializeKnownFunctionCallsBeforeLift(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family, bool movingCaptures,
    uint32_t movingWith, const std::function<JvpGraph(const ::Function *)> &liftPrepared) {
    camel::runtime::RuntimeGraphDraftSession session(context, *function);
    camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
    camel::runtime::GraphTransaction &transaction = session.rootDraft();
    const size_t count                            = transaction.graph().nodeSlotCount();
    std::vector<camel::runtime::gc_node_ref_t> calls;
    calls.reserve(count);
    for (camel::runtime::gc_node_ref_t ref = 0; ref < count; ++ref) {
        const auto *header = transaction.graph().header(ref);
        if (header != nullptr && header->kind == camel::runtime::GCNodeKind::Func) {
            calls.push_back(ref);
        }
    }
    // A function value the call passes that is known along value edges -- a static constant, a
    // closure capture, a member of a static or captured tuple -- is written as a static carrier
    // of the working copy first. The direct specialization then binds that carrier through the
    // same function-values-only entry an ordinary static constant takes; no second specialization
    // is written here. The source function and its other callers keep the original value.
    const auto replaceWithConstants = [&]() {
        const rt::GCGraph &source = *function->graph();
        auto &draft               = transaction.edit();
        for (const camel::runtime::gc_node_ref_t ref : calls) {
            if (!draft.alive(ref)) {
                continue;
            }
            std::vector<gc_node_ref_t> norm(
                draft.normInputsOf(ref).begin(),
                draft.normInputsOf(ref).end());
            std::vector<gc_node_ref_t> with(
                draft.withInputsOf(ref).begin(),
                draft.withInputsOf(ref).end());
            bool replaced      = false;
            const auto replace = [&](std::vector<gc_node_ref_t> &actuals) {
                for (gc_node_ref_t &actual : actuals) {
                    const auto *const header = draft.header(actual);
                    if (header == nullptr || header->dataType == nullptr ||
                        header->dataType->code() != TypeCode::Function) {
                        continue;
                    }
                    if (header->kind == rt::GCNodeKind::Data && header->dataIndex < 0) {
                        continue;
                    }
                    const ::Function *const known = knownFunctionValueInGraph(
                        source,
                        function->tuple(),
                        function->tupleType(),
                        actual);
                    if (known == nullptr || known->graph() == nullptr) {
                        continue;
                    }
                    const gc_node_ref_t carrier = draft.materializeBorrowedStaticValue(
                        camel::core::rtdata::toSlot<::Function *>(const_cast<::Function *>(known)),
                        header->dataType,
                        0);
                    actual   = carrier;
                    replaced = true;
                }
            };
            replace(norm);
            replace(with);
            if (replaced) {
                draft.setNormInputs(ref, norm);
                draft.setWithInputs(ref, with);
            }
        }
    };
    replaceWithConstants();
    bool specialized = false;
    os << "REINTERP prespec function=" << function->graph()->name()
       << " graph=" << rt::toValue(function->graph()->id()) << " calls=" << calls.size() << '\n';
    for (const camel::runtime::gc_node_ref_t ref : calls) {
        if (!transaction.graph().alive(ref)) {
            continue;
        }
        const camel::runtime::GCGraph *const callee = transaction.graph().calleeGraphOf(ref);
        if (callee == nullptr || liftLeavesTransformWrapper(*callee)) {
            continue;
        }
        const bool direct =
            camel::runtime::specializeDirectFuncInDraft(session, transaction, ref, true);
        const bool bound =
            !direct && hasFunctionTypedActual(transaction, ref) &&
            camel::runtime::specializeBoundFuncCallInDraft(session, transaction, ref, function);
        os << "REINTERP prespec call node=" << ref << " callee=" << callee->name()
           << " calleeGraph=" << rt::toValue(callee->id()) << " direct=" << direct
           << " bound=" << bound << '\n';
        if (direct || bound) {
            specialized                                = true;
            const camel::runtime::GCGraph *const after = transaction.graph().calleeGraphOf(ref);
            os << "REINTERP prespec specialized node=" << ref
               << " to=" << (after != nullptr ? after->name() : "none")
               << " graph=" << (after != nullptr ? rt::toValue(after->id()) : -1) << '\n';
        }
    }
    if (!specialized) {
        return std::nullopt;
    }
    const camel::runtime::Program *const specializedProgram = session.commit();
    if (specializedProgram == nullptr) {
        return std::nullopt;
    }
    const camel::runtime::GCGraph *const source     = function->graph();
    const auto committed                            = session.committedGraphs().find(source);
    camel::runtime::GCGraph *const specializedGraph = committed != session.committedGraphs().end()
                                                          ? committed->second
                                                          : specializedProgram->graph(source->id());
    if (specializedGraph == nullptr) {
        return std::nullopt;
    }
    ::Function *const specializedFunction = ::Function::createOver(
        *function,
        specializedGraph,
        camel::core::mm::autoSpace(),
        camel::runtime::holderTableOf(*specializedProgram, specializedGraph));
    return heldFunction(specializedFunction, "transforms.jvp.specialized_function", liftPrepared);
}

} // namespace

JvpGraph buildJvpGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family, bool movingCaptures,
    uint32_t movingWith) {
    if (function == nullptr || function->graph() == nullptr) {
        return JvpGraph{};
    }
    const auto buildPrepared = [&](const ::Function *prepared) {
        camel::runtime::GraphBuildSession session(
            context,
            prepared,
            camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                *prepared->graph(),
                prepared->envTable()));
        return buildJvpGraphInSession(
            context,
            session,
            *prepared->graph(),
            prepared->graph()->name(),
            prepared->graph()->id(),
            os,
            movingWith | (movingCaptures ? kMovingCaptures : 0U),
            family,
            prepared);
    };
    if (std::optional<JvpGraph> specialized = specializeKnownFunctionCallsBeforeLift(
            context,
            function,
            os,
            family,
            movingCaptures,
            movingWith,
            buildPrepared);
        specialized.has_value()) {
        return std::move(*specialized);
    }
    return buildPrepared(function);
}

JvpGraph buildJvpBoundaryGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family) {
    if (function == nullptr || function->graph() == nullptr) {
        return JvpGraph{};
    }
    const auto buildPrepared = [&](const ::Function *prepared) {
        camel::runtime::GraphBuildSession session(
            context,
            prepared,
            camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                *prepared->graph(),
                prepared->envTable()));
        return buildJvpGraphInSession(
            context,
            session,
            *prepared->graph(),
            prepared->graph()->name(),
            prepared->graph()->id(),
            os,
            0,
            family,
            prepared,
            true);
    };
    if (std::optional<JvpGraph> specialized = specializeKnownFunctionCallsBeforeLift(
            context,
            function,
            os,
            family,
            false,
            0,
            buildPrepared);
        specialized.has_value()) {
        return std::move(*specialized);
    }
    return buildPrepared(function);
}

} // namespace camel::transforms
