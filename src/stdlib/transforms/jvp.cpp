// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "jvp.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/graph.h"

#include "graph/graph_view.h"

#include "lift.h"
#include "node_operator.h"
#include "node_order.h"

#include "law_readings.h"
#include "refusal_readings.h"
#include "rule_expand.h"
#include "rule_types.h"
#include "split_internal.h"
#include "reduce_loop.h"
#include "tail_loop.h"

#include "camel/compile/gir/rule_templates.h"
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
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/utils/type.h"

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
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

namespace {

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

/// The type of the lifted *pair* of a value: `(v, dv)`, written at the value's own type, because
/// the tangent of a value is a value of its own type wherever `tangentSpaceOf` answers `Self`. Null
/// when the value has no pair this transform can write.
///
/// The question is `tangentSpaceOf`'s (design principles 9.9: what a value's tangent is belongs to
/// its type), and the answer is the value's own type -- so `jvp` of an `f32` function is pairs of
/// `f32`, not of `float`. One member of the floating family written down as if it were the family
/// is the mistake this avoids: the rule instance comes out as `mul_tangent<float>` around `f32`
/// values and the pass gives up on the edge. A second question -- *is the value a floating
/// scalar* -- is that mistake in another form: a tuple and an array of floats are `Self` too, so
/// asking it keeps a loop whose state is an aggregate from being lifted at all (`skip=body`), a
/// value the language takes and the derivative of which `tangentSpaceOf` has already named. So one
/// question is asked here, and what a *reader* of a pair can do with an aggregate pair is the
/// reader's question, asked where the pair is read -- not a second gate at the door.
camel::core::type::TupleType *pairTypeOf(camel::core::type::Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(type);
    if (space.kind != camel::core::TangentSpaceKind::Self || space.space != type) {
        return nullptr;
    }
    return camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{type, type});
}

/// `Lift<T>` -- declared in `lift.h` with its three cases, defined below the signature law it
/// answers with (`liftSignature`), because a function's lift *is* its lifted signature and the two
/// must not be able to disagree.
FunctionType *liftSignature(FunctionType *function, uint32_t movingWith = 0);

/// The empty tuple `()`, which is the tangent space of a parameter that has none
/// (`Tangent<int> = ()`, `stdlib/types.cml`). It is **the** empty tuple type and not a second one:
/// `TupleType::create()` (`src/core/type/composite/tuple.cpp#TupleType::create`) is the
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
/// one's, and it fell through to `false` (design principles 9.9: the tangent space is settled type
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
    camel::runtime::GraphTransaction &transaction, std::string_view uri,
    const std::vector<gc_node_ref_t> &values, const std::vector<gc_node_ref_t> &tangents,
    camel::core::type::Type *elementType, const std::vector<camel::core::type::Type *> &portTypes,
    size_t dataOperandCount, std::string &ruleName, std::string &why,
    const std::unordered_set<gc_node_ref_t> *structurallyZero = nullptr,
    std::vector<std::string> *omitted                         = nullptr,
    const std::vector<std::optional<slot_t>> *portValues      = nullptr) {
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
    const auto candidates = camel::core::forwardRulesOf(std::string(uri), dataOperandCount);
    if (candidates.empty()) {
        const auto match = camel::core::forwardRuleOf(std::string(uri), dataOperandCount);
        if (!match.has_value()) {
            why = "the operator has no forward rule bound at all";
        } else if (match->status == camel::core::RuleLookup::NoSuchFamily) {
            why = "no ruleset module is loaded (import rulesets.jvp)";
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
        omitted);
}

/// The lifted signature of `function`: the ordinary parameters and their tangents, and `F`'s own
/// `with` list.
///
///     (..ParamsOf<F>, ..Tangent<ParamsOf<F>>) => (ResultOf<F>, Tangent<ResultOf<F>>)
///
/// which is the declared `Jvp<F>` (`stdlib/types.cml`) read as a graph's ports, so the graph and
/// the type cannot drift apart, and `vjp(f)` can hand `split(jvp(f))<..ws>(..xs)` exactly the list
/// it declares.
///
/// **The two halves are values first, then tangents**: the k-th tangent is the
/// tangent of the k-th value by position rather than by arithmetic on the pairs, and the halves are
/// equal in length because `split` reads the seam at `count / 2` (`split.cpp#valuePortsOf`,
/// `#parameterOfPort`, `#tangentArgumentsOf`). `jvp(f)(2.0, 1.0)` passes two numbers, so the graph
/// reads two ports; handing the pair in as one tuple would need a node that takes it apart.
///
/// A `with` value keeps its place in the `with` list in every lift but one (the exception is
/// below): the top-level one `jvp(f)` answers, and the `jvp_of_g` this transform writes for a call
/// it meets while lifting somebody else's body. A transform differentiates the ordinary parameters,
/// so a `with` value is a constant the lifted body reads and not a direction it receives: there is
/// no port in which a caller could hand one in, and no slot in the tangent half from which one
/// could be dropped. A `var` `with` parameter is a cell the body writes, listed as the variable it
/// is; the lift reads it and does not write it.
///
/// **A `with` value that moves is the exception, and it is a callee-only one.** `movingWith` is the
/// set of positions in the `with` list (bit `i` for the `i`-th) whose argument at a call site
/// carries a direction. Those `with` parameters are lifted as ordinary ones: they stand after the
/// declared parameters in both halves, so the direction goes in at a port like any other, and
/// `split` and `transpose` see a tangent where there is one. The rest keep their place in the
/// `with` list. `jvp(f)` itself takes no set (a caller of `jvp(f)` hands in no direction for a
/// weight, and `vjp` moves the weight to the parameter list first with `first_with_as_param`), so
/// its signature is the one above; a call site whose `with` argument moves lifts the callee for
/// that set, once per set.
///
/// A value with no tangent space -- the `n` of `xs[n]` -- keeps a *slot* in the tangent half as
/// `()`, for the reason a parameter does: the halves line up position by position, so a reader that
/// walks them together never has to know which values were left out. The empty slot is a place a
/// cotangent could be written with nothing to write in it. Giving such a parameter no slot at all
/// is the alternative, and it is refused: that makes the halves two lists of different lengths and
/// leaves the pairing to arithmetic. The slot is the rule.
FunctionType *liftSignature(FunctionType *function, uint32_t movingWith) {
    if (function == nullptr) {
        return nullptr;
    }
    // What a tangent's type is belongs to the value's type, not to this function: `tangentSpaceOf`
    // is the one answer (camel/core/tangent_space.h), and a float, an array of floats and a tuple
    // of them are each their own space. A result with no tangent space -- an `int`, a `string` --
    // has nothing to differentiate and is refused here, which is the same refusal as before for
    // every type that was refused, now asked once instead of written out per type.
    //
    // The result type is `Lift<ResultOf<F>>`, and that shape has **one** computation
    // (`liftedShapeOf` above): a result whose components all have tangent spaces lifts to the pair
    // `(result, Tangent<result>)` exactly as before, and a result that holds a function lifts by
    // component -- the function member to its own lifted self, through this same function one level
    // down. Nothing here names a type: the law does.
    Type *lifted = liftedShapeOf(function->exitType()).type;
    if (lifted == nullptr) {
        return nullptr;
    }
    // The value half, in the order a call passes it: the ordinary parameters, and nothing else.
    std::vector<Type *> values;
    values.reserve(function->normTypesCount());
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        values.push_back(function->normTypeAt(i));
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if ((movingWith >> i & 1U) != 0) {
            values.push_back(function->withTypeAt(i));
        }
    }
    // Every value becomes two parameters, the value and its tangent, in the two halves described
    // above.
    camel::core::type::param_vec_t params;
    for (camel::core::type::Type *type : values) {
        params.emplace_back(type, false);
    }
    for (camel::core::type::Type *type : values) {
        // The tangent half is the **user's** tangent (`gradientTypeOf`, principle 9.9), not the
        // machinery's space: a number and a boolean keep their own type at zero, because a space
        // that exists is not the same statement as a space with a place to accumulate in, and
        // `Lift<T>` is `(T, Tangent<T>)`. The slot is given even when no rule writes in it -- the
        // halves must stay two lists of one length -- and what it is typed is the law's answer.
        camel::core::type::Type *const tangent =
            camel::core::gradientTypeOf(const_cast<camel::core::type::Type *>(type));
        params.emplace_back(tangent != nullptr ? tangent : emptyTupleType(), false);
    }
    if (params.empty()) {
        return nullptr;
    }
    // The `with` list, in the declaration's order and of its own type: the body reads a weight
    // through a port, and a lifted graph that listed no `with` port would have nowhere for the
    // captured value to enter by.
    camel::core::type::param_vec_t withs;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        camel::core::type::Type *withType = function->withTypeAt(i);
        if (withType == nullptr) {
            return nullptr;
        }
        if ((movingWith >> i & 1U) != 0) {
            continue;
        }
        if (function->withIsVarAt(i)) {
            if (camel::core::type::Type *value = camel::core::type::valueTypeOf(withType)) {
                withType = value;
            }
        }
        withs.emplace_back(withType, false);
    }
    // The lifted graph does what the original does to the outside world, so it publishes the same
    // effects: an effectful function's lift is an effectful function (otherwise the run time treats
    // its print as an effect nothing depends on and does not execute it).
    return FunctionType::create(withs, params, lifted)->withResources(function->resources());
}

} // namespace

/// The signature `jvp(f)` has: `f`'s `with` list stays `f`'s own, so this answer and the declared
/// `Jvp<F>` (`stdlib/types.cml`) are one type -- which is what `vjp(f)` forwards to
/// `split(jvp(f))<..ws>(..xs)`.
FunctionType *jvpSignature(FunctionType *function) { return liftSignature(function); }

/// `Lift<T>`, the law `lift.h` states. Its three cases are the whole of it, and every shape a
/// lifted graph is written with -- a call's answer, a projection's type, a tuple's type, the exit's
/// type, and the shape a cut is willing to cut (`split.cpp`) -- is read from here, so a site that
/// needs to know whether a component is a function asks this, not a kind test of its own.
///
/// The function case answers `liftSignature`, which is the *same* function the lifted signature of
/// a callee is built by: `Lift<F>` for a function `F` is exactly the signature `jvp(F)` has. Mutual
/// with `liftSignature` (which asks this of a function's exit type), which is why both are declared
/// before either is defined.
/// Whether a value of `type` holds something a direction can flow through: a type with a tangent
/// space, or a tuple, struct, array or enum (a nullable, a fallible) that holds one. A value of such a
/// type whose type has no tangent space *as a whole* is not a discrete value: copying it with no tangent
/// would drop the direction without a word.
bool holdsADifferentiable(Type *type, int depth = 0) {
    if (type == nullptr || depth > 4) {
        return false;
    }
    if (camel::core::tangentSpaceOf(type).hasSpace()) {
        return true;
    }
    switch (type->code()) {
    case camel::core::type::TypeCode::Tuple:
    case camel::core::type::TypeCode::Struct: {
        const size_t count = camel::core::aggregateSize(type);
        for (size_t i = 0; i < count; ++i) {
            if (holdsADifferentiable(camel::core::aggregateElement(type, i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case camel::core::type::TypeCode::Array:
        return holdsADifferentiable(
            static_cast<ArrayType *>(type)->elemType(),
            depth + 1);
    default:
        break;
    }
    if (const auto *enumType = camel::core::type::asEnumType(type);
        enumType != nullptr && enumType->complete() && !enumType->pending()) {
        for (const camel::core::type::EnumVariant &variant : enumType->variants()) {
            for (Type *field : variant.fieldTypes) {
                if (holdsADifferentiable(field, depth + 1)) {
                    return true;
                }
            }
        }
    }
    return false;
}

LiftedShape liftedShapeOf(Type *type) {
    LiftedShape shape;
    if (type == nullptr) {
        return shape;
    }
    // The tangent a caller receives is the user's answer (design principles 9.9): a number
    // or a boolean is its own tangent, with the value zero. The machinery's narrower answer
    // is what the graph walk below uses, not what the lifted signature promises.
    camel::core::type::Type *space = camel::core::gradientTypeOf(type);
    if (space != nullptr) {
        shape.type = TupleType::create(std::vector<Type *>{type, space});
        shape.pair = true;
        return shape;
    }
    // No tangent space: a function or a tuple. A function's lift is its lifted signature, and a
    // tuple's is the tuple of its members' lifts -- the law applied to each member.
    if (type->code() == camel::core::type::TypeCode::Function) {
        shape.type = liftSignature(tt::as_ptr<FunctionType>(type));
        return shape;
    }
    if (type->code() != camel::core::type::TypeCode::Tuple) {
        return shape;
    }
    const auto *tuple = static_cast<const TupleType *>(type);
    std::vector<Type *> members;
    members.reserve(tuple->size());
    for (size_t index = 0; index < tuple->size(); ++index) {
        const LiftedShape member = liftedShapeOf(const_cast<Type *>(tuple->typeAt(index)));
        if (member.type == nullptr) {
            // A member the law does not answer for (a `bool` beside a function) leaves the whole
            // tuple unanswerable, rather than answering a tuple with a hole in it.
            return LiftedShape{};
        }
        members.push_back(member.type);
    }
    shape.type = TupleType::create(std::move(members));
    return shape;
}

/// One member of a lifted answer, read back (`lift.h` states the rule, and why it is unambiguous).
/// A reading of types only: it builds no node, takes no graph, and nothing calls it yet -- it is
/// the piece a component-wise cut needs before it can ask "is this member a value or a tangent?" of
/// `Lift<R>`, which is the only thing a cut holds.
LiftedMember liftedMemberOf(Type *member) {
    LiftedMember read;
    if (member == nullptr) {
        return read;
    }
    if (member->code() == camel::core::type::TypeCode::Function) {
        // A function component: `m` *is* `Lift<F>` for the source function `F`, and the forward
        // side keeps it as it stands -- a lifted function is a value. No tangent: a function is not
        // a vector space, and lifting the function component leaves that standing.
        read.forward = member;
        read.value   = false;
        return read;
    }
    if (member->code() != camel::core::type::TypeCode::Tuple) {
        return read;
    }
    const auto *pair = static_cast<const TupleType *>(member);
    if (pair->size() != 2) {
        return read;
    }
    Type *value   = const_cast<Type *>(pair->typeAt(0));
    Type *tangent = const_cast<Type *>(pair->typeAt(1));
    if (value == nullptr || tangent == nullptr) {
        return read;
    }
    // A value component is `(ti, Tangent<ti>)` **exactly**: the second half is the first half's
    // tangent space and nothing else. A member whose second half is not that tangent is not a form
    // `Lift` writes, so the law does not answer for it -- which is the refusal, not a guess.
    const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(value);
    if (!space.hasSpace() || space.space != tangent) {
        return read;
    }
    read.forward = value;
    read.tangent = tangent;
    read.value   = true;
    return read;
}

/// The operator's own signature, `(f: F) => Lift<F>`; null when `F` has no forward transform. It is
/// the **one** spelling of that type: the lift writes its `jvp(v)` node with it, and a cut writes
/// its `jvp(lin)` node with it, so neither can drift from the other or from the resolver
/// (`jvp_operator.cpp#jvpOperatorSignature` builds the same shape from the same law).
FunctionType *liftedOperatorType(FunctionType *function) {
    FunctionType *lifted = jvpSignature(function);
    if (lifted == nullptr) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(lifted);
    return factory.build();
}

namespace {

/// What a lift hands on to the lifts it starts: the group the members live in, and the callee
/// graphs already lifted, so that a function called twice is lifted once (key: the original graph's
/// id).
struct LiftState {
    const camel::core::context::context_ptr_t &context;
    // program-holder-exempt: borrow-or-foreign-type -- the lift borrows the program its pass
    // was given and outlives no call.
    const camel::runtime::Program *program;
    camel::runtime::GraphDraftGroup &group;
    std::unordered_map<uint64_t, camel::runtime::GraphId> callees;
    /// The lifted signature of each callee this build made, keyed by the **original** graph's id --
    /// the type the call site has to fill in, kept rather than derived again there so the two
    /// cannot disagree about the order or the length of the list (`liftSignature`).
    std::unordered_map<uint64_t, FunctionType *> calleeTypes;
    /// The stub of each function declared with `#vjp(rule)` this build lifted a call of, keyed by
    /// the original graph's id (`reverseStubOf`).
    std::unordered_map<uint32_t, camel::runtime::GraphId> reverseStubs;
    /// The programs that hold the loop forms tail-recursive functions were lifted from
    /// (`tail_loop.h`): the lift reads their graphs until it ends.
    std::vector<camel::runtime::ProgramHold> loopForms;
    /// The semantic bodies of the program's `#impl` functions by the kernel they implement, read
    /// once
    /// (`implBodiesOf`): a call of such a function is one OPER of its kernel, and its derivative is
    /// the body's (design principles 10.4).
    std::unordered_map<std::string, std::vector<const camel::runtime::GCGraph *>> implByKernel;
    bool implBuilt = false;
};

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
    for (const camel::runtime::GCGraph *body : state.program->implBodies()) {
        const std::string &uri = body->implKernelUri();
        if (!uri.empty() && !callsItsKernel(*body, uri)) {
            state.implByKernel[uri].push_back(body);
        }
    }
    return state.implByKernel;
}

/// The key a callee's lift is filed under: the original graph's id and the set of its `with`
/// positions that move at the call (`liftSignature`). A function called with no moving `with`
/// argument is the set `0`, the lift every body and every function value shares.
uint64_t calleeKey(camel::runtime::GraphId callee, uint32_t movingWith) {
    return static_cast<uint64_t>(movingWith) << 32 | rt::toValue(callee);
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
    JvpGraph &refusal, uint32_t movingWith = 0);

bool liftDeclaredReverse(
    LiftState &state, const camel::runtime::GCGraph &function, camel::runtime::GraphId self,
    camel::runtime::GraphId member, std::ostream &os, JvpGraph &refusal);

} // namespace

/// The build itself, for a caller that has already decided which program the lift's graphs go into:
/// the draft group's. `program` is the program the callee graphs of a body are looked up in (the
/// frozen graph's own for a run-time lift, nothing for one of the lift's own), and `group` is where
/// the lifted graphs are written.
JvpGraph buildJvpGraphInGroup(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    camel::runtime::GraphDraftGroup &group, const camel::runtime::GCGraph &function,
    std::string_view name, camel::runtime::GraphId self, std::ostream &os) {
    const GraphId member =
        group.reserve("jvp_of_" + std::string(name), "jvp_of_" + std::string(name));
    LiftState state{context, program, group};
    JvpGraph refusal;
    // A function that declares `#vjp(rule)` has the derivative its rule gives, wherever it is
    // differentiated: as a callee (`reverseStubOf`) and as the function asked for, which is lifted
    // to the same pair of calls. Its body is never differentiated in its place.
    const bool declaresReverse = function.declaredRule("vjp").has_value();
    if (!(declaresReverse ? liftDeclaredReverse(state, function, self, member, os, refusal)
                          : liftGraph(state, function, name, self, member, os, refusal))) {
        return refusal;
    }
    // The count the "one graph per callee" rule is read from: the callee graphs this lift made, in
    // the order they were first called. A function called twice is one entry.
    os << "REINTERP jvp callees=" << state.callees.size() << '\n';
    group.encode();
    const auto *made = group.encoded(member);
    return JvpGraph{
        camel::runtime::ProgramHold(*context, group.program()),
        const_cast<camel::runtime::GCGraph *>(made)};
}

/// The build. The name and the identity are the graph's own: a frozen graph has both.
JvpGraph buildJvpGraph(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    camel::runtime::GCGraph *function, std::ostream &os) {
    if (function == nullptr || program == nullptr) {
        return JvpGraph{};
    }
    const std::string_view name = function->name();
    FunctionType *signature     = jvpSignature(function->funcType());
    if (signature == nullptr) {
        os << "REINTERP jvp function=" << name
           << " skip=" << refusalCauseName(RefusalCause::Signature) << '\n';
        noteRefusal(RefusalReading("jvp", name, RefusalCause::Signature));
        return JvpGraph{};
    }
    // A function of any number of `float` parameters: every one of them becomes a pair, so the
    // lifted signature is `(v1, d1, ..., vn, dn) => (value, tangent)`. The tangent of the result is
    // the sum of the directions the caller seeded -- one run reads one direction, and a caller that
    // wants `df/dx` and `df/dy` separately runs it twice with (1, 0) and (0, 1).

    camel::runtime::GraphDraftGroup group(context, program);
    return buildJvpGraphInGroup(context, program, group, *function, name, function->id(), os);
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
        refused.refusedOrigin    = origin;
        refused.refusedConstruct = "a call of a function declared with `#vjp(rule)`";
        refused.refusedWhy       = std::move(why);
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
    const camel::runtime::GCGraph *ruleGraph = state.program->graph(*rule);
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
    // The stub takes what the lifted callee would: the values, then their directions.
    camel::core::type::param_vec_t params;
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        params.emplace_back(signature->normTypeAt(i), false);
    }
    Type *const tangentType = static_cast<TupleType *>(answer.type)->typeAt(1);
    const GraphId stub      = state.group.reserve(
        "vjp_stub_of_" + std::string(callee.name()),
        "vjp_stub_of_" + std::string(callee.name()));
    auto &draft = state.group.transaction(stub).edit();
    draft.setFuncType(FunctionType::create(camel::core::type::param_vec_t{}, params, tangentType));
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        Type *const type = signature->normTypeAt(i);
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
    const gc_node_ref_t fault = draft.addOperNode(Type::Never(), nullptr, ":op/fail");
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
        refused.refusedConstruct = "a function declared with `#vjp(rule)`";
        refused.refusedWhy       = std::format(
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
    auto &draft              = state.group.transaction(member).edit();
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
    uint16_t directions = 0;
    for (size_t i = values; i < ports.size() && i < rt::kTangentArgumentBits; ++i) {
        directions = static_cast<uint16_t>(directions | static_cast<uint16_t>(1u << i));
    }
    Type *const tangentType       = static_cast<TupleType *>(answer.type)->typeAt(1);
    const gc_node_ref_t direction = draft.addFuncNode(
        *stub,
        tangentType,
        0,
        draft.allocateRuntimeSlot(tangentType),
        0,
        directions);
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

bool liftGraph(
    LiftState &state, const camel::runtime::GCGraph &function, std::string_view name,
    camel::runtime::GraphId source, camel::runtime::GraphId member, std::ostream &os,
    JvpGraph &refusal, uint32_t movingWith) {
    // A tail-recursive function is lifted as the loop it is: the loop form computes the same
    // function and is what the cut and the transposition know how to walk.
    if (TailLoop loopForm = tailLoopOf(state.context, state.program, function);
        loopForm.graph != nullptr) {
        os << "REINTERP jvp function=" << name << " tail=loop states=" << loopForm.states
           << " invariants=" << loopForm.invariants << '\n';
        const camel::runtime::GCGraph &loop = *loopForm.graph;
        state.loopForms.push_back(std::move(loopForm.program));
        return liftGraph(state, loop, name, source, member, os, refusal, movingWith);
    } else if (!loopForm.why.empty() && function.regionCount() > 1) {
        os << "REINTERP jvp function=" << name << " tail=no why=" << loopForm.why << '\n';
    }
    // A left fold is lifted as the loop it is (`reduce_loop.h`): the loop form computes the same
    // value, and an array of elements that carry a tangent is what the loop lift walks. A fold whose
    // function is not written where the fold is keeps the refusal of an operator with no rule.
    if (ReduceLoop foldForm = reduceLoopOf(state.context, state.program, function);
        foldForm.graph != nullptr) {
        os << "REINTERP jvp function=" << name << " fold=loop\n";
        const camel::runtime::GCGraph &loop = *foldForm.graph;
        state.loopForms.push_back(std::move(foldForm.program));
        return liftGraph(state, loop, name, source, member, os, refusal, movingWith);
    } else if (!foldForm.why.empty()) {
        os << "REINTERP jvp function=" << name << " fold=no why=" << foldForm.why << '\n';
    }
    // A function that calls itself more than once in one call is a tree recursion (design
    // principles, "tree recursion"): its tangent is a tree of the same size as its calls, and a
    // tail loop cannot be made of it. It is refused by that name, so the reason is not read off
    // whatever the walk happened to stop at.
    {
        // The calls one run of the body makes, counted by region: the calls in a region, and for
        // each branch in it the arm that makes the most (only one arm runs). A loop body counts as it
        // stands.
        std::vector<size_t> direct(function.regionCount(), 0);
        camel::runtime::gc_node_ref_t lastCall = camel::runtime::kInvalidNodeRef;
        for (camel::runtime::gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            const camel::runtime::GCNode *at = function.node(ref);
            if (at == nullptr || (at->kind != camel::runtime::GCNodeKind::Func &&
                                  at->kind != camel::runtime::GCNodeKind::Call)) {
                continue;
            }
            if (function.calleeIdOf(ref) == source) {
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
            refusal.refusedOrigin =
                static_cast<camel::source::origin_id_t>(function.nodeOrigin(lastCall));
            refusal.refusedConstruct = "a tree recursion";
            refusal.refusedWhy       = std::format(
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
    // A branch holds no call to a helper function: the arithmetic of the helper stands in the arm,
    // as the same arithmetic written there would (`inlinedHelpersOf`).
    if (TailLoop inlined = inlinedHelpersOf(state.context, state.program, function);
        inlined.graph != nullptr) {
        os << "REINTERP jvp function=" << name << " helpers=inlined\n";
        const camel::runtime::GCGraph &body = *inlined.graph;
        state.loopForms.push_back(std::move(inlined.program));
        return liftGraph(state, body, name, source, member, os, refusal, movingWith);
    }
    const camel::core::context::context_ptr_t &context = state.context;
    const camel::runtime::Program *program             = state.program;
    camel::runtime::GraphDraftGroup &group             = state.group;
    // The one lifted signature: `f`'s `with` list stays its own in every lift, so the graph a
    // callee gets and the type a call site fills in are the same list.
    FunctionType *signature = liftSignature(function.funcType(), movingWith);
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
            refused.refusedOrigin = static_cast<camel::source::origin_id_t>(
                function.nodeOrigin(function.nodeCount() - 1));
        }
        refused.refusedConstruct = "a function whose result has no tangent space";
        refused.refusedWhy       = std::format(
            "`{}` answers a value with no tangent space, so it has no forward transform of its own",
            name);
        return fail(refusal, std::move(refused));
    }
    if (rt::isValid(source)) {
        // The call site fills its arguments in from this: the order and the length of the value
        // half are what `liftSignature` decided, and nothing else has to know them.
        state.calleeTypes[calleeKey(source, movingWith)] = signature;
    }

    // Steps 1 and 2: a new member with the lifted signature, and one port per parameter, the port
    // itself being the lifted pair `(value, tangent)` the caller passes.
    //
    // The pair is written at the value's own type (`pairTypeOf`): `jvp` of an `f32` function lifts
    // `f32` values into `(f32, f32)`. One instance per type is kept, because a node's type is
    // compared with it by identity where the lift asks "is this chain already the pair?".
    std::unordered_map<const Type *, TupleType *> pairTypes;
    const auto pairOf = [&pairTypes](Type *type) -> TupleType * {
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
    };
    // The type of the value the *original* node at `ref` produces: the type its pair is written at.
    const auto valueTypeOf = [&function](gc_node_ref_t ref) -> Type * {
        if (ref >= function.nodeCount()) {
            return nullptr;
        }
        const rt::GCNode *node = nodeOf(function, ref);
        return node != nullptr ? node->dataType() : nullptr;
    };
    // The type of a lifted LOOP node's value, and of the body result that value comes from.
    //
    // The rule is the run time's, not this transform's. With no collection slots a loop's value is
    // the state itself when there is one state, and the tuple of the state types when there are
    // more
    // (`src/runtime/loop.cpp`, the `s == 0` branch: `k == 1 ? stateTypes.front() :
    // TupleType::create(stateTypes)`); a loop that collects puts its tapes after the states in that
    // same tuple. Lifting replaces each state by its pair -- the states keep their places, because
    // a loop has one port per state, so pairing the state tuple as one value would leave the value
    // with fewer components than the states plus the collection slots -- and with one state and
    // nothing collected the whole lifted value is that one pair.
    //
    // The shape a reader of a Fill needs, written down once: the value is `Tuple(pair(s0),
    // pair(s1), ...)`, so reading it inside out gives `s0.v, s0.d, s1.v, s1.d, ...` -- the outer
    // level is the state, the inner level is value-then-tangent -- and the collection slots follow
    // the states, unpaired.
    //
    // A state with no tangent space (an `int` counter) is left exactly as it stands, here and in
    // the body's result alike: `pairOf` is the one question, asked per state, and a state it does
    // not answer for is carried by the loop the way it always was.
    const auto liftedLoopValueType = [&pairOf](
                                         Type *valueType,
                                         size_t collectionCount,
                                         size_t stateCount,
                                         bool liftCollections = false) -> Type * {
        if (valueType == nullptr || stateCount == 0) {
            return nullptr;
        }
        if (stateCount == 1 && collectionCount == 0) {
            TupleType *whole = pairOf(valueType);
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
            TupleType *statePair = pairOf(stateType);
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
    };
    // An aggregate with no tangent space of its own whose members are not all alike: a member with
    // a pair lifts to that pair, a member with none stays the value it is. This is the rule for a
    // loop's state over a range -- `(int.., bool, float)`, whose accumulator is the derivative --
    // and for a struct with a discrete field, `{w: float, n: int}`. The lifted form is one: a
    // **tuple** of the member lifts, in the aggregate's own member order, so a struct's lift is not
    // a struct (the lift is internal to the transformation, and a library-only concept gets no
    // declaration in the type system) and a member read by name is read at its index
    // (`StructType::findField`). It is asked in three places that must agree: the fill that builds
    // such a value, the join that stands for what the arms write, and the gate that forwards it.
    // One function, three callers.
    const auto mixedMemberTypeOf = [&pairOf](Type *valueType) -> Type * {
        if (valueType == nullptr) {
            return nullptr;
        }
        const camel::core::type::TypeCode code = valueType->code();
        if (code != camel::core::type::TypeCode::Tuple &&
            code != camel::core::type::TypeCode::Struct) {
            return nullptr;
        }
        const size_t count = camel::core::aggregateSize(valueType);
        std::vector<Type *> lifted;
        lifted.reserve(count);
        size_t paired = 0;
        for (size_t j = 0; j < count; ++j) {
            Type *memberType      = camel::core::aggregateElement(valueType, j);
            TupleType *memberPair = pairOf(memberType);
            paired                = paired + (memberPair != nullptr ? 1 : 0);
            lifted.push_back(memberPair != nullptr ? static_cast<Type *>(memberPair) : memberType);
        }
        // "Not all alike" is the whole of the rule: an aggregate whose members all have a pair is
        // the pair of the aggregate (`liftedShapeOf`), and one whose members have none is the value
        // it is. Answering a lifted type here for either of those would be a second, disagreeing
        // reading of a type the law already answers -- a struct of floats would come out as a tuple
        // of pairs, which is the same type written the other way round and not the same value.
        if (paired == 0 || paired == count) {
            return nullptr;
        }
        return TupleType::create(std::move(lifted));
    };
    // How many states a loop carries: one port per state in its body region, after the iterable's
    // element port when the loop walks an array (`LoopView::iterable` and `LoopView::initialState`
    // are the two, and a `for` body's first port is that round's element).
    const auto loopStateCountOf =
        [&function](gc_node_ref_t loopRef, const rt::GCLoopBody &body) -> size_t {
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
    };
    // Whether a loop's collection slots carry their tangents: the loop collects, every value it
    // collects has a pair, and the loop's value is the tuple of its states and its collections.
    // Asked where the loop is copied and where its body's result is written, so the two agree.
    const auto loopLiftsCollections =
        [&function,
         &pairOf](gc_node_ref_t loopRef, const rt::GCLoopBody &body, size_t stateCount) -> bool {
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
            if (pairOf(const_cast<Type *>(whole->typeAt(c))) == nullptr) {
                return false;
            }
        }
        return true;
    };
    size_t copiedKinds = 0;
    size_t seenKinds   = 0;
    std::vector<std::string> usedRules;
    {
        auto &transaction = group.transaction(member);
        auto &draft       = transaction.edit();
        draft.setFuncType(signature);
        // The tangent a constant or an effect's result gets: the zero of the value's own type. One
        // node per type, because every rule of that type shares it.
        //
        // *Which* types have a zero is `tangentSpaceOf`'s answer, not a list written here: a
        // floating scalar is `Self` and its zero is the one constant its space registers
        // (`zeroTangentConstantOf`, at every width the registry knows -- naming two widths here is
        // how `bf16` and `f16` constants came to stop the lift at `skip=body`), and an array of
        // them is `Self` too -- its zero is an array of the same shape with every element zero,
        // the shape read below because an array's zero is a value and not a constant. Both are
        // the same question asked once (design principles 9.9), and a constant of array type is
        // not an edge case: `f(x) = sum(reshape<[2, 2]>(x) * [[1, 2], [3, 4]])` puts a `float[2,
        // 2]` constant where a rule over an array operand reads it, and a rule is handed the
        // tangent of every operand whose type has one. Answering no zero for it stopped the lift at
        // the first constant it met (`skip=body`), which says nothing about the constant and
        // everything about this gap.
        //
        // The shape comes from the type where the type states it, and from the value where it does
        // not: `[1.0, 2.0] as float[]` is a two-element array whose type says "one dimension,
        // length unknown", and the value in the static slot is what says two. Reading it there is
        // not a second opinion about the type -- the dimension the type leaves open is the one the
        // value fills in, and a dimension neither of them fixes answers no zero.
        std::unordered_map<const Type *, gc_node_ref_t> zeroConstants;
        // The zeros this transform wrote, so a later question can tell "nothing flows here" (a
        // zero) from "a value flows here" (a tangent the lift does not carry). A loop's iterable
        // asks that question; see the `for` loop's input loop below.
        std::unordered_set<gc_node_ref_t> zeroMade;
        const auto zeroConstantFor = [&draft, &zeroConstants, &zeroMade](
                                         Type *type,
                                         const ::Array *shapeOf = nullptr) -> gc_node_ref_t {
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
                made = draft.materializeStaticValue(*zero, type, rt::kGCNodeFlagConstant);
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
                        made = draft.materializeStaticValue(
                            camel::core::rtdata::toSlot<::Array *>(zero),
                            type,
                            rt::kGCNodeFlagConstant);
                    }
                }
            }
            if (shareable) {
                zeroConstants.emplace(type, made);
            }
            if (made != rt::kInvalidNodeRef) {
                zeroMade.insert(made);
            }
            return made;
        };
        // The zero tangent of a value that is not a constant -- a captured value or a `with`
        // parameter -- and where that zero is made.
        //
        // *Why it is zero.* This road differentiates the function's ordinary parameters: the caller
        // hands a seed for each of them, and a value the body merely reads is not one of those
        // inputs, so it does not move. Design principles 9.9 says the same thing as a rule
        // (`reinterpret<jvp>` lifts a captured value to a zero tangent), and the forward transform
        // therefore adds no second port to hand it a direction: the value has one port and the
        // tangent is the zero of its own type.
        //
        // *How it is made, and the boundary between the two ways.* A type whose extents are all
        // stated has a zero that can be written down while the graph is built -- `0.0` for a
        // `float`, an array of zeros for `float[2, 2]` -- and `zeroConstantFor` above writes it, as
        // it already does for a constant. A type that leaves an extent open (`float[]`, `f32[..]`,
        // which is how S2's own parameter tree is written) has no such zero: the length is the
        // *value's*, and the value is a port that has not been run yet. Only then is the zero made
        // where the value is, and by the operator the type's tangent space already names
        // (`TangentSpace::zerosLikeUri`, include/camel/core/derivative.h; the arrays' is
        // `:tangent/zeros_arr`, src/builtin/operators/derivative.cpp) -- the same zero every other
        // reader of a tangent already asks for (`zeroTangent`, src/builtin/operators/struct.cpp).
        //
        // The order matters and is not an optimisation to be traded away: the static zero is one
        // node per type shared by every rule of that type, while a zero built from a value is that
        // value's and cannot be shared with the next value of the same open type. Reaching for the
        // registry first would also make every `float` tangent a call, which is neither what the
        // rules were handed before nor what a reader of the graph sees today.
        const auto zeroOfValueAtRunTime =
            [&draft, &zeroMade](gc_node_ref_t primal, Type *type) -> gc_node_ref_t {
            if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
                return rt::kInvalidNodeRef;
            }
            const auto *space = camel::core::DerivativeRegistry::instance().findTangentSpace(type);
            if (space == nullptr || space->zerosLikeUri.empty()) {
                return rt::kInvalidNodeRef;
            }
            const gc_node_ref_t zero = draft.addOperNode(type, nullptr, space->zerosLikeUri);
            draft.setNormInputs(zero, std::span<const gc_node_ref_t>(&primal, 1));
            // A zero this transform wrote, like the static ones above: the value whose shape it was
            // read from does not move in forward mode, so a loop over it has no element tangent
            // either, and the loop must stay liftable.
            zeroMade.insert(zero);
            return zero;
        };
        // The graph this one is a lift of: a fact about the graph, not a comment about the call.
        // `split` reads it when it has to carry a call of a lifted graph into a half, so that the
        // value half can call the primal instead of the lift (whose first parameter is the pair).
        // Every member the lift makes gets it, the top-level `jvp_of_f` and each `jvp_of_callee`.
        // The id is the caller's, like the name: a draft is numbered when it is encoded.
        draft.addLiftedFromRef(source);
        // One pair of ports per value of the lifted signature, in its order: the value the caller
        // passes and the seed of that direction. A port node is a node; the graph's *parameters*
        // are the port nodes it lists as its norm ports, and a call is checked against that list
        // ("has 0 norm ports" is how a graph with the nodes but no entries in the list refused the
        // call) -- so the lifted signature's parameters are exactly these ports, in the same order.
        const size_t parameterCount = function.funcType()->normTypesCount();
        const size_t withCount =
            function.funcType() != nullptr ? function.funcType()->withTypesCount() : 0;
        const std::vector<gc_node_ref_t> originalWith =
            function.view().ports(camel::graph::PortGroup::Context);
        // The value half of the lifted list: the ordinary parameters in their order, which is every
        // value a direction is handed in for (`liftSignature`).
        std::vector<camel::core::type::Type *> valueTypes;
        valueTypes.reserve(parameterCount);
        for (size_t i = 0; i < parameterCount; ++i) {
            valueTypes.push_back(function.funcType()->normTypeAt(i));
        }
        // The `with` parameters that move stand after the ordinary ones, in the order of the
        // `with` list (`liftSignature`).
        for (size_t i = 0; i < withCount; ++i) {
            if ((movingWith >> i & 1U) != 0) {
                valueTypes.push_back(function.funcType()->withTypeAt(i));
            }
        }
        std::vector<gc_node_ref_t> valuePorts;
        std::vector<gc_node_ref_t> tangentPorts;
        valuePorts.reserve(valueTypes.size());
        tangentPorts.reserve(valueTypes.size());
        // The value half first, in the list's order, and then the tangent half in the same order:
        // the lifted signature is `(..values, ..their tangents)`, so the ports
        // of the graph line up with the declared type by position -- port k is the k-th value, port
        // n + k is its tangent. A caller copies its arguments into these in order, so the order
        // here *is* the interface.
        for (camel::core::type::Type *valueType : valueTypes) {
            // The port's type is the value's own. The tangent port's is that value's tangent space
            // -- `tangentSpaceOf`'s answer, not `float`: a `float[]` parameter's tangent is an
            // array of the same shape, and a rule that consumes it (`index_into`) takes it whole.
            // The element's tangent only appears one layer down, at `xs[i]`.
            const gc_node_ref_t value =
                draft.addPortNode(valueType, draft.allocateRuntimeSlot(valueType));
            draft.appendNormPort(value);
            valuePorts.push_back(value);
        }
        for (camel::core::type::Type *valueType : valueTypes) {
            const camel::core::TangentSpaceAnswer tangentSpace =
                camel::core::tangentSpaceOf(valueType);
            // A value with no tangent space takes a `()` slot here too, and the slot is a port: the
            // two halves keep their places position by position, so a reader that walks them
            // together never has to know which values were left out. What such a value does *not*
            // get is a tangent to walk with -- `tangentPorts` holds the invalid ref, so the chain
            // below reads "nothing to differentiate" and answers a zero contribution rather than a
            // `()`-typed node where a direction belongs.
            // The slot's type is the signature's -- the **user's** tangent (`gradientTypeOf`,
            // principle 9.9), which is the parameter's own type for a discrete one. It is a port so
            // that the graph and the declared type line up position by position, and whether the
            // chain may *read* it is still the machinery's question (`tangentPorts` below keeps the
            // invalid ref when no direction can be handed in): a slot typed `()` where the
            // signature says `int` made every reader after the cut read the wrong half.
            camel::core::type::Type *const userTangent = camel::core::gradientTypeOf(valueType);
            // Only a tuple can be the `()` slot; a number's tangent is the number, which is a
            // typed slot here, not an empty one.
            const bool userIsTuple =
                userTangent != nullptr && userTangent->code() == camel::core::type::TypeCode::Tuple;
            const auto *userTuple =
                userIsTuple ? tt::as_ptr<camel::core::type::TupleType>(userTangent) : nullptr;
            const bool typedSlot =
                userTangent != nullptr && !(userTuple != nullptr && userTuple->size() == 0);
            camel::core::type::Type *tangentType =
                typedSlot ? userTangent
                          : (tangentSpace.hasSpace() ? tangentSpace.space : emptyTupleType());
            const gc_node_ref_t slot =
                draft.addPortNode(tangentType, draft.allocateRuntimeSlot(tangentType));
            draft.appendNormPort(slot);
            // A model with an integer field has no tangent space as a whole, and a tangent of its
            // own type all the same (`hasPartialTangent`): the weights' part is read from it.
            tangentPorts.push_back(
                tangentSpace.hasSpace() || camel::core::hasPartialTangent(valueType)
                    ? slot
                    : rt::kInvalidNodeRef);
        }
        // Which value of the lifted list a port of the original body is, by its place in that list.
        std::unordered_map<gc_node_ref_t, size_t> parameterOf;
        const std::vector<gc_node_ref_t> originalPorts =
            function.view().ports(camel::graph::PortGroup::Normal);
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
        // A `with` parameter is not a parameter of the lifted graph: no direction is handed in for
        // one (`liftSignature`), so its port is a `with` port below and nothing here refers to it.
        //
        // The `with` parameters get a port each, listed among the lifted graph's `with` ports, so
        // the captured value enters the copy by a port rather than by a node nothing can fill. One
        // per parameter, in the declaration's order -- a port node that the graph does not list as
        // a `with` port is a hole, which is exactly how the refusal this replaces described the
        // problem. The value only: a `with` value does not move in forward mode, so there is no
        // second port to hand a direction in.
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> withPortOf;
        // The declared ones and the captured ones, one list: the first `withTypesCount()` are the
        // caller's `with` arguments and the rest are the values the body captured, in the closure
        // tuple's order (`ports(Context)`, read below).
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
                const gc_node_ref_t port =
                    draft.addPortNode(withType, draft.allocateRuntimeSlot(withType));
                draft.appendWithPort(port);
                withPortOf[originalWith[i]] = port;
            }
            // The variables the body captures and its callers hand over as `with` arguments, after
            // the declared ones (`callValueTypeOf`: the capture ports are the with-ports past the
            // declared ones, and a call that writes one hands on its new version after the
            // value). They are ports of the lifted graph in the same place and at the same type,
            // or the call's value type and the callee's own would name different versions.
            for (size_t i = withCount; i < originalWith.size(); ++i) {
                const rt::GCNode *face               = nodeOf(function, originalWith[i]);
                camel::core::type::Type *captureType = face != nullptr ? face->dataType() : nullptr;
                if (captureType == nullptr) {
                    continue;
                }
                const gc_node_ref_t port =
                    draft.addPortNode(captureType, draft.allocateRuntimeSlot(captureType));
                draft.appendWithPort(port);
                withPortOf[originalWith[i]] = port;
            }
        }
        // The values the body *captures* from where it was written, which are not `with` parameters
        // and were the one kind of port this lift left out. A capture is a port of the graph
        // (`ports(Capture)`) but not one of its `with`
        // ports, so a cell the walk never made is a hole: the lifted copy reads nothing where the
        // value stood, and the refusal that produces names the whole body (`skip=body`) rather than
        // the capture. `(t: float[]) => k * t[0]` shows it: a captured `float` refuses exactly as a
        // captured `float[]` does, so the type of the captured value is never the question and
        // `pairTypeOf` is never the gate.
        //
        // The copy declares them in the source's order, which is the closure tuple's order, and
        // takes the source's closure type; the function value this transform answers already
        // carries `f`'s tuple (`jvp_operator.cpp`, `Function::create` with `f`'s tuple and the
        // tuple copied over), so the two together make a read through the derivative read the
        // caller's value. `rematKernel` (modules/transforms/remat_operator.cpp) copies a graph the
        // same way and records the same defect: a capture the copy does not declare answers the
        // zero of its slot.
        //
        // Both facts are the graph's own and are read where it stores them: the capture ports
        // (`ports(Capture)`) and the closure type the source states (`GCGraph::closureType`, which
        // the face does not answer -- a graph whose layout only the function value carries states
        // none, and the derived tuple would not be able to say that). Nothing is recorded twice and
        // nothing new is encoded.
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> capturePortOf;
        {
            const std::vector<gc_node_ref_t> captures =
                function.view().ports(camel::graph::PortGroup::Capture);
            for (gc_node_ref_t original : captures) {
                const rt::GCNode *captureNode = nodeOf(function, original);
                camel::core::type::Type *captureType =
                    captureNode != nullptr ? captureNode->dataType() : nullptr;
                if (captureType == nullptr) {
                    continue;
                }
                const gc_node_ref_t port =
                    draft.addPortNode(captureType, draft.allocateRuntimeSlot(captureType));
                draft.appendClosureNode(port);
                capturePortOf[original] = port;
            }
            if (!capturePortOf.empty()) {
                if (const camel::core::type::TupleType *closureType = function.closureType()) {
                    draft.setClosureType(const_cast<camel::core::type::TupleType *>(closureType));
                }
            }
        }
        // Step 3, first layer: the body is copied node by node. A port reads the caller's value, a
        // constant is written again with the same value, and a primitive keeps its operator and
        // gets its inputs from the copies. Nothing is differentiated here -- no rule closure is
        // built -- so the chain reproduces the original value; the tangent is still the caller's.
        // NodeIds are 0 .. nodeCount() - 1 (include/camel/runtime/graph.h), so the walk starts at
        // 0: starting at 1 skipped the port, and a primitive that read it then read node 0 of the
        // new graph -- the value came out of an input nobody had copied.
        std::vector<gc_node_ref_t> copyOf(function.nodeCount(), rt::kInvalidNodeRef);
        std::vector<bool> copied(function.nodeCount(), false);
        // Why the loop lift gave up, named in the sentence the refusal carries.
        const char *loopGiveUp = nullptr;
        // Why the branch lift gave up, named in the sentence the refusal carries.
        std::string branchGiveUp;
        // The order a gate carries, copied as the gate it was written on: a gate hands one value on
        // and makes the rest of the graph wait for what it names, so the copy must name the copies
        // of the same nodes in the same kinds, or the order the body runs in changes.
        //
        // The three kinds are the three `src/kernel/facts/facts.cpp` names ("GATE node without a
        // wait"): its control inputs, its sync predecessors, and the values it hands on beside the
        // value itself -- a region's exit gate reads what the region wrote after the value it hands
        // out. A gate that carries none of the three is not a node a program can run, so a copy
        // that could name none of them answers `false` rather than building one: a wait left behind
        // stops a statement from running, and one re-added from outside the body runs a statement
        // where nobody wrote it.
        //
        // `forwarded` is the copy of the value the gate hands on -- the caller knows it (it may be
        // a pair the lift built rather than the copy of one node), so it is passed in and written
        // first. A node of the order the walk has not reached answers `false` too: the lift copies
        // every node of the body, so such a node is outside it, and naming it here would move a
        // statement from another graph.
        const auto copyGateOrder = [&function, &copyOf, &copied](
                                       gc_node_ref_t sourceGate,
                                       gc_node_ref_t forwarded,
                                       std::vector<gc_node_ref_t> &norm,
                                       std::vector<gc_node_ref_t> &with,
                                       std::vector<gc_node_ref_t> &ctrl,
                                       std::vector<gc_node_ref_t> &sync) -> bool {
            norm.clear();
            with.clear();
            ctrl.clear();
            sync.clear();
            norm.push_back(forwarded);
            const auto copyOne = [&](gc_node_ref_t node, std::vector<gc_node_ref_t> &into) -> bool {
                if (node >= function.nodeCount() || !copied[node]) {
                    return false;
                }
                into.push_back(copyOf[node]);
                return true;
            };
            for (gc_node_ref_t wait : gateWaitsOf(function, sourceGate)) {
                if (!copyOne(wait, norm)) {
                    return false;
                }
            }
            const gc_node_ref_t forwardedSource = forwardedInputOf(function, sourceGate);
            const bool forwardsThroughNorm      = !function.normInputsOf(sourceGate).empty();
            for (gc_node_ref_t input : function.withInputsOf(sourceGate)) {
                // A gate that hands its value on through a context port has that value in this list
                // already; it is not carried twice.
                if (!forwardsThroughNorm && input == forwardedSource) {
                    continue;
                }
                if (!copyOne(input, with)) {
                    return false;
                }
            }
            for (gc_node_ref_t input : function.ctrlInputsOf(sourceGate)) {
                if (!copyOne(input, ctrl)) {
                    return false;
                }
            }
            for (const camel::runtime::GCGraphSyncEdge &edge : function.syncPredsOf(sourceGate)) {
                if (!copyOne(edge.pred, sync)) {
                    return false;
                }
            }
            return norm.size() > 1 || !with.empty() || !ctrl.empty() || !sync.empty();
        };
        // A gate whose order was copied: the node itself, or `kInvalidNodeRef` when the order could
        // not be copied (the caller refuses the body it was building rather than running it in an
        // order nobody wrote).
        const auto addCopiedGate = [&draft, &copyGateOrder](
                                       gc_node_ref_t sourceGate,
                                       Type *gateType,
                                       gc_node_ref_t forwarded) -> gc_node_ref_t {
            std::vector<gc_node_ref_t> norm;
            std::vector<gc_node_ref_t> with;
            std::vector<gc_node_ref_t> ctrl;
            std::vector<gc_node_ref_t> sync;
            if (!copyGateOrder(sourceGate, forwarded, norm, with, ctrl, sync)) {
                return rt::kInvalidNodeRef;
            }
            const gc_node_ref_t gate =
                draft.addGateNode(gateType, draft.allocateRuntimeSlot(gateType));
            draft.setNormInputs(gate, norm);
            if (!with.empty()) {
                draft.setWithInputs(gate, with);
            }
            if (!ctrl.empty()) {
                draft.setCtrlInputs(gate, ctrl);
            }
            if (!sync.empty()) {
                draft.setSyncInputs(gate, sync);
            }
            return gate;
        };
        // The value a node hands to a reader: the copy itself, except where the copy is a lifted
        // pair -- a loop's state port -- and the reader wants the value half.
        std::vector<gc_node_ref_t> valueOf(function.nodeCount(), rt::kInvalidNodeRef);
        // The nodes whose *copy* is the pair itself: a lifted call, and a loop with one state and
        // nothing collected (its value is that state, so the pair is the value). Written down
        // because a type cannot say it: with two states a loop's value is `Tuple(pair, pair)`,
        // which is the same type as the pair of the whole value, and only this set tells the exit
        // which of the two it is holding.
        std::unordered_set<gc_node_ref_t> pairIsTheCopy;
        // What each tuple fill `jvp` writes is made of, member by slot: a loop's value tuple and
        // the tangent tuple beside it, and the copy of any tuple a body builds. A reader that
        // projects one member of such a tuple does not need the tuple: the member is a node already
        // (the loop's half, the body's own value), so the projection answers that node instead of
        // indexing a fill nobody else may read. Without this, `(loop t = (x,
        // x) ...).1` reaches both of the loop's components through the fill it built, which is
        // exactly what `split` cannot cut. A slot the payload does not list (it takes the
        // template's constant) is left out and its projection is copied as the projection it is.
        std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> membersOfFill;
        // For a struct lifted member by member (`mixedMemberTypeOf`), what each field of its fill
        // is made of: the field's value node and its tangent node (invalid for a field with no
        // tangent space), by field. A read of one field answers these two nodes and not a
        // projection of the lifted tuple, whose pair for a float field holds the value and the
        // tangent in one node -- a projection of it would make the value half read a tangent,
        // which is what `split` cannot cut.
        std::unordered_map<gc_node_ref_t, std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>>>
            fieldsOfStructFill;
        // The *tangent* of the member in each slot of the same fill, by slot (see `membersOfFill`):
        // the slot's tangent is the one its member node carries, and a slot the payload leaves to
        // the template has none. A tuple with no tangent space of its own cannot be projected for
        // its tangents, so this is the only way a reader of such a tuple's *components* can ask for
        // the component's tangent -- a loop whose state carries an iterator (`(int.., bool,
        // float)`).
        bool complete = true;
        // Step 3, second layer: a tangent for every node. A constant's tangent is zero, a port's is
        // the tangent parameter the caller passed, and a primitive's is the forward rule the
        // ruleset files for its operator, applied to its operands' values and tangents -- read from
        // the index at this moment, not from a table written here. A primitive with no rule is
        // refused *by name* rather than answered with 0 or 1, because a wrong derivative that looks
        // like a derivative is the expensive kind of wrong.
        std::vector<gc_node_ref_t> tangentOf(function.nodeCount(), rt::kInvalidNodeRef);
        // A FILL node over `members`, in order: the static template is the Norm input (the shape
        // the fill copies) and the members are the context ports. This is the shape every writer of
        // a tuple in a runtime graph uses (`split`'s `fillTuple`, split.cpp), so a tuple this lift
        // makes is a tuple the other writers can read. The payload is the caller's, because a FILL
        // carries more than a tuple (an array, a struct, a closure) and the kind and slot list of
        // the node being copied are what make the copy the same node.
        const auto fillWithPayload = [&draft](
                                         Type *type,
                                         std::span<const size_t>
                                             slots,
                                         std::span<const gc_node_ref_t>
                                             members) -> gc_node_ref_t {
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
            const gc_node_ref_t source = draft.materializeStaticValue(templateSlot, type);
            std::vector<rt::gc_slot_idx_t> slotList(slots.begin(), slots.end());
            return draft.addConstruction(type, source, members, slotList);
        };
        /// The same FILL for a tuple whose payload this lift writes itself: the slots are 0 .. n-1.
        const auto fillTupleOf =
            [&fillWithPayload](Type *tupleType, std::span<const gc_node_ref_t> members)
            -> gc_node_ref_t {
            std::vector<size_t> slots(members.size());
            for (size_t i = 0; i < slots.size(); ++i) {
                slots[i] = i;
            }
            return fillWithPayload(tupleType, slots, members);
        };
        // The lifted pair: a value and its tangent, in the one shape the lifted types are written
        // in
        // -- the pair of the value's own type, which is the caller's answer. The exit of the
        // transformed body and the exit of an arm are both this pair, so it is made in one place.
        const auto liftedPair =
            [&pairOf,
             &fillTupleOf](Type *valueType, gc_node_ref_t half, gc_node_ref_t halfTangent) {
                TupleType *pairType = pairOf(valueType);
                if (pairType == nullptr) {
                    // The machinery's tangent space answers nothing for a value the **user's** law
                    // still pairs: a `bool` or an `int` result keeps its own type, at zero (design
                    // principles 9.9), and its lift is `(value, zero)`. The law's answer is the one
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
            };
        // The lifted **value** of one node: the node `Lift<type>` is written on, in the one place
        // the law is turned into graph. It answers the same node the walk hands a reader wherever
        // `Lift<type>` is the pair (that value is carried as the walk's two halves, so its lifted
        // value is `valueOf`), and it answers a *new* node only where the value itself is what
        // lifts:
        //   - a function: `jvp(v)`, the operator whose answer is the lifted function -- its static
        //     code lifted, its captures lifted the same way, exactly as a program's `jvp(v)` is;
        //   - a tuple that lifts by component: the node the walk already made for it, whose members
        //     were built by this same function.
        // Nothing here asks what kind a member is: the shape came from `liftedShapeOf`, and these
        // are its three cases.
        const auto liftedValueOf = [&draft, &copyOf, &valueOf, &tangentOf, &liftedPair](
                                       gc_node_ref_t ref,
                                       Type *type) -> gc_node_ref_t {
            if (valueOf[ref] != rt::kInvalidNodeRef) {
                return valueOf[ref];
            }
            if (copyOf[ref] == rt::kInvalidNodeRef || type == nullptr) {
                return rt::kInvalidNodeRef;
            }
            const LiftedShape shape = liftedShapeOf(type);
            if (shape.type == nullptr) {
                // The law answers nothing for this type: the value is carried as it stands.
                return copyOf[ref];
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
                    const auto *copiedNode = draft.node(copyOf[ref]);
                    if (copiedNode != nullptr && copiedNode->header.dataType == type) {
                        valueLeg = copyOf[ref];
                    }
                }
                if (valueLeg == rt::kInvalidNodeRef || tangentOf[ref] == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                return liftedPair(type, valueLeg, tangentOf[ref]);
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
            const gc_node_ref_t made    = draft.addOperNode(shape.type, nullptr, "transforms:jvp");
            const gc_node_ref_t operand = copyOf[ref];
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(&operand, 1));
            return made;
        };
        // The body's result of a LOOP node and the loop's own value are the same shape (see
        // `liftedLoopValueType`): the state values first, then what the collection slots keep. The
        // state components are the pair -- one per component -- and the collection components are
        // spliced back as they stand, so the node's type and the body's result cannot contradict
        // each other: both are `liftedLoopValueType` of their own tuple.
        const auto liftedLoopBodyResult = [&draft,
                                           &valueTypeOf,
                                           &pairOf,
                                           &liftedPair,
                                           &fillTupleOf,
                                           &liftedLoopValueType,
                                           &valueOf,
                                           &membersOfFill,
                                           &function,
                                           &copyOf,
                                           &tangentOf](
                                              gc_node_ref_t exit,
                                              size_t collectionCount,
                                              size_t stateCount,
                                              bool liftCollections) -> gc_node_ref_t {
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
            const rt::DraftNodeHeader *exitCopyHeader = draft.header(exitCopy);
            Type *exitCopyType =
                exitCopyHeader != nullptr ? const_cast<Type *>(exitCopyHeader->dataType) : nullptr;
            // The copy has pairs when it was written with a pair for each state that has one. A
            // tuple of values that lifts as a whole (a struct state) is copied as the plain tuple
            // and its tangent is the tuple of the tangents, which is the other reading below.
            bool copyHasPairs = exitCopyType != nullptr &&
                                exitCopyType->code() == camel::core::type::TypeCode::Tuple &&
                                static_cast<TupleType *>(exitCopyType)->size() == tuple->size();
            for (size_t j = 0; copyHasPairs && j < stateCount; ++j) {
                if (TupleType *statePair = pairOf(tuple->typeAt(j)); statePair != nullptr) {
                    const Type *held = static_cast<TupleType *>(exitCopyType)->typeAt(j);
                    copyHasPairs = held == statePair || statePair->equals(const_cast<Type *>(held));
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
                // The member the fill was written with is already the lifted member -- the pair
                // built from the member's value and tangent nodes, or the value itself -- so it is
                // used as it stands: projecting the fill instead would make a member read the other
                // members, and the value half of the cut would read a tangent.
                if (const auto filled = membersOfFill.find(exitCopy);
                    copyHasPairs && filled != membersOfFill.end() && j < filled->second.size() &&
                    filled->second[j] != rt::kInvalidNodeRef) {
                    members.push_back(filled->second[j]);
                    continue;
                }
                if (pairOf(tuple->typeAt(j)) == nullptr) {
                    const gc_node_ref_t half =
                        draft.addMemberReadNode(tuple->typeAt(j), static_cast<uint32_t>(j));
                    draft.setNormInputs(half, std::span<const gc_node_ref_t>(&exitCopy, 1));
                    members.push_back(half);
                    continue;
                }
                if (copyHasPairs) {
                    TupleType *pairType = pairOf(tuple->typeAt(j));
                    const gc_node_ref_t held =
                        draft.addMemberReadNode(pairType, static_cast<uint32_t>(j));
                    draft.setNormInputs(held, std::span<const gc_node_ref_t>(&exitCopy, 1));
                    const gc_node_ref_t half =
                        draft.addMemberReadNode(pairType->typeAt(0), static_cast<uint32_t>(0));
                    draft.setNormInputs(half, std::span<const gc_node_ref_t>(&held, 1));
                    const gc_node_ref_t halfTangent =
                        draft.addMemberReadNode(pairType->typeAt(1), static_cast<uint32_t>(1));
                    draft.setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&held, 1));
                    members.push_back(liftedPair(tuple->typeAt(j), half, halfTangent));
                    continue;
                }
                if (exitTangent == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t half =
                    draft.addMemberReadNode(tuple->typeAt(j), static_cast<uint32_t>(j));
                draft.setNormInputs(half, std::span<const gc_node_ref_t>(&exitCopy, 1));
                const gc_node_ref_t halfTangent =
                    draft.addMemberReadNode(tuple->typeAt(j), static_cast<uint32_t>(j));
                draft.setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&exitTangent, 1));
                members.push_back(liftedPair(tuple->typeAt(j), half, halfTangent));
            }
            std::vector<gc_node_ref_t> collectedTangents;
            for (size_t c = 0; c < collectionCount; ++c) {
                const size_t index = stateCount + c;
                if (liftCollections) {
                    // The member the body collects and its tangent: the halves of the pair the
                    // fill was written with, or the same place of the value tuple and of the
                    // tangent tuple.
                    TupleType *memberPair = pairOf(tuple->typeAt(index));
                    gc_node_ref_t value   = rt::kInvalidNodeRef;
                    gc_node_ref_t tangent = rt::kInvalidNodeRef;
                    const auto filled     = membersOfFill.find(exitCopy);
                    // The member the fill was written with is the pair only when it was lifted as
                    // one; a plain member is read from the value tuple and the tangent tuple.
                    const bool filledPair =
                        memberPair != nullptr && filled != membersOfFill.end() &&
                        index < filled->second.size() &&
                        filled->second[index] != rt::kInvalidNodeRef &&
                        draft.header(filled->second[index]) != nullptr &&
                        draft.header(filled->second[index])->dataType != nullptr &&
                        (draft.header(filled->second[index])->dataType == memberPair ||
                         memberPair->equals(
                             const_cast<Type *>(draft.header(filled->second[index])->dataType)));
                    if (filledPair) {
                        value = draft.addMemberReadNode(memberPair->typeAt(0), 0);
                        draft.setNormInputs(
                            value,
                            std::span<const gc_node_ref_t>(&filled->second[index], 1));
                        tangent = draft.addMemberReadNode(memberPair->typeAt(1), 1);
                        draft.setNormInputs(
                            tangent,
                            std::span<const gc_node_ref_t>(&filled->second[index], 1));
                    } else if (memberPair != nullptr && exitTangent != rt::kInvalidNodeRef) {
                        value = draft.addMemberReadNode(
                            tuple->typeAt(index),
                            static_cast<uint32_t>(index));
                        draft.setNormInputs(value, std::span<const gc_node_ref_t>(&exitCopy, 1));
                        tangent = draft.addMemberReadNode(
                            memberPair->typeAt(1),
                            static_cast<uint32_t>(index));
                        draft.setNormInputs(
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
                const gc_node_ref_t kept =
                    draft.addMemberReadNode(tuple->typeAt(index), static_cast<uint32_t>(index));
                draft.setNormInputs(kept, std::span<const gc_node_ref_t>(&exitCopy, 1));
                members.push_back(kept);
            }
            members.insert(members.end(), collectedTangents.begin(), collectedTangents.end());
            return fillTupleOf(liftedType, members);
        };
        // A branch is a property of the *graph*, not of a node: its arms are regions, the value
        // they yield is the Join's, and an arm yields the pair of that value in the lifted graph --
        // so the Join's type is the pair of the value it yields, and the Join has to exist before
        // the Brch that names it. Regions and the two nodes are made here; the walk copies nodes as
        // it does anywhere else; the wiring (condition, arm exits, back-references) is done after
        // it, from the original graph's own structure. The action *sequence* is the one every
        // writer of a branch uses (src/passes/opt/defun/defunctionalize.cpp); what a branch means
        // for `jvp` is decided here and nowhere else.
        // Regions are lifted *after* the branch pre-pass below, not before it: an arm's region is
        // the branch's own and the branch makes it (`addArm`), which is also what writes its owner.
        // The order is: pre-pass (the two nodes of every branch, then every region with its owner)
        // -> walk (copies nodes) -> wiring (conditions, arm results, back-references). The two
        // readers of an arm region (:3117 the insert region, :3125 the result) are in that last
        // step, after the walk.
        std::vector<uint32_t> liftedRegion(
            function.regionCount() > 0 ? function.regionCount() : 1,
            0);
        std::unordered_map<gc_node_ref_t, gc_node_ref_t>
            liftedJoin; // the original Join -> its copy
        std::
            unordered_map<gc_node_ref_t, rt::BranchHandle<std::remove_reference_t<decltype(draft)>>>
                branchOfBrch; // a Brch -> the branch it is (the Join made before it)
        std::unordered_map<gc_node_ref_t, Type *>
            joinTypeOfBrch; // a Brch -> the type its Join takes
        // A branch is begun in the region its source branch stands in, so its Join and Brch are
        // nodes of that region of the lifted graph: a branch inside a loop's condition or body is
        // a branch of that region, and a Join left in the function's own body would read a Brch
        // that runs only inside the loop. The regions are made in order, parents first, and the
        // branches standing in a region are begun as soon as it exists.
        const auto beginBranchesIn = [&](uint32_t sourceRegion, uint32_t liftedIn) {
            draft.setInsertRegion(liftedIn);
            for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
                const rt::GCNode *node = nodeOf(function, ref);
                if (node == nullptr || node->kind != rt::GCNodeKind::Brch ||
                    function.nodeRegion(ref) != sourceRegion) {
                    continue;
                }
                const gc_node_ref_t joinRef = function.view().branchValueOf(ref);
                if (joinRef == rt::kInvalidNodeRef) {
                    continue;
                }
                const rt::GCNode *join = nodeOf(function, joinRef);
                if (join == nullptr) {
                    continue;
                }
                // The Join's type is the pair of the value it yields: an arm yields the pair in the
                // lifted graph, so the node that joins the arms is the pair's type -- the value's
                // own
                // (`pairTypeOf`), not one type written for the whole transform.
                TupleType *joinPairType = pairOf(join->dataType());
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
                if (branchOfBrch.contains(ref)) {
                    // The same Brch met twice is one branch with one handle: a second handle would
                    // be begun and closed by nobody (the Join closes the first), and it would be
                    // left in the draft.
                    continue;
                }
                auto branch              = rt::beginBranch(draft);
                const gc_node_ref_t made = branch.join();
                liftedJoin[joinRef]      = made;
                joinTypeOfBrch[ref]      = joinType;
                if (!branchOfBrch.contains(ref)) {
                    branchOfBrch.try_emplace(ref, std::move(branch));
                }
                if (joinPairType != nullptr) {
                    // The Join carries the pair itself: an arm writes the pair into it, so a reader
                    // of the join -- the exit among them -- already holds the pair and must not
                    // take it apart.
                    pairIsTheCopy.insert(joinRef);
                }
            }
            draft.setInsertRegion(0);
        };
        beginBranchesIn(0, 0);
        for (uint32_t r = 1; r < function.regionCount(); ++r) {
            const rt::GCRegion *from = function.region(r);
            if (from == nullptr) {
                continue;
            }
            const uint32_t parent =
                from->parent < liftedRegion.size() ? liftedRegion[from->parent] : 0;
            if (from->kind == rt::GCRegionKind::Arm) {
                // The branch's own region, made in arm order: `addArm` writes the same kind, the
                // same parent and the same number the generic clone below writes, and names the
                // owner the clone left unset.
                const auto branchAt = branchOfBrch.find(from->owner);
                GUARD(
                    branchAt != branchOfBrch.end(),
                    "an arm region whose branch is not a branch of this graph");
                liftedRegion[r] = branchAt->second.addArm(parent);
                beginBranchesIn(r, liftedRegion[r]);
                continue;
            }
            liftedRegion[r] = draft.addRegion(from->kind, parent, rt::kInvalidNodeRef, from->index);
            beginBranchesIn(r, liftedRegion[r]);
        }
        // Every exit that leaves the lift with a branch begun and not closed gives the branches up:
        // the draft it was writing is dropped, so there is no branch to close. Not an exit: the
        // `complete = false; break;` paths, which fall through to the one check below.
        const auto discardBranches = [&]() {
            for (auto &entry : branchOfBrch) {
                if (entry.second.state() == rt::BranchState::Open) {
                    entry.second.discard();
                }
            }
        };
        // A lift that stops for any reason leaves its draft to be dropped, so a branch still open
        // when the function returns is given up rather than left for the handle to report: the
        // refusal that stopped the lift is what the caller is told.
        struct DiscardOnExit {
            decltype(discardBranches) &discard;
            ~DiscardOnExit() { discard(); }
        } discardOnExit{discardBranches};
        // A function value is made before the walk, not when the walk reaches it: a call names its
        // callee through the *value*, and the call may be written before the value in node order.
        // Each original callee graph is lifted once (state.callees), which is what makes two calls
        // of one function one graph.
        std::unordered_map<gc_node_ref_t, GraphId> liftedCalleeOf;
        // Which values of this body can carry a direction. A value can when it is one of the
        // lifted graph's parameters (an ordinary one, a `with` one that moves, or a port of a
        // region or loop, which is taken to move), or when anything it is computed from can; a
        // constant, a captured value and a `with` value that does not move cannot. This is read
        // before the walk, because the callee a call lifts is chosen by it, and it only has to be
        // **safe**: a value it says moves and whose tangent turns out to be the zero costs a zero
        // in a port, and a value it says does not move but does would be a wrong number, which the
        // walk checks (`refuseMovingWith`).
        std::vector<bool> mayMove(function.nodeCount(), false);
        // The order the body is read in: every node after the nodes it reads (`node_order.h`). A
        // body a rewrite or the front end's effect chain wrote has readers numbered before their
        // operands (a module variable's read sits after the sum that uses it in id order), and a
        // walk in id order meets the reader first.
        const std::vector<gc_node_ref_t> walkOrder = dependencyOrderOf(function);
        std::vector<size_t> rankOf(function.nodeCount(), 0);
        for (size_t at = 0; at < walkOrder.size(); ++at) {
            rankOf[walkOrder[at]] = at;
        }
        for (const gc_node_ref_t ref : walkOrder) {
            if (nodeOf(function, ref) == nullptr) {
                continue;
            }
            if (nodeCaseOf(function, ref) == NodeCase::Port) {
                mayMove[ref] = parameterOf.contains(ref) ||
                               (!withPortOf.contains(ref) && !capturePortOf.contains(ref));
                continue;
            }
            const auto reads = [&](std::span<const gc_node_ref_t> inputs) {
                for (gc_node_ref_t input : inputs) {
                    if (input < function.nodeCount() && rankOf[input] < rankOf[ref] &&
                        mayMove[input]) {
                        return true;
                    }
                }
                return false;
            };
            bool moves = reads(function.normInputsOf(ref)) || reads(function.withInputsOf(ref)) ||
                         reads(function.ctrlInputsOf(ref));
            for (const camel::graph::NodeRef edge :
                 function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                moves = moves || (edge < function.nodeCount() && rankOf[edge] < rankOf[ref] &&
                                  mayMove[edge]);
            }
            mayMove[ref] = moves;
        }
        // The `with` positions of the call at `ref` whose argument can carry a direction and whose
        // type has a tangent space (`liftSignature`'s `movingWith`). A `var` `with` is a cell the
        // body writes and is never one of them.
        const auto movingWithOf = [&](gc_node_ref_t ref,
                                      const FunctionType *calledType) -> uint32_t {
            uint32_t mask = 0;
            if (calledType == nullptr) {
                return mask;
            }
            const std::span<const gc_node_ref_t> withArgs = function.withInputsOf(ref);
            for (size_t i = 0; i < withArgs.size() && i < calledType->withTypesCount() && i < 32;
                 ++i) {
                const gc_node_ref_t input = withArgs[i];
                if (input >= function.nodeCount() || !mayMove[input] ||
                    calledType->withIsVarAt(i) || calledType->withTypeAt(i) == nullptr ||
                    !(camel::core::tangentSpaceOf(calledType->withTypeAt(i)).hasSpace() ||
                      camel::core::hasPartialTangent(calledType->withTypeAt(i)))) {
                    continue;
                }
                mask |= 1U << i;
            }
            return mask;
        };
        // The set each call lifts its callee for, filled by the pre-pass below and read by the
        // walk.
        std::unordered_map<gc_node_ref_t, uint32_t> movingWithAt;
        // The calls whose callee takes no ordinary parameter. The pre-pass below names them and the
        // walk copies them as values (the `Func` case): such a call has no lifted graph to call,
        // and its tangent is the zero of its own type.
        std::unordered_set<gc_node_ref_t> constantCalls;
        // The calls of a function declared with `#vjp(rule)`, with the stub each is lifted to.
        std::unordered_map<gc_node_ref_t, GraphId> reverseStubAt;
        // A `Func` node names its callee graph and is one of two things: the call itself (the type
        // is the **answer**, `callValueTypeOf`) or a function **value** (the type is the callee's
        // own function type -- what `addFuncNode(callee, funcType())` writes for a value). The two
        // are told apart by the node's type against the callee's, and **not** by "the value is a
        // function": a call whose answer is itself a function -- `vjp(f)` answers the pullback --
        // has a function-typed value and is still a call. Reading the answer's kind alone wrote
        // that call as a value: its arguments were never wired, and the node was typed with the
        // callee's lifted *signature* instead of the answer the callee hands on, which is a call
        // node the edge invariants refuse: a call node whose declared answer is not the answer its
        // callee hands on, with its arguments never wired.
        auto isFunctionValueNode = [&](gc_node_ref_t ref, const auto &graph) {
            const rt::GCNode *candidate = nodeOf(function, ref);
            if (candidate == nullptr || candidate->dataType() == nullptr ||
                candidate->dataType()->code() != camel::core::type::TypeCode::Function) {
                return false;
            }
            FunctionType *own = graph.funcType();
            return own != nullptr && (candidate->dataType() == own ||
                                      const_cast<Type *>(candidate->dataType())->equals(own));
        };
        // The call of an `#impl` function is one OPER of its kernel, and the kernel carries no
        // meaning (design principles 10.4: the body is the semantics, the kernel is the execution).
        // Such a node is read as the direct call of the body it stands for -- the `with` inputs of
        // the OPER are the function's `with` arguments and its ordinary inputs the ordinary ones,
        // the order the body's ports are in -- and so is lifted, split and transposed like any call
        // of a Camel function; the kernel's own rule is never asked.
        std::unordered_map<gc_node_ref_t, GraphId> implCalleeAt;
        const auto calleeIdAt = [&](gc_node_ref_t ref) -> GraphId {
            const auto at = implCalleeAt.find(ref);
            return at != implCalleeAt.end() ? at->second : function.calleeIdOf(ref);
        };
        auto liftFuncValue = [&](gc_node_ref_t ref) -> bool {
            const GraphId calleeId = calleeIdAt(ref);
            if (!rt::isValid(calleeId)) {
                return false;
            }
            auto *callee = program->graph(calleeId);
            if (callee == nullptr) {
                return false;
            }
            // A function that declares a rule other than `#vjp` has the derivative that rule gives
            // too, and this transform does not read those: lifting the body would answer a
            // different function than the declaration states, so the call is refused by name.
            // `#vjp(rule)` is read where the callee is lifted, below.
            const bool declaresReverse = callee->declaredRule("vjp").has_value();
            if (!callee->ruleGraphs().empty() && !declaresReverse) {
                refusal.refusedOrigin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                refusal.refusedConstruct = "a call of a function declared with a derivative rule";
                refusal.refusedWhy       = std::format(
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
            // tangent are `(value, zero)`, the same reading design principles 9.9 gives a captured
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
            const bool answersNoTangentSpace =
                calledType != nullptr &&
                !camel::core::tangentSpaceOf(calledType->exitType()).hasSpace();
            // A call whose `with` argument carries a direction is not a constant even when the
            // callee takes no ordinary parameter: the callee reads that weight, so its answer
            // moves with it, and the callee is lifted with the weight as a parameter.
            const uint32_t moving =
                isFunctionValue || answersNoTangentSpace ? 0 : movingWithOf(ref, calledType);
            if (!isFunctionValue && calledType != nullptr &&
                ((calledType->normTypesCount() == 0 && moving == 0) || answersNoTangentSpace)) {
                constantCalls.insert(ref);
                return true;
            }
            if (declaresReverse) {
                // A call of such a function is lifted to the original call and a call of its stub,
                // not to a lifted callee: the declaration is its derivative (`reverseStubOf`).
                const auto origin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                if (isFunctionValue) {
                    refusal.refusedOrigin    = origin;
                    refusal.refusedConstruct = "a function declared with `#vjp(rule)`, as a value";
                    refusal.refusedWhy       = std::format(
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
            movingWithAt[ref] = moving;
            GraphId liftedCallee;
            const auto at = state.callees.find(calleeKey(calleeId, moving));
            if (at == state.callees.end()) {
                liftedCallee = group.reserve(
                    "jvp_of_" + std::string(callee->name()),
                    "jvp_of_" + std::string(callee->name()));
                state.callees.emplace(calleeKey(calleeId, moving), liftedCallee);
                // The lift this starts is a **callee's**: it is called from a body that is itself
                // lifted, and it keeps the same lifted signature the top-level one has -- values,
                // tangents, and the callee's own `with` list (`liftSignature`).
                JvpGraph sub;
                const bool lifted =
                    liftGraph(state, *callee, calleeName, calleeId, liftedCallee, os, sub, moving);
                if (!lifted) {
                    refusal = std::move(sub);
                    return false;
                }
            } else {
                liftedCallee = at->second;
            }
            // The signature the call site fills in has to be the one the callee's lift declared,
            // and it is already there (the lift recorded it): asking for it again is how the two
            // could drift apart.
            FunctionType *calleeSignature = liftSignature(callee->funcType(), moving);
            if (calleeSignature == nullptr) {
                return false;
            }
            // The call reaches the lifted callee through this node, so the callee is a dependency
            // of this graph by the reference table's own rule (a FUNC node names its callee).
            liftedCalleeOf[ref] = liftedCallee;
            draft.addDependency(liftedCallee);
            return true;
        };
        // The FUNC nodes, read off the view: `nodes()` is every place the view has a node at, and
        // `kindOf` answers `Func` for exactly the places the stored kind said `Func` for -- the
        // places the view does not have (a JOIN, a placeholder, a tombstone) cannot be a FUNC node,
        // so the set of nodes this loop lifts is the same one the numbering walk lifted.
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
                    refusal.refusedOrigin =
                        static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                    refusal.refusedConstruct = "a call of an `#impl` function";
                    refusal.refusedWhy       = reason;
                    os << "REINTERP jvp function=" << name
                       << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                    noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                    return false;
                }
                implCalleeAt[ref] = body->id();
            } else if (function.view().kindOf(ref) != camel::graph::NodeKind::Func) {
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
        for (std::uint8_t kind = 0; kind <= static_cast<std::uint8_t>(rt::GCNodeKind::Gate);
             ++kind) {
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
        // The *element* port of a `for` loop's body region: the value one round takes out of the
        // array the loop iterates. It is not the loop's state, and it is not lifted into a pair --
        // the array it comes from is not a differentiated value (design principles 9.9: a loop may
        // read an iterable, and the gradient stops at the read), so the round's element arrives as
        // it stands and its tangent is the zero of its own type. Pairing it -- which `pairOf` does
        // for any `float` -- makes the body take `(float, float)` out of an array of `float`, and
        // no back end accepts a loop whose element type and array element type differ
        // (`Runtime graph ... has LOOP node N: its body takes elements of type '(float, float)'
        // from an array of 'float'`).
        std::unordered_set<gc_node_ref_t> loopElementPorts;
        // The element ports that take the pair (element, its tangent), and the loops that walk the
        // zipped arrays to hand it.
        std::unordered_set<gc_node_ref_t> liftedElementPorts;
        std::unordered_set<gc_node_ref_t> liftedElementLoops;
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
                if (part == nullptr || part->owner != ref ||
                    part->kind != rt::GCRegionKind::LoopBody) {
                    continue;
                }
                const std::vector<gc_node_ref_t> ports = idListOf(function.regionPorts(region));
                if (!ports.empty()) {
                    loopElementPorts.insert(ports.front());
                    // An array that can carry a direction hands its body the element **and** that
                    // element's tangent: the loop walks the two arrays together, one pair a round.
                    const std::span<const gc_node_ref_t> loopInputsOf = function.normInputsOf(ref);
                    const rt::GCNode *portNode = nodeOf(function, ports.front());
                    if (!loopInputsOf.empty() && loopInputsOf.front() < function.nodeCount() &&
                        loopBody->kind == camel::core::LoopKind::For &&
                        mayMove[loopInputsOf.front()] && portNode != nullptr &&
                        portNode->dataType() != nullptr &&
                        pairOf(portNode->dataType()) != nullptr) {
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
        // The ports of a loop's regions, made before the walk. A condition's ports are the values
        // the loop carries and nothing else, so each takes the same pair its body's port does and
        // the condition reads the value half through a projection of its own. A body's ports are
        // the round's element and the values it carries, and the front end can write them *after*
        // the nodes that read them: a tuple state becomes one variable per component when the
        // region is closed, so the port `s.0` reads can land past the `+` that reads it (measured:
        // `:op/mul_d` at node 5 reading port 11 in a body of five nodes). The walk is in node order
        // (above), and a reader whose operand is not made yet refuses the whole lift -- a refusal
        // that says "this function has no forward transform" about a body that is perfectly
        // differentiable. The ports are therefore made here, the same "made before the walk" a join
        // gets, and the walk's port case finds them and only wires them.
        for (uint32_t region = 1; region < function.regionCount(); ++region) {
            const rt::GCRegion *part = function.region(region);
            if (part == nullptr || (part->kind != rt::GCRegionKind::LoopBody &&
                                    part->kind != rt::GCRegionKind::LoopCond)) {
                continue;
            }
            if (region < liftedRegion.size()) {
                draft.setInsertRegion(liftedRegion[region]);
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
                    copyOf[port] =
                        draft.addPortNode(elementPair, draft.allocateRuntimeSlot(elementPair));
                    const gc_node_ref_t pairOfElement = copyOf[port];
                    const gc_node_ref_t half          = draft.addMemberReadNode(portType, 0);
                    draft.setNormInputs(half, std::span<const gc_node_ref_t>(&pairOfElement, 1));
                    const gc_node_ref_t halfTangent = draft.addMemberReadNode(portType, 1);
                    draft.setNormInputs(
                        halfTangent,
                        std::span<const gc_node_ref_t>(&pairOfElement, 1));
                    valueOf[port]   = half;
                    tangentOf[port] = halfTangent;
                } else if (loopElementPorts.contains(port)) {
                    // The round's element: a value the array hands in, with no tangent of its own.
                    copyOf[port] = draft.addPortNode(portType, draft.allocateRuntimeSlot(portType));
                    if (pairOf(portType) != nullptr) {
                        tangentOf[port] = zeroConstantFor(portType);
                    }
                } else {
                    // A carried state: the port takes the pair, and the body reads the two halves
                    // through projections -- the one shape a lifted loop's region can have.
                    TupleType *statePair = pairOf(portType);
                    Type *type   = statePair != nullptr ? static_cast<Type *>(statePair) : portType;
                    copyOf[port] = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
                    if (statePair != nullptr) {
                        const gc_node_ref_t pairOfState = copyOf[port];
                        const gc_node_ref_t half        = draft.addMemberReadNode(portType, 0);
                        draft.setNormInputs(half, std::span<const gc_node_ref_t>(&pairOfState, 1));
                        const gc_node_ref_t halfTangent = draft.addMemberReadNode(portType, 1);
                        draft.setNormInputs(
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
        draft.setInsertRegion(0);
        // The tangent slot one argument of a call fills in the lifted callee's list. Both call
        // shapes ask it -- a call by name (`Func`) and a call through a value (`Call`) -- because
        // both hand the lifted callee the same list: the value of every argument, then the tangent
        // of each, in the same order (`liftSignature`).
        //
        // The tangent of a value with no tangent space is the `()` slot the lifted signature writes
        // for it: the slot is a port there, so the call has to fill it, and a `()` value is the
        // only thing that fits. One node, shared: it is a constant.
        gc_node_ref_t emptyTangent = rt::kInvalidNodeRef;
        const auto tangentSlotOf   = [&](gc_node_ref_t input, const rt::GCNode *in) {
            if (in != nullptr && (pairOf(in->dataType()) != nullptr ||
                                  camel::core::hasPartialTangent(in->dataType()))) {
                if (tangentOf[input] == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                return tangentOf[input];
            }
            // A discrete value is its own tangent space, and its cotangent is the zero of that
            // type (design principles 9.9 and 7.18): the machinery keeps
            // no place to accumulate in for such a value, which is its own choice, but the
            // answer it hands to a reader is a zero, not a refusal and not a value with no
            // data. Asked of every value: the empty tuple below is shared, and a value of a
            // discrete type must not receive the one an earlier value with no tangent space
            // at all (a function) cached.
            Type *const valueType = in != nullptr ? in->dataType() : nullptr;
            if (const std::optional<slot_t> discreteZero =
                    camel::core::discreteZeroSlot(valueType)) {
                return draft.materializeStaticValue(
                    *discreteZero,
                    valueType,
                    rt::kGCNodeFlagConstant);
            }
            // Only a type with no tangent space at all -- a `string`, a function -- gets the
            // empty tuple.
            if (emptyTangent == rt::kInvalidNodeRef) {
                emptyTangent = draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                        ::Tuple::create(0, mm::autoSpace())),
                    emptyTupleType());
            }
            return emptyTangent;
        };
        // A `with` argument that carries a direction the lifted callee has no port for is refused.
        // The callee keeps a `with` value as a value (`liftSignature`) unless the call lifts it as
        // a parameter (`movingWith`, which `allowed` holds); handing a direction to one that
        // is neither would drop that leg of the derivative and answer the rest as if it were all of
        // it. `k * k * k + x` with `x` passed as `cube_in<x>()` is that shape, and a zero tangent
        // for `x` there is a wrong number, so the lift stops and names the callee and the `with`
        // parameter. Only a tangent known to be zero before anything runs
        // (`isStructuralZeroTangent`) lets the value through. A call through a function value is
        // the case this is for: its graph is known only at run time, so no port can be made.
        //
        // `callee` is the graph the call names, or null for a call through a function value;
        // `firstWith` is the position of the first `with` argument among the call's `with`
        // inputs (a call through a value has the callee value first).
        const auto refuseMovingWith = [&](gc_node_ref_t call,
                                          const rt::GCGraph *callee,
                                          size_t firstWith,
                                          uint32_t allowed) -> bool {
            const std::vector<gc_node_ref_t> withArgs = idListOf(function.withInputsOf(call));
            for (size_t i = firstWith; i < withArgs.size(); ++i) {
                const gc_node_ref_t input = withArgs[i];
                if (input >= function.nodeCount() || tangentOf[input] == rt::kInvalidNodeRef ||
                    isStructuralZeroTangent(draft.view(), zeroMade, tangentOf[input])) {
                    continue;
                }
                const size_t position = i - firstWith;
                if (position < 32 && (allowed >> position & 1U) != 0) {
                    continue;
                }
                std::string parameter = std::format("#{}", position);
                if (callee != nullptr && position < callee->withPorts().size()) {
                    const std::string_view portName =
                        callee->nodeName(callee->withPorts()[position]);
                    if (!portName.empty()) {
                        parameter = std::format("`{}`", portName);
                    }
                }
                const std::string calleeName =
                    callee != nullptr ? std::format("`{}`", callee->name()) : "a function value";
                refusal.refusedOrigin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(call));
                refusal.refusedConstruct =
                    "a call that hands a value with a tangent to a `with` parameter";
                refusal.refusedWhy = std::format(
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
        };
        // The node whose step stopped the walk: the first one the walk was on when `complete` went
        // false (the walk goes on after a step gives up, so the last node is not the one that
        // stopped it).
        gc_node_ref_t stoppedAt = rt::kInvalidNodeRef;
        gc_node_ref_t walkingOn = rt::kInvalidNodeRef;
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
            draft.setInsertRegion(
                region != 0 && region < liftedRegion.size() ? liftedRegion[region] : 0);
            // The four families read as ordinary operators (a conversion, a copy, a construction,
            // a member read) are cases by operator; every other kind is a case by its kind
            // (`node_operator.h`).
            const NodeCase nodeCase =
                implCalleeAt.contains(ref) ? NodeCase::Func : nodeCaseOf(function, ref);
            if (node != nullptr && node->kind == rt::GCNodeKind::Oper && ref >= 20) {
            }
            switch (nodeCase) {
            case NodeCase::Port: {
                if (copied[ref]) {
                    // A loop body's port, made before the walk so that a reader whose port is
                    // written after it finds it there (see the pre-pass above).
                    break;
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
                    break;
                }
                // A `with` parameter of the body is the port made for it above: the caller's
                // captured value, read as the body read it. Its tangent is the zero of its own type
                // -- a captured value does not move in forward mode (design principles 9.9's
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
                    break;
                }
                // A value the body captured from where it was written: it enters by the port made
                // for it above, and it does not move -- the same rule the `with` parameter one arm
                // up follows (design principles 9.9's ruleset: `reinterpret<jvp>` lifts a captured
                // value to a zero tangent), so its tangent is the zero of its own type and there is
                // no second port to hand a direction in.
                const auto captured = capturePortOf.find(ref);
                if (captured != capturePortOf.end()) {
                    copyOf[ref] = captured->second;
                    if (camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
                        tangentOf[ref] = zeroConstantFor(node->dataType());
                        if (tangentOf[ref] == rt::kInvalidNodeRef) {
                            // An extent the type leaves open: the zero is the value's shape, made
                            // where the value is (see `zeroOfValueAtRunTime`).
                            tangentOf[ref] = zeroOfValueAtRunTime(copyOf[ref], node->dataType());
                        }
                    }
                    copied[ref] = true;
                    ++copiedKinds;
                    break;
                }
                // A port of a loop's body region is a loop variable, and one the transform carries
                // a pair for is the carried state: the loop carries the pair, so this port is a
                // pair port and the body reads its halves through projections.
                const uint32_t portRegion = function.nodeRegion(ref);
                const rt::GCRegion *portRegionBody =
                    portRegion != 0 ? function.region(portRegion) : nullptr;
                if (loopElementPorts.contains(ref) && liftedElementPorts.contains(ref)) {
                    // Made before the walk, with its two halves.
                    break;
                }
                if (loopElementPorts.contains(ref)) {
                    // The round's element: a value the array hands in, with no tangent of its own.
                    copyOf[ref] = draft.addPortNode(
                        node->dataType(),
                        draft.allocateRuntimeSlot(node->dataType()));
                    if (pairOf(node->dataType()) != nullptr) {
                        tangentOf[ref] = zeroConstantFor(node->dataType());
                    }
                    copied[ref] = true;
                    ++copiedKinds;
                    break;
                }
                if (portRegionBody != nullptr &&
                    portRegionBody->kind == rt::GCRegionKind::LoopBody) {
                    TupleType *statePair = pairOf(node->dataType());
                    const bool carried   = statePair != nullptr;
                    camel::core::type::Type *portType =
                        carried ? static_cast<Type *>(statePair) : node->dataType();
                    copyOf[ref] = draft.addPortNode(portType, draft.allocateRuntimeSlot(portType));
                    if (carried) {
                        const gc_node_ref_t pairOfState = copyOf[ref];
                        const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                        draft.setNormInputs(half, std::span<const gc_node_ref_t>(&pairOfState, 1));
                        const gc_node_ref_t halfTangent =
                            draft.addMemberReadNode(node->dataType(), 1);
                        draft.setNormInputs(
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
                    copyOf[ref] = draft.addPortNode(
                        node->dataType(),
                        draft.allocateRuntimeSlot(node->dataType()));
                    copied[ref] = true;
                    ++copiedKinds;
                }
                break;
            }
            case NodeCase::Data: {
                const std::optional<slot_t> constant = function.view().constantOf(ref);
                if (constant.has_value()) {
                    // Interned types are never written through: the cast is the same one
                    // `split.cpp#exitHalvesOf` makes of `typeOf`, and `dataType()` answered a
                    // non-const pointer for the same object.
                    Type *const constantType = const_cast<Type *>(function.view().typeOf(ref));
                    copyOf[ref]              = draft.materializeStaticValue(
                        *constant,
                        constantType,
                        rt::kGCNodeFlagConstant);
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
                break;
            }
            case NodeCase::Bind: {
                // A closure made in this body: copied as the closure it is, over the copies of what
                // it captured, and a function value's lift is written where the value is read
                // (`liftedValueOf`). A closure has no tangent of its own.
                const auto bound = bindOf(function, ref);
                if (!bound) {
                    break;
                }
                std::vector<gc_node_ref_t> captures;
                captures.reserve(bound->captures.size());
                bool allCopied = true;
                for (const gc_node_ref_t member : bound->captures) {
                    if (member >= function.nodeCount() || !copied[member]) {
                        allCopied = false;
                        break;
                    }
                    captures.push_back(
                        valueOf[member] != rt::kInvalidNodeRef ? valueOf[member] : copyOf[member]);
                }
                if (!allCopied) {
                    break;
                }
                copyOf[ref] = draft.addBindNode(bound->target, node->dataType(), captures);
                draft.addDependency(bound->target);
                copied[ref] = true;
                ++copiedKinds;
                break;
            }
            case NodeCase::Fill: {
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
                // the tuple of the tangents of its parts (design principles 9.9), and that is the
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
                    break;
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
                const bool liftsByComponent =
                    fillShape.type != nullptr && !fillShape.pair && node->dataType() != nullptr &&
                    node->dataType()->code() == camel::core::type::TypeCode::Tuple &&
                    pairOf(node->dataType()) != nullptr;
                // A tuple with no tangent space of its own may still carry members that have one:
                // a loop's state is `(int.., bool, float)` over a range, and the accumulator's
                // derivative is the whole point of the lift. Such a tuple is lifted member by
                // member -- a member with a pair becomes that pair, a member with no tangent space
                // stays the value it is -- which is the rule `liftedLoopValueType` writes for the
                // loop's own value, read here for the fill that builds it.
                Type *mixedFillType  = mixedMemberTypeOf(node->dataType());
                const Type *fillType = liftsByComponent           ? fillShape.type
                                       : mixedFillType != nullptr ? mixedFillType
                                                                  : node->dataType();
                // A struct that lifts member by member is built as the tuple of its members' lifts
                // (`mixedMemberTypeOf`), so the construction is a tuple's -- and it lists every
                // field, because the struct template its slots would fall back to is not a value of
                // that tuple type: a field the source leaves to its template (a constant) is listed
                // here with the constant's own node.
                const bool structToTuple =
                    mixedFillType != nullptr &&
                    node->dataType()->code() == camel::core::type::TypeCode::Struct;
                std::vector<gc_node_ref_t> values;
                std::vector<gc_node_ref_t> memberTangents;
                std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> memberParts;
                values.reserve(members.size());
                memberTangents.reserve(members.size());
                bool allCopied = true;
                for (gc_node_ref_t member : members) {
                    if (member >= function.nodeCount() || !copied[member]) {
                        const rt::GCNode *mf =
                            member < function.nodeCount() ? nodeOf(function, member) : nullptr;
                        allCopied = false;
                        break;
                    }
                    if (mixedFillType != nullptr) {
                        const rt::GCNode *memberFace = nodeOf(function, member);
                        Type *memberType          = memberFace != nullptr
                                                        ? const_cast<Type *>(memberFace->dataType())
                                                        : nullptr;
                        const gc_node_ref_t plain = valueOf[member] != rt::kInvalidNodeRef
                                                        ? valueOf[member]
                                                        : copyOf[member];
                        memberParts.emplace_back(
                            plain,
                            pairOf(memberType) != nullptr ? tangentOf[member]
                                                          : rt::kInvalidNodeRef);
                        if (pairOf(memberType) == nullptr) {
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
                        const rt::GCNode *memberFace = nodeOf(function, member);
                        const gc_node_ref_t lifted   = liftedValueOf(
                            member,
                            memberFace != nullptr ? const_cast<Type *>(memberFace->dataType())
                                                  : nullptr);
                        if (lifted == rt::kInvalidNodeRef) {
                            allCopied = false;
                            break;
                        }
                        values.push_back(lifted);
                    } else {
                        values.push_back(
                            valueOf[member] != rt::kInvalidNodeRef ? valueOf[member]
                                                                   : copyOf[member]);
                    }
                    memberTangents.push_back(tangentOf[member]);
                }
                if (!allCopied) {
                    // A member the walk has not copied cannot be filled: the copy would name a node
                    // that is not there. Left uncopied, and the node that reads it refuses with the
                    // place, which is what a lift with no derivative for a shape owes its caller.
                    break;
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
                            pairOf(camel::core::aggregateElement(node->dataType(), field)) ==
                                nullptr) {
                            continue;
                        }
                        if (!templateSlot.has_value()) {
                            allCopied = false;
                            break;
                        }
                        Type *fieldType = camel::core::aggregateElement(node->dataType(), field);
                        const gc_node_ref_t constant = draft.materializeStaticValue(
                            structToTuple
                                ? camel::core::rtdata::fromSlot<const ::Struct *>(*templateSlot)
                                      ->slotAt(field)
                                : camel::core::rtdata::fromSlot<const ::Tuple *>(*templateSlot)
                                      ->slotAt(field),
                            fieldType,
                            rt::kGCNodeFlagConstant);
                        const bool paired = pairOf(fieldType) != nullptr;
                        const gc_node_ref_t zero =
                            paired ? zeroConstantFor(fieldType) : rt::kInvalidNodeRef;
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
                        break;
                    }
                }
                const bool typeIsTuple =
                    node->dataType() != nullptr &&
                    node->dataType()->code() == camel::core::type::TypeCode::Tuple;
                const size_t arity = typeIsTuple
                                         ? static_cast<TupleType *>(node->dataType())->size()
                                     : structToTuple ? camel::core::aggregateSize(node->dataType())
                                                     : members.size();
                const gc_node_ref_t templateCopy = !structToTuple && !norm.empty() &&
                                                           norm.front() < function.nodeCount() &&
                                                           copied[norm.front()]
                                                       ? copyOf[norm.front()]
                                                       : rt::kInvalidNodeRef;
                const gc_node_ref_t fillTemplate =
                    templateCopy != rt::kInvalidNodeRef
                        ? templateCopy
                        : draft.materializeStaticValue(
                              camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(
                                  ::Tuple::create(arity, mm::autoSpace())),
                              const_cast<Type *>(fillType));
                const std::vector<rt::gc_slot_idx_t> madeSlots(fillSlots.begin(), fillSlots.end());
                const gc_node_ref_t made = draft.addConstruction(
                    const_cast<Type *>(fillType),
                    fillTemplate,
                    values,
                    madeSlots);
                copyOf[ref] = made;
                copied[ref] = true;
                ++copiedKinds;
                if (structToTuple) {
                    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> byField(
                        arity,
                        {rt::kInvalidNodeRef, rt::kInvalidNodeRef});
                    for (size_t i = 0; i < fillSlots.size() && i < memberParts.size(); ++i) {
                        if (fillSlots[i] < arity) {
                            byField[fillSlots[i]] = memberParts[i];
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
                if (pairOf(node->dataType()) != nullptr) {
                    // The components in slot order, with a zero for every slot the payload leaves
                    // to the template. A tuple's components are its fields, at their own types; an
                    // array's are its elements, all at the element type -- both are `Self` only
                    // when every component is, which is what `pairOf` answers, so the tangent is
                    // one fill of the same shape over the components' tangents (design
                    // principles 9.9).
                    const auto *tuple =
                        typeIsTuple ? static_cast<TupleType *>(node->dataType()) : nullptr;
                    const auto *array =
                        node->dataType() != nullptr &&
                                node->dataType()->code() == camel::core::type::TypeCode::Array
                            ? static_cast<ArrayType *>(node->dataType())
                            : nullptr;
                    // A struct is built field by field the way a tuple is, and its tangent is the
                    // struct of the fields' tangents -- the same type when every field is its own
                    // tangent space, which is the only case this block is entered for.
                    const bool isStruct =
                        node->dataType() != nullptr &&
                        node->dataType()->code() == camel::core::type::TypeCode::Struct;
                    const std::vector<rt::gc_slot_idx_t> &listed = fill->slots;
                    std::vector<gc_node_ref_t> components(arity, rt::kInvalidNodeRef);
                    bool complete = true;
                    for (size_t i = 0; i < listed.size() && i < memberTangents.size(); ++i) {
                        if (listed[i] < 0 || static_cast<size_t>(listed[i]) >= arity) {
                            complete = false;
                            break;
                        }
                        components[static_cast<size_t>(listed[i])] = memberTangents[i];
                        complete = complete && memberTangents[i] != rt::kInvalidNodeRef;
                    }
                    for (size_t s = 0; complete && s < arity; ++s) {
                        if (components[s] == rt::kInvalidNodeRef) {
                            components[s] = zeroConstantFor(
                                isStruct ? camel::core::aggregateElement(node->dataType(), s)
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
                break;
            }
            case NodeCase::Access: {
                // A projection out of an aggregate: `.0` of a tuple state, `.a` of a struct state.
                // Its value is the projection of the aggregate's value and its tangent is the
                // projection of the aggregate's tangent, at the same member -- the tangent of an
                // aggregate is the aggregate of its members' tangents (design principles 9.9), so
                // the j-th member's tangent is the j-th tangent. A tuple names its member by number
                // and a struct by key, and both are written as they are read: the draft has both
                // forms
                // (`addMemberReadNode(type, tupleIndex)` and `addMemberReadNode(type, structKey)`),
                // and reading a keyed access by the number the payload carries would project
                // another member.
                const std::optional<MemberRead> read = memberReadOf(function, ref);
                const auto inputs                    = function.normInputsOf(ref);
                // The projection's aggregate is its first normal input. A `Accs` node has exactly
                // one; an access written as an operator (`:op/access`) also carries the member
                // template as a second one, and reading the aggregate off `back()` would project
                // the template instead.
                if (!read.has_value() || inputs.empty() || inputs.front() >= function.nodeCount() ||
                    !copied[inputs.front()]) {
                    break;
                }
                const bool tupleIndexed = read->kind == rt::MemberKind::TupleIndex;
                const bool keyed        = read->kind == rt::MemberKind::StructKey;
                const auto project      = [&](gc_node_ref_t from) {
                    const gc_node_ref_t projection =
                        keyed ? draft.addMemberReadNode(node->dataType(), read->key)
                              : draft.addMemberReadNode(node->dataType(), read->place);
                    draft.setNormInputs(projection, std::span<const gc_node_ref_t>(&from, 1));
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
                const LiftedShape aggregate = liftedShapeOf(
                    tupleFace != nullptr ? const_cast<Type *>(tupleFace->dataType()) : nullptr);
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
                    (keyed ? tupleFace->dataType()->code() == camel::core::type::TypeCode::Struct
                           : (tupleFace->kind == rt::GCNodeKind::Func ||
                              function.view().isBranchValue(tuple)) &&
                                 tupleFace->dataType()->code() ==
                                     camel::core::type::TypeCode::Tuple)) {
                    Type *liftedStruct =
                        mixedMemberTypeOf(const_cast<Type *>(tupleFace->dataType()));
                    if (liftedStruct != nullptr) {
                        // A join's type is written when its branch is closed, after the walk, and
                        // from this same answer (`mixedMemberTypeOf` of the join's type), so a join
                        // of such a struct is the lifted tuple whatever its node says now.
                        if (function.view().isBranchValue(tuple) ||
                            draft.node(copyOf[tuple])->header.dataType == liftedStruct) {
                            liftedField = keyed
                                              ? static_cast<const camel::core::type::StructType *>(
                                                    tupleFace->dataType())
                                                    ->findField(read->key)
                                              : std::optional<size_t>(read->place);
                            if (!liftedField.has_value()) {
                                break;
                            }
                        }
                    }
                }
                // The member read the walk writes, at the type it is given: by index into the
                // lifted tuple, or by the key / place the original wrote.
                const auto addMemberRead = [&](Type *type) {
                    return liftedField.has_value() ? draft.addMemberReadNode(type, *liftedField)
                           : keyed                 ? draft.addMemberReadNode(type, read->key)
                                                   : draft.addMemberReadNode(type, read->place);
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
                    if (loopBody != nullptr && pairOf(loopFace->dataType()) == nullptr &&
                        loopStateCountOf(tuple, *loopBody) + loopBody->collectionCount > 1 &&
                        tupleIndexed && node->dataType() != nullptr) {
                        TupleType *memberPair = pairOf(node->dataType());
                        Type *memberType = memberPair != nullptr ? static_cast<Type *>(memberPair)
                                                                 : node->dataType();
                        const gc_node_ref_t member =
                            draft.addMemberReadNode(memberType, read->place);
                        draft.setNormInputs(member, std::span<const gc_node_ref_t>(&source, 1));
                        copied[ref] = true;
                        ++copiedKinds;
                        if (memberPair != nullptr) {
                            // A node's copy is its value, and its tangent is a node of its own:
                            // the pair is only where the two halves are read from.
                            const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                            draft.setNormInputs(half, std::span<const gc_node_ref_t>(&member, 1));
                            const gc_node_ref_t halfTangent =
                                draft.addMemberReadNode(node->dataType(), 1);
                            draft.setNormInputs(
                                halfTangent,
                                std::span<const gc_node_ref_t>(&member, 1));
                            copyOf[ref]    = half;
                            valueOf[ref]   = half;
                            tangentOf[ref] = halfTangent;
                        } else {
                            copyOf[ref]  = member;
                            valueOf[ref] = member;
                        }
                        break;
                    }
                }
                if (liftedField.has_value()) {
                    if (const auto fields = fieldsOfStructFill.find(copyOf[tuple]);
                        fields != fieldsOfStructFill.end() &&
                        *liftedField < fields->second.size() &&
                        fields->second[*liftedField].first != rt::kInvalidNodeRef) {
                        const auto &[fieldValue, fieldTangent] = fields->second[*liftedField];
                        copyOf[ref]                            = fieldValue;
                        valueOf[ref]                           = fieldValue;
                        tangentOf[ref]                         = fieldTangent;
                        copied[ref]                            = true;
                        ++copiedKinds;
                        break;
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
                        TupleType *memberPair = pairOf(node->dataType());
                        memberShape           = LiftedShape{memberPair, memberPair != nullptr};
                    }
                    if (memberShape.type != nullptr) {
                        copyOf[ref] = addMemberRead(memberShape.type);
                        draft.setNormInputs(
                            copyOf[ref],
                            std::span<const gc_node_ref_t>(&source, 1));
                        copied[ref] = true;
                        ++copiedKinds;
                        if (memberShape.pair) {
                            const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                            draft.setNormInputs(
                                half,
                                std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                            const gc_node_ref_t halfTangent =
                                draft.addMemberReadNode(node->dataType(), 1);
                            draft.setNormInputs(
                                halfTangent,
                                std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                            valueOf[ref]   = half;
                            tangentOf[ref] = halfTangent;
                        } else {
                            valueOf[ref] = copyOf[ref];
                        }
                    } else if (node->dataType() != nullptr) {
                        copyOf[ref] = addMemberRead(node->dataType());
                        draft.setNormInputs(
                            copyOf[ref],
                            std::span<const gc_node_ref_t>(&source, 1));
                        copied[ref] = true;
                        ++copiedKinds;
                    }
                    break;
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
                                keyed ? draft.addMemberReadNode(node->dataType(), read->key)
                                      : draft.addMemberReadNode(node->dataType(), read->place);
                            draft.setNormInputs(
                                copyOf[ref],
                                std::span<const gc_node_ref_t>(&source, 1));
                            copied[ref] = true;
                            ++copiedKinds;
                        } else {
                        }
                        break;
                    }
                    // A call answered as it stands (a call of no ordinary parameters is copied, not
                    // lifted) hands the aggregate in its own type: the member is read at its own
                    // type, a function member as the function it is, a number as the number -- the
                    // lifted shape of the member would name a type the value does not have.
                    // Only the answer of a call or of an operator: a tuple the body builds that
                    // holds a function reaches here too, and a function read out of it carries what
                    // it captured, whose derivative this read would drop.
                    if ((tupleFace->kind == rt::GCNodeKind::Func ||
                         tupleFace->kind == rt::GCNodeKind::Call ||
                         tupleFace->kind == rt::GCNodeKind::Oper) &&
                        copyOf[tuple] != rt::kInvalidNodeRef &&
                        draft.node(copyOf[tuple])->header.dataType == tupleFace->dataType() &&
                        node->dataType() != nullptr) {
                        copyOf[ref] = keyed
                                          ? draft.addMemberReadNode(node->dataType(), read->key)
                                          : draft.addMemberReadNode(node->dataType(), read->place);
                        draft.setNormInputs(
                            copyOf[ref],
                            std::span<const gc_node_ref_t>(&source, 1));
                        copied[ref] = true;
                        ++copiedKinds;
                        break;
                    }
                    const gc_node_ref_t valueMember = memberHalf(copyOf[tuple]);
                    if (valueMember != rt::kInvalidNodeRef) {
                        copyOf[ref] = valueMember;
                    } else {
                        const gc_node_ref_t liftedAggregate = copyOf[tuple];
                        copyOf[ref] = keyed
                                          ? draft.addMemberReadNode(memberShape.type, read->key)
                                          : draft.addMemberReadNode(memberShape.type, read->place);
                        draft.setNormInputs(
                            copyOf[ref],
                            std::span<const gc_node_ref_t>(&liftedAggregate, 1));
                    }
                    copied[ref] = true;
                    ++copiedKinds;
                    if (memberShape.pair) {
                        // The member lifts to its own pair, so a reader of the member's value (or
                        // of its tangent) reads the pair's halves -- the same two projections every
                        // pair-shaped value is read through.
                        const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                        draft.setNormInputs(half, std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                        const gc_node_ref_t halfTangent =
                            draft.addMemberReadNode(node->dataType(), 1);
                        draft.setNormInputs(
                            halfTangent,
                            std::span<const gc_node_ref_t>(&copyOf[ref], 1));
                        valueOf[ref]   = half;
                        tangentOf[ref] = halfTangent;
                    } else {
                        valueOf[ref] = copyOf[ref];
                    }
                    break;
                }
                const gc_node_ref_t valueMember = memberHalf(source);
                copyOf[ref] = valueMember != rt::kInvalidNodeRef ? valueMember : project(source);
                copied[ref] = true;
                ++copiedKinds;
                if (tangentOf[tuple] != rt::kInvalidNodeRef) {
                    const gc_node_ref_t tangentMember = memberHalf(tangentOf[tuple]);
                    tangentOf[ref]                    = tangentMember != rt::kInvalidNodeRef
                                                            ? tangentMember
                                                            : project(tangentOf[tuple]);
                }
                break;
            }
            case NodeCase::Join: {
                // Made before the walk (its type is the pair of the value it yields). Its inputs
                // are wired after it.
                const auto at = liftedJoin.find(ref);
                if (at == liftedJoin.end()) {
                    complete = false;
                    break;
                }
                copyOf[ref] = at->second;
                copied[ref] = true;
                ++copiedKinds;
                bool readByAnOperator = false;
                for (gc_node_ref_t reader = 0; !readByAnOperator && reader < function.nodeCount();
                     ++reader) {
                    const rt::GCNode *readerNode = nodeOf(function, reader);
                    if (readerNode == nullptr || readerNode->kind == rt::GCNodeKind::Gate) {
                        continue;
                    }
                    for (const auto inputs :
                         {function.normInputsOf(reader), function.withInputsOf(reader)}) {
                        readByAnOperator =
                            readByAnOperator ||
                            std::find(inputs.begin(), inputs.end(), ref) != inputs.end();
                    }
                }
                if (pairIsTheCopy.contains(ref) && readByAnOperator) {
                    // The join carries the pair its arms wrote, so a reader that is not the exit
                    // takes the value and the tangent apart: the two halves are projections of the
                    // pair, the same reading a loop-carried state port gets. Without them a value
                    // chosen by a branch and then used by an operator had no tangent to hand it.
                    const gc_node_ref_t joined = at->second;
                    const gc_node_ref_t half   = draft.addMemberReadNode(node->dataType(), 0);
                    draft.setNormInputs(half, std::span<const gc_node_ref_t>(&joined, 1));
                    const gc_node_ref_t halfTangent = draft.addMemberReadNode(node->dataType(), 1);
                    draft.setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&joined, 1));
                    valueOf[ref]   = half;
                    tangentOf[ref] = halfTangent;
                }
                break;
            }
            case NodeCase::Brch: {
                // The condition is wired after the walk, because it is a value the walk has not
                // reached yet. What the branch does not change is the condition itself: it is
                // copied as written and read by the Brch, never differentiated -- the choice of arm
                // is not a value the derivative flows through.
                const auto *body = nodeBodyOrNull<rt::GCBrchBody>(function, ref);
                const auto at    = branchOfBrch.find(ref);
                if (body == nullptr || at == branchOfBrch.end()) {
                    complete = false;
                    break;
                }
                copyOf[ref] = at->second.brch();
                copied[ref] = true;
                ++copiedKinds;
                break;
            }
            case NodeCase::Gate: {
                // A gate forwards its **first** input and carries an order for the rest (a gate's
                // trailing inputs are waits, not uses: `camel/runtime/graph.h`). Copied as a gate
                // with the same order in the same kind it was written in, because the order is the
                // gate: a wait left behind would stop a statement of the body from running, and one
                // re-added from outside the body would run a statement where nobody wrote it. The
                // three kinds a gate's order is written in are the three read here
                // (`src/kernel/facts/facts.cpp`, "GATE node without a wait"): its control inputs,
                // its sync predecessors, and the values it hands on beside the value itself -- a
                // region's exit gate reads what the region wrote after the value it hands out.
                // The value it forwards is the copy of what it forwarded, and its type is that
                // value's lifted shape: a state tuple with a paired member (`mixedMemberTypeOf`) is
                // what a loop's body exit gate carries.
                const gc_node_ref_t forwarded = valueBehindGates(function, ref);
                if (forwarded == rt::kInvalidNodeRef || forwarded >= function.nodeCount() ||
                    !copied[forwarded]) {
                    complete = false;
                    break;
                }
                // A gate hands on the value the body wrote, so its type is the type of the copy it
                // forwards: the lift decided that type once, where the value was copied, and a gate
                // stands on exactly that value. Lifting it here instead makes a second decision
                // about the same node -- a gate lifted to `(float, float)` in front of a copy the
                // lift left a `float` is the edge invariant's "forwards a float as a (float,
                // float)" (kernel/runtime, the gate's type against the value it forwards). Read
                // from the copy, the two agree by construction: whether a value is lifted is one
                // place's answer, not the gate's.
                Type *gateType           = draft.node(copyOf[forwarded])->header.dataType;
                const gc_node_ref_t gate = addCopiedGate(ref, gateType, copyOf[forwarded]);
                if (gate == rt::kInvalidNodeRef) {
                    complete = false;
                    break;
                }
                copyOf[ref] = gate;
                copied[ref] = true;
                ++copiedKinds;
                break;
            }
            case NodeCase::Func: {
                // A `Func` node names its callee graph, and it is one of two things: a function
                // *value* (a type of the function code, carried as it is -- nothing differentiates
                // through a value) or the call itself (the type is the callee's result and the norm
                // inputs are the arguments). A call is lifted as a call: the lifted callee takes
                // pairs and answers with one, so the arguments go in as `(value, tangent)` and the
                // readers of the result project the pair.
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
                    const gc_node_ref_t made = draft.addFuncNode(calleeId, node->dataType());
                    if (const uint32_t writeMask = rt::funcWriteMaskOf(function, ref);
                        writeMask != 0) {
                        draft.setFuncWriteMask(made, writeMask);
                    }
                    draft.addDependency(calleeId);
                    // The callee may take ordinary parameters all the same (an answer with no
                    // tangent space is copied however many it takes), and it is called with what
                    // the original passed: the value half of each argument, since nothing here
                    // moves.
                    const auto valueHalfOf = [&](gc_node_ref_t input) {
                        return valueOf[input] != rt::kInvalidNodeRef ? valueOf[input]
                                                                     : copyOf[input];
                    };
                    std::vector<gc_node_ref_t> arguments;
                    for (gc_node_ref_t input : function.normInputsOf(ref)) {
                        if (input >= function.nodeCount() || !copied[input]) {
                            discardBranches();
                            return fail(refusal);
                        }
                        arguments.push_back(valueHalfOf(input));
                    }
                    if (!arguments.empty()) {
                        draft.setNormInputs(made, arguments);
                    }
                    std::vector<gc_node_ref_t> carries;
                    for (gc_node_ref_t input : function.withInputsOf(ref)) {
                        if (input >= function.nodeCount() || !copied[input]) {
                            discardBranches();
                            return fail(refusal);
                        }
                        carries.push_back(valueHalfOf(input));
                    }
                    if (!carries.empty()) {
                        draft.setWithInputs(made, carries);
                    }
                    // An effectful callee is copied the way it was written: a statement is executed
                    // because it sits on the `sync` chain, and a print among them is why the chain
                    // exists (`modules/transforms/jvp.cpp`, the operator case).
                    std::vector<gc_node_ref_t> waits;
                    // The waits are the node's `sync` predecessors, one query of the view
                    // (`predecessors(ref, Sync)` answers the same `edge.pred` list this read out
                    // of the frozen edge records, in the same order).
                    for (const camel::graph::NodeRef edge :
                         function.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                        if (edge < function.nodeCount() && copied[edge]) {
                            waits.push_back(copyOf[edge]);
                        }
                    }
                    if (!waits.empty()) {
                        draft.setSyncInputs(made, waits);
                    }
                    copyOf[ref] = made;
                    copied[ref] = true;
                    ++copiedKinds;
                    if (camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
                        const gc_node_ref_t constantZero = zeroConstantFor(node->dataType());
                        tangentOf[ref] = constantZero != rt::kInvalidNodeRef
                                             ? constantZero
                                             : zeroOfValueAtRunTime(made, node->dataType());
                    }
                    break;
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
                            return fail(refusal);
                        }
                        values.push_back(
                            valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
                        const gc_node_ref_t tangent = tangentSlotOf(input, nodeOf(function, input));
                        if (tangent == rt::kInvalidNodeRef) {
                            discardBranches();
                            return fail(refusal);
                        }
                        tangents.push_back(tangent);
                    }
                    const LiftedShape answered =
                        liftedShapeOf(const_cast<Type *>(node->dataType()));
                    if (!answered.pair || answered.type == nullptr) {
                        discardBranches();
                        return fail(refusal);
                    }
                    Type *const tangentType   = static_cast<TupleType *>(answered.type)->typeAt(1);
                    const gc_node_ref_t value = draft.addFuncNode(
                        calleeId,
                        node->dataType(),
                        0,
                        draft.allocateRuntimeSlot(node->dataType()));
                    draft.addDependency(calleeId);
                    if (!values.empty()) {
                        draft.setNormInputs(value, values);
                    }
                    std::vector<gc_node_ref_t> arguments = values;
                    arguments.insert(arguments.end(), tangents.begin(), tangents.end());
                    uint16_t directions = 0;
                    for (size_t position = values.size();
                         position < arguments.size() && position < rt::kTangentArgumentBits;
                         ++position) {
                        directions = static_cast<uint16_t>(
                            directions | static_cast<uint16_t>(1u << position));
                    }
                    const gc_node_ref_t direction = draft.addFuncNode(
                        stubAt->second,
                        tangentType,
                        0,
                        draft.allocateRuntimeSlot(tangentType),
                        0,
                        directions);
                    draft.addDependency(stubAt->second);
                    draft.setNormInputs(direction, arguments);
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
                        draft.setSyncInputs(value, waits);
                    }
                    copyOf[ref]    = value;
                    tangentOf[ref] = direction;
                    copied[ref]    = true;
                    ++copiedKinds;
                    break;
                }
                const auto at = liftedCalleeOf.find(ref);
                if (at == liftedCalleeOf.end()) {
                    discardBranches();
                    return fail(refusal);
                }
                auto *callee = program->graph(calleeIdAt(ref));
                if (callee == nullptr) {
                    discardBranches();
                    return fail(refusal);
                }
                // Which of the two this node is: a call, or a function value
                // (`isFunctionValueNode`, above -- the node's type against the callee's, not the
                // answer's kind).
                const bool isValue = isFunctionValueNode(ref, *callee);
                const uint32_t moving = movingWithAt.contains(ref) ? movingWithAt.at(ref) : 0U;
                if (!isValue && refuseMovingWith(ref, callee, 0, moving)) {
                    discardBranches();
                    return fail(refusal);
                }
                // A **call** is filled in against the callee's own lifted signature -- the one its
                // lift declared (`liftSignature`) -- so that signature is what says how long the
                // value half is. A function **value** keeps the declared `Jvp<F>`: a value is
                // carried, not called, and the type a body sees for it is the type the declaration
                // writes.
                FunctionType *calleeLifted    = nullptr;
                FunctionType *calleeSignature = nullptr;
                if (isValue) {
                    calleeSignature = jvpSignature(callee->funcType());
                    if (calleeSignature == nullptr) {
                        discardBranches();
                        return fail(refusal);
                    }
                } else {
                    const auto declared =
                        state.calleeTypes.find(calleeKey(calleeIdAt(ref), moving));
                    calleeLifted = declared != state.calleeTypes.end()
                                       ? declared->second
                                       : liftSignature(callee->funcType(), moving);
                    if (calleeLifted == nullptr) {
                        discardBranches();
                        return fail(refusal);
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
                const size_t valueSlots =
                    calleeLifted != nullptr ? calleeLifted->normTypesCount() / 2 : 0;
                std::vector<gc_node_ref_t> values;
                std::vector<gc_node_ref_t> tangents;
                std::vector<gc_node_ref_t> carries;
                std::vector<gc_node_ref_t> arguments;
                if (!isValue) {
                    for (gc_node_ref_t input : function.normInputsOf(ref)) {
                        if (input >= function.nodeCount() || !copied[input]) {
                            if (refusal.refusedConstruct.empty() && input < function.nodeCount()) {
                                // A call the lift cannot build because an argument has no lifted
                                // form: the argument is named, not the call that reached it.
                                const rt::GCNode *argument = nodeOf(function, input);
                                const auto *oper =
                                    argument != nullptr && argument->kind == rt::GCNodeKind::Oper
                                        ? function.nodeBodyAs<rt::GCOperBody>(input)
                                        : nullptr;
                                refusal.refusedOrigin = static_cast<camel::source::origin_id_t>(
                                    function.nodeOrigin(ref));
                                refusal.refusedConstruct =
                                    "an argument of a call with no lifted form";
                                refusal.refusedWhy = std::format(
                                    "the call passes {} and the walk stopped before it was lifted",
                                    oper != nullptr
                                        ? std::format("the result of the operator {}", oper->uri())
                                        : std::format(
                                              "a node of kind {}",
                                              argument != nullptr ? static_cast<int>(argument->kind)
                                                                  : -1));
                            }
                            discardBranches();
                            return fail(refusal);
                        }
                        const rt::GCNode *in = nodeOf(function, input);
                        const gc_node_ref_t half =
                            valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input];
                        // The lifted callee takes the value and its tangent as two ordinary
                        // arguments (the signature is `(T, T) => ...`), not as one tuple -- and the
                        // tangent goes into the second half of the list, so the two are collected
                        // apart and joined below.
                        values.push_back(half);
                        const gc_node_ref_t tangent = tangentSlotOf(input, in);
                        if (tangent == rt::kInvalidNodeRef) {
                            discardBranches();
                            return fail(refusal);
                        }
                        tangents.push_back(tangent);
                    }
                    const std::vector<gc_node_ref_t> withArgs =
                        idListOf(function.withInputsOf(ref));
                    for (size_t i = 0; i < withArgs.size(); ++i) {
                        const gc_node_ref_t input = withArgs[i];
                        if (input >= function.nodeCount() || !copied[input]) {
                            discardBranches();
                            return fail(refusal);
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
                            values.push_back(half);
                            const gc_node_ref_t tangent =
                                tangentSlotOf(input, nodeOf(function, input));
                            if (tangent == rt::kInvalidNodeRef) {
                                discardBranches();
                                return fail(refusal);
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
                        return fail(refusal);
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
                // A call that writes captured variables hands on, after its value, the new version
                // of each (`funcWriteMaskOf`): the type is the tuple `(value, versions...)`. The
                // value lifts to its pair and the versions are resource state, not gradient, so the
                // answer is the tuple of those -- `mixedMemberTypeOf`, the one rule for a tuple
                // whose members are not all alike -- and the call keeps its write mask, which is
                // what makes the run time pack the versions after the lifted value. The effect runs
                // once, in the forward pass, and nothing flows through the version.
                const uint32_t writeMask = isValue ? 0 : rt::funcWriteMaskOf(function, ref);
                Type *versionedAnswer =
                    writeMask != 0 ? mixedMemberTypeOf(const_cast<Type *>(node->dataType()))
                                   : nullptr;
                LiftedShape answer = isValue ? LiftedShape{}
                                     : versionedAnswer != nullptr
                                         ? LiftedShape{versionedAnswer, false}
                                         : liftedShapeOf(const_cast<Type *>(node->dataType()));
                if (!isValue && answer.type == nullptr) {
                    // A call whose answer this transform carries no lifted shape for: the lifted
                    // callee would answer one, so the call cannot be copied either. Refused, not
                    // guessed.
                    discardBranches();
                    return fail(refusal);
                }
                camel::core::type::Type *valueType =
                    isValue ? static_cast<camel::core::type::Type *>(calleeSignature) : answer.type;
                // Which of this call's arguments are tangents, written onto the call itself: the
                // list a lifted callee takes is "every value first, and their tangents after them",
                // so the second run of `tangents.size()` positions is the tangent half. A reader
                // cannot recover this from the signature: the seam at `normTypesCount() / 2` is not
                // it, because a call that passes a function value as an argument puts a value where
                // that arithmetic expects a tangent.
                uint16_t tangentMask = 0;
                if (!isValue) {
                    const size_t total = values.size() + tangents.size();
                    for (size_t position = values.size(); position < total && position < 16;
                         ++position) {
                        tangentMask = static_cast<uint16_t>(
                            tangentMask | static_cast<uint16_t>(1u << position));
                    }
                }
                const gc_node_ref_t made = draft.addFuncNode(
                    at->second,
                    valueType,
                    0,
                    draft.allocateRuntimeSlot(valueType),
                    writeMask,
                    tangentMask);
                if (!isValue) {
                    if (!arguments.empty()) {
                        draft.setNormInputs(made, arguments);
                    }
                    if (!carries.empty()) {
                        draft.setWithInputs(made, carries);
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
                        draft.setOrderInputs(made, order);
                    }
                    if (!sync.empty()) {
                        draft.setSyncInputs(made, sync);
                    }
                }
                copyOf[ref] = made;
                if (!isValue) {
                    if (answer.pair) {
                        const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                        draft.setNormInputs(half, std::span<const gc_node_ref_t>(&made, 1));
                        const gc_node_ref_t halfTangent =
                            draft.addMemberReadNode(node->dataType(), 1);
                        draft.setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&made, 1));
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
                break;
            }
            case NodeCase::Call: {
                // A `Call` node is a call **through a value**: the callee is a value the body reads
                // (its first `with` input -- `nodevm.cpp#NodeVM::call` reads
                // `withInputs().front()`), and which graph that value stands for is a question only
                // the run time answers: at lift time the value's graph is not known yet, and only
                // the run time knows it.
                //
                // So the lift writes **a call of `jvp(v)`** and lets that answer the question where
                // the program runs: the node is the operator's own, typed `(f: F) => Jvp<F>` by the
                // same law a program's `jvp(v)` is typed by, and the call of its answer goes
                // through a `Call` node exactly as the source's call did. This is the shape
                // `transpose` writes for the same node -- a call through a function value becomes a
                // call of `transpose(v)` -- and it is one rule: the lift never reads which graph
                // `v` is, so a value the body made, a captured one, a `with` one and a parameter
                // are all just `v`. A closure's members stay in `v` as the known values the value
                // carries -- `jvp(v)` keeps `f`'s closure
                // (`jvp_operator.cpp#jvpKernel` copies the tuple over), and a member's direction is
                // not one the lift hands in.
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
                    return fail(refusal);
                }
                const gc_node_ref_t calleeValue = withInputs.front();
                if (calleeValue >= function.nodeCount() || !copied[calleeValue]) {
                    discardBranches();
                    return fail(refusal);
                }
                if (refuseMovingWith(ref, nullptr, 1, 0)) {
                    discardBranches();
                    return fail(refusal);
                }
                // A closure made **in this body** from a value that moves is lifted as `jvp(v)`
                // with what it captured kept as known values (a member's direction is not one the
                // lift hands in), so the derivative through the capture would be lost without a
                // word: a closure whose capture is derived from the differentiated parameter, or is
                // the parameter, is refused here, at the call, by name. A function the body
                // *received* (a port), or read out of something, is not this case: nothing here
                // made it.
                if (mayMove[calleeValue] &&
                    (nodeOf(function, calleeValue)->kind == rt::GCNodeKind::Func ||
                     nodeOf(function, calleeValue)->kind == rt::GCNodeKind::Bind)) {
                    refusal.refusedOrigin =
                        static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                    refusal.refusedConstruct =
                        "a call of a function made in the body from a value that moves";
                    refusal.refusedWhy = std::string(
                        "the function captures a value derived from the differentiated parameter, "
                        "and a "
                        "captured value takes no direction, so the derivative through it would be "
                        "lost; "
                        "pass the value to the function as an argument");
                    os << "REINTERP jvp function=" << name
                       << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                    noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                    discardBranches();
                    return fail(refusal);
                }
                const rt::GCNode *calleeFace = nodeOf(function, calleeValue);
                const Type *faceType = calleeFace != nullptr ? calleeFace->dataType() : nullptr;
                // A value of a stream type is its step function (StreamType::stepType): a call of
                // a stream is one pull, and its signature is the one the stream type gives it.
                // Every other callee is a function value already.
                auto *calleeType =
                    faceType == nullptr
                        ? nullptr
                        : (faceType->code() == TypeCode::Stream
                               ? tt::as_ptr<core::type::StreamType>(const_cast<Type *>(faceType))
                                     ->stepType()
                               : tt::as_ptr<FunctionType>(const_cast<Type *>(faceType)));
                if (calleeType == nullptr) {
                    discardBranches();
                    return fail(refusal);
                }
                // A callee whose answer has no tangent space is copied as it stands, the same
                // reading the pre-pass takes for the same reason: the call's contribution to the
                // derivative is nothing, and the value it answers is what the body reads. The
                // call is written as it was: the callee value first among its `with` inputs, its
                // arguments as ordinary inputs, each as the value it is; a pair never reaches
                // them, because nothing here moves.
                if (!camel::core::tangentSpaceOf(calleeType->exitType()).hasSpace() &&
                    holdsADifferentiable(calleeType->exitType())) {
                    bool anyMoves = false;
                    for (gc_node_ref_t input : function.normInputsOf(ref)) {
                        anyMoves = anyMoves || (input < function.nodeCount() && mayMove[input]);
                    }
                    for (gc_node_ref_t input : function.withInputsOf(ref)) {
                        anyMoves = anyMoves || (input < function.nodeCount() && mayMove[input]);
                    }
                    if (anyMoves) {
                        refusal.refusedOrigin =
                            static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                        refusal.refusedConstruct = "a call whose answer holds a value that moves";
                        refusal.refusedWhy       = std::format(
                            "the call answers a value of type {} that holds a differentiable value "
                            "inside a type with no tangent space of its own, so the direction would "
                            "be dropped without a word",
                            calleeType->exitType()->toString());
                        os << "REINTERP jvp function=" << name
                           << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                        noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                        discardBranches();
                        return fail(refusal);
                    }
                }
                if (!camel::core::tangentSpaceOf(calleeType->exitType()).hasSpace()) {
                    const auto valueHalfOf = [&](gc_node_ref_t input) {
                        return valueOf[input] != rt::kInvalidNodeRef ? valueOf[input]
                                                                     : copyOf[input];
                    };
                    std::vector<gc_node_ref_t> callArguments;
                    for (gc_node_ref_t input : function.normInputsOf(ref)) {
                        if (input >= function.nodeCount() || !copied[input]) {
                            discardBranches();
                            return fail(refusal);
                        }
                        callArguments.push_back(valueHalfOf(input));
                    }
                    std::vector<gc_node_ref_t> callCarries;
                    for (gc_node_ref_t input : function.withInputsOf(ref)) {
                        if (input >= function.nodeCount() || !copied[input]) {
                            discardBranches();
                            return fail(refusal);
                        }
                        callCarries.push_back(valueHalfOf(input));
                    }
                    const gc_node_ref_t made = draft.addCallNode(node->dataType());
                    if (!callArguments.empty()) {
                        draft.setNormInputs(made, callArguments);
                    }
                    draft.setWithInputs(made, callCarries);
                    copyOf[ref] = made;
                    copied[ref] = true;
                    ++copiedKinds;
                    break;
                }
                FunctionType *jvpType = liftedOperatorType(calleeType);
                if (jvpType == nullptr) {
                    // `jvp` takes a function of at least one ordinary parameter whose result has a
                    // tangent space; a value outside that shape has no forward transform to reach,
                    // and the operator says so itself where a program asks for it.
                    discardBranches();
                    return fail(refusal);
                }
                const auto *liftedType = tt::as_ptr<FunctionType>(jvpType->exitType());
                if (liftedType == nullptr) {
                    discardBranches();
                    return fail(refusal);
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
                const gc_node_ref_t liftedValue = liftedValueOf(calleeValue, calleeType);
                if (liftedValue == rt::kInvalidNodeRef) {
                    discardBranches();
                    return fail(refusal);
                }
                // The value half's length is the lifted signature's own answer, not a count read
                // here: a call whose arguments do not fill exactly one value per slot is refused
                // rather than written one place off.
                const size_t valueSlots = liftedType->normTypesCount() / 2;
                std::vector<gc_node_ref_t> values;
                std::vector<gc_node_ref_t> tangents;
                for (gc_node_ref_t input : function.normInputsOf(ref)) {
                    if (input >= function.nodeCount() || !copied[input]) {
                        discardBranches();
                        return fail(refusal);
                    }
                    const rt::GCNode *in = nodeOf(function, input);
                    values.push_back(
                        valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
                    const gc_node_ref_t tangent = tangentSlotOf(input, in);
                    if (tangent == rt::kInvalidNodeRef) {
                        discardBranches();
                        return fail(refusal);
                    }
                    tangents.push_back(tangent);
                }
                if (values.size() != valueSlots) {
                    discardBranches();
                    return fail(refusal);
                }
                // The `with` arguments of the call, as the values they are: the lifted callee
                // declares `f`'s `with` list as its own (`jvpSignature`), so a direction for one
                // has no slot to go in and the value is what the call passes.
                std::vector<gc_node_ref_t> carries;
                for (size_t i = 1; i < withInputs.size(); ++i) {
                    const gc_node_ref_t input = withInputs[i];
                    if (input >= function.nodeCount() || !copied[input]) {
                        discardBranches();
                        return fail(refusal);
                    }
                    carries.push_back(
                        valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
                }
                if (carries.size() != liftedType->withTypesCount()) {
                    discardBranches();
                    return fail(refusal);
                }
                // The call's answer is the lifted callee's answer, and its shape is `Lift<call's
                // type>` -- read from the same law the signature was built with, so the node's type
                // and the callee's signature cannot disagree. A pair-shaped answer is carried as
                // the walk's two halves (the projections below); an answer that lifts by component
                // *is* the lifted value, and a reader of member j projects the lifted member from
                // it.
                const LiftedShape answer = liftedShapeOf(node->dataType());
                if (answer.type == nullptr) {
                    // The law answers nothing for this answer type: the copy would answer a value
                    // the readers cannot project. Refused, not guessed.
                    discardBranches();
                    return fail(refusal);
                }
                std::vector<gc_node_ref_t> arguments;
                arguments.reserve(values.size() + tangents.size());
                arguments.insert(arguments.end(), values.begin(), values.end());
                arguments.insert(arguments.end(), tangents.begin(), tangents.end());
                const gc_node_ref_t made = draft.addCallNode(answer.type);
                if (!arguments.empty()) {
                    draft.setNormInputs(made, arguments);
                }
                std::vector<gc_node_ref_t> callWith;
                // The first `with` input is the callee value (`NodeVM::call` reads
                // `withInputs().front()`): the callee value's lifted self, from either route above.
                callWith.reserve(1 + carries.size());
                callWith.push_back(liftedValue);
                callWith.insert(callWith.end(), carries.begin(), carries.end());
                draft.setWithInputs(made, callWith);
                copyOf[ref] = made;
                if (answer.pair) {
                    const gc_node_ref_t half = draft.addMemberReadNode(node->dataType(), 0);
                    draft.setNormInputs(half, std::span<const gc_node_ref_t>(&made, 1));
                    const gc_node_ref_t halfTangent = draft.addMemberReadNode(node->dataType(), 1);
                    draft.setNormInputs(halfTangent, std::span<const gc_node_ref_t>(&made, 1));
                    valueOf[ref]   = half;
                    tangentOf[ref] = halfTangent;
                    pairIsTheCopy.insert(ref);
                } else {
                    // No value half and no tangent half: the answer carries the function component
                    // as its lifted self, and the value components as their pairs.
                    valueOf[ref] = made;
                }
                copied[ref] = true;
                ++copiedKinds;
                break;
            }
            case NodeCase::Loop: {
                // A loop is a region of this graph: the rounds are the region's and the LOOP
                // node's value is the state. Lifting it is lifting the state into a pair -- the
                // node's type is the pair, the body's state port is a pair port (whose halves the
                // body reads through projections), and the region's result is the pair of the
                // body's new value and its tangent. The inputs and the region are wired after the
                // walk. The node names no graph: the rounds are the region (design
                // principles 3.10).
                //
                // A loop a producer gave collection slots has a value that is not the state alone:
                // it is `Tuple(state…, array…)` (`LoopView`), and only the state part is lifted.
                // `liftedLoopValueType` answers both cases, and the body's result is written by the
                // same rule, so the node's type and what its region yields say the same thing.
                const rt::GCLoopBody *read = nodeBodyOrNull<rt::GCLoopBody>(function, ref);
                rt::GCLoopBody body{};
                if (read != nullptr) {
                    body = *read;
                }
                rt::GCLoopBody liftedBody = body;
                const size_t stateCount   = loopStateCountOf(ref, body);
                // A loop that collects values whose tangents exist collects the tangents too, in
                // slots of their own: the lifted loop has twice the collection slots.
                const bool liftCollections = loopLiftsCollections(ref, body, stateCount);
                if (liftCollections) {
                    liftedBody.collectionCount =
                        static_cast<decltype(liftedBody.collectionCount)>(body.collectionCount * 2);
                }
                Type *liftedValueType = liftedLoopValueType(
                    node->dataType(),
                    body.collectionCount,
                    stateCount,
                    liftCollections);

                if (liftedValueType == nullptr) {
                    // A loop whose state this transform cannot pair: the copy would have the old
                    // value type and a body yielding the pair, and the two would only disagree at
                    // run time. Refused here instead (design principles: a wrong derivative that
                    // looks like one is the expensive kind of wrong).
                    complete = false;
                    break;
                }
                copyOf[ref] = draft.addLoopNode(liftedBody, liftedValueType);
                copied[ref] = true;
                ++copiedKinds;
                // What the node hands its readers. With one state the lifted value *is* that
                // state's pair, so a reader projects the two halves exactly as it does from a
                // lifted call. With more, the value is the tuple of the states' pairs -- component
                // j is
                // `(state_j, its tangent)` -- and a reader of one state (`t.0` of the value) or of
                // the whole thing at an exit wants the two halves back in tuple form: the value
                // tuple and the tangent tuple, filled from the components' halves. A loop that
                // keeps collection slots is left alone: its value carries the tapes, and no reader
                // wants half of a recording.
                if ((body.collectionCount == 0 || liftCollections) &&
                    pairOf(node->dataType()) != nullptr) {
                    if (stateCount == 1 && body.collectionCount == 0) {
                        const gc_node_ref_t loopPair = copyOf[ref];
                        const gc_node_ref_t half     = draft.addMemberReadNode(node->dataType(), 0);
                        draft.setNormInputs(half, std::span<const gc_node_ref_t>(&loopPair, 1));
                        const gc_node_ref_t halfTangent =
                            draft.addMemberReadNode(node->dataType(), 1);
                        draft.setNormInputs(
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
                            const gc_node_ref_t component = draft.addMemberReadNode(
                                valueTuple->typeAt(j),
                                static_cast<uint32_t>(j));
                            draft.setNormInputs(
                                component,
                                std::span<const gc_node_ref_t>(&loopValue, 1));
                            if (j >= stateCount) {
                                // A collected array and the array of its tangents.
                                const size_t at                      = count + (j - stateCount);
                                const gc_node_ref_t collectedTangent = draft.addMemberReadNode(
                                    valueTuple->typeAt(at),
                                    static_cast<uint32_t>(at));
                                draft.setNormInputs(
                                    collectedTangent,
                                    std::span<const gc_node_ref_t>(&loopValue, 1));
                                values.push_back(component);
                                tangents.push_back(collectedTangent);
                                continue;
                            }
                            const auto *pairType =
                                static_cast<const TupleType *>(valueTuple->typeAt(j));
                            const gc_node_ref_t half =
                                draft.addMemberReadNode(pairType->typeAt(0), 0);
                            draft.setNormInputs(
                                half,
                                std::span<const gc_node_ref_t>(&component, 1));
                            const gc_node_ref_t halfTangent =
                                draft.addMemberReadNode(pairType->typeAt(1), 1);
                            draft.setNormInputs(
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
                break;
            }
            case NodeCase::Oper: {
                const auto *body = nodeBodyOrNull<camel::runtime::GCOperBody>(function, ref);
                const gc_node_ref_t made =
                    draft.addOperNode(node->dataType(), nullptr, body->uri());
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
                    inputs.push_back(
                        valueOf[input] != rt::kInvalidNodeRef ? valueOf[input] : copyOf[input]);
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
                    break;
                }
                if (!inputs.empty()) {
                    draft.setNormInputs(made, inputs);
                }
                // The operator's `<>` arguments are ports of the same node, in the same order and
                // after the normal ones (`OpDef::params` written `withAfterNorm`; `dataPortsOf` and
                // `portRoleOf` in camel/runtime/draft.h are that one list). A rule's parameters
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
                    break;
                }
                if (!contextInputs.empty()) {
                    draft.setWithInputs(made, contextInputs);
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
                        draft.setSyncInputs(made, waits);
                    }
                }
                if (!camel::core::tangentSpaceOf(node->dataType()).hasSpace() &&
                    holdsADifferentiable(node->dataType())) {
                    bool anyMoves = false;
                    for (gc_node_ref_t original : originals) {
                        anyMoves = anyMoves || (original < function.nodeCount() && mayMove[original]);
                    }
                    if (anyMoves) {
                        refusal.refusedOrigin =
                            static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                        refusal.refusedConstruct = "an operator whose answer holds a value that moves";
                        refusal.refusedWhy       = std::format(
                            "`{}` answers a value of type {} that holds a differentiable value inside "
                            "a type with no tangent space of its own, so the direction would be "
                            "dropped without a word",
                            std::string(body->uri()),
                            node->dataType()->toString());
                        os << "REINTERP jvp function=" << name
                           << " skip=" << refusalCauseName(RefusalCause::Callee) << '\n';
                        noteRefusal(RefusalReading("jvp", name, RefusalCause::Callee));
                        discardBranches();
                        return fail(refusal);
                    }
                }
                if (!camel::core::tangentSpaceOf(node->dataType()).hasSpace()) {
                    // A discrete value -- a comparison's `bool`, a count's `int` -- has no tangent:
                    // it is copied so the nodes that read it have their operand, and no rule is
                    // asked to produce a derivative for it (design principles 9.9: a discrete
                    // value's derivative is zero by definition, and a zero nobody reads is not
                    // worth a node). Whether a value has a tangent at all is `tangentSpaceOf`'s
                    // answer, not a comparison with `float`: an array of floats is its own tangent
                    // space, and it is walked like a float -- by the rule filed under its operator.
                    break;
                }
                const std::string_view uri = body->uri();
                // An operator with an external effect (a print, the clock, the profiler) is
                // executed as written, and its derivative is zero: asking the rule table for a
                // forward rule would ask it to differentiate a write to the outside world, and the
                // honest answer -- "there is no such rule" -- would stop a program whose effect
                // the lift has no business touching. The copy keeps the operator and its inputs, so
                // the effect runs the same number of times it ran before. The record's answer is
                // read here (`Effectful` reaches outside the program, and a clause nobody stated is
                // read the same way).
                const camel::core::sem::Effect effect =
                    camel::core::OperatorTable::instance().effectOf(uri);
                // An effect is a zero derivative only while nothing the operator reads moves: an
                // operator whose effect is not stated, or that calls a function it is handed, and
                // that takes a value with a direction and answers a value that has a space is
                // differentiated by its rule or refused by name, and a zero there would be a
                // derivative nobody computed (`:mark/reduce_arr` answered zeros that way). A print
                // that hands its argument on stays an effect: it is copied as written.
                bool readsAMovingValue = false;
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
                             !isStructuralZeroTangent(draft.view(), zeroMade, direction));
                    }
                    readsAMovingValue =
                        readsAMovingValue && camel::core::tangentSpaceOf(node->dataType()).hasSpace();
                }
                if ((effect == camel::core::sem::Effect::Effectful ||
                     effect == camel::core::sem::Effect::Undeclared) &&
                    !readsAMovingValue) {
                    if (pairOf(node->dataType()) != nullptr) {
                        tangentOf[ref] = zeroConstantFor(node->dataType());
                    }
                    break;
                }
                std::vector<gc_node_ref_t> tangents;
                for (gc_node_ref_t original : originals) {
                    // An operand with no tangent space -- the `i` of `xs[i]`, a branch's condition
                    // -- contributes no slot: the rule is handed the tangents of the operands that
                    // have one, in their own order (design principles 9.9, and the same "no slot"
                    // the `Tangent<bool> = ()` reading uses -- a slot that does not exist, not a
                    // zero that does).
                    const rt::GCNode *input = nodeOf(function, original);
                    if (input != nullptr &&
                        !camel::core::tangentSpaceOf(input->dataType()).hasSpace()) {
                        continue;
                    }
                    if (tangentOf[original] == rt::kInvalidNodeRef) {
                        complete = false;
                        break;
                    }
                    tangents.push_back(tangentOf[original]);
                }
                if (!complete) {
                    break;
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
                        break;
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
                    if (isStructuralZeroTangent(draft.view(), zeroMade, tangent)) {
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
                tangentOf[ref] = buildRuleTangent(
                    *context,
                    state.group,
                    transaction,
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
                    &portValues);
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
                       << " omit=structurally-zero-tangent nodes=" << omitted.size()
                       << " uris=" << uris << '\n';
                }
                if (tangentOf[ref] == rt::kInvalidNodeRef) {
                    // Named, not guessed: the transform has no derivative for this operator, and
                    // the refusal carries the place the primitive was written -- the node's origin,
                    // which the kernel turns into a fault at that `file:line` -- so the error names
                    // the operator in `f`, not the call that asked for `jvp`.
                    os << "REINTERP jvp function=" << name
                       << " skip=" << refusalCauseName(RefusalCause::Rule) << " uri=" << uri
                       << " reason=" << ruleWhy << '\n';
                    noteRefusal(RefusalReading("jvp", name, RefusalCause::Rule).atUri(uri));
                    JvpGraph refused;
                    refused.refusedOrigin =
                        static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                    refused.refusedUri = std::string(uri);
                    refused.refusedWhy = ruleWhy;
                    return fail(refusal, std::move(refused));
                }
                if (std::find(usedRules.begin(), usedRules.end(), ruleName) == usedRules.end()) {
                    usedRules.push_back(ruleName);
                    // The forward half's answer to the same question the reverse walk records:
                    // which law computed this step, at which operator.
                    noteLawApplied(LawReading{"jvp", name, ruleName, uri});
                }
                break;
            }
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
            if (refusal.refusedConstruct.empty() && stoppedAt != rt::kInvalidNodeRef) {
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
                    return kind < std::size(kinds) ? std::string(kinds[kind])
                                                   : std::string("a node");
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
                refusal.refusedOrigin =
                    static_cast<camel::source::origin_id_t>(function.nodeOrigin(stoppedAt));
                refusal.refusedConstruct = std::format(
                    "{} that reads a value the lift could not make",
                    describe(stoppedAt));
                refusal.refusedWhy =
                    unmade.empty()
                        ? std::string("a step of it gave up before it wrote its tangent")
                        : std::format("its input(s) {} have no lifted form here", unmade);
                if (variableSeen) {
                    refusal.refusedConstruct = "a variable that may hold a value derived from the "
                                               "differentiated parameter";
                    refusal.refusedWhy = std::format(
                        "{} reads or writes the variable{}. Gradients do not flow through "
                        "variables: use the value itself, or read the variable before it is "
                        "assigned",
                        describe(stoppedAt),
                        variableRead);
                }
            }
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Body) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Body));
            discardBranches();
            return fail(refusal);
        }
        draft.setInsertRegion(0);
        // The wiring the walk deferred. Each arm yields the lifted pair of its value and its
        // tangent, the Join names the Brch and those pairs, and the Brch names its condition and
        // its Join. Which arm is which, and what each arm yields, is read from the original graph;
        // nothing about branches is decided a second time here.
        for (gc_node_ref_t ref = 0; complete && ref < function.nodeCount(); ++ref) {
            const rt::GCNode *node = nodeOf(function, ref);
            if (node == nullptr || node->kind != rt::GCNodeKind::Brch) {
                continue;
            }
            const auto *body         = nodeBodyOrNull<rt::GCBrchBody>(function, ref);
            const gc_node_ref_t brch = copyOf[ref];
            if (body == nullptr || brch == rt::kInvalidNodeRef) {
                complete = false;
                break;
            }
            std::vector<gc_node_ref_t> condition;
            for (gc_node_ref_t input : function.normInputsOf(ref)) {
                if (input >= function.nodeCount() || !copied[input]) {
                    complete = false;
                    break;
                }
                condition.push_back(copyOf[input]);
            }
            if (!complete) {
                break;
            }
            if (!condition.empty()) {
                draft.setNormInputs(brch, condition);
            }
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
                        const auto *oper = rn != nullptr && rn->kind == rt::GCNodeKind::Oper
                                               ? function.nodeBodyAs<rt::GCOperBody>(arm->result)
                                               : nullptr;
                        branchGiveUp     = std::format(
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
                draft.setInsertRegion(liftedRegion[armRegion]);
                const gc_node_ref_t pair = armHasSpace ? liftedPair(
                                                             valueTypeOf(arm->result),
                                                             copyOf[arm->result],
                                                             tangentOf[arm->result])
                                                       : copyOf[arm->result];
                draft.setRegionResult(liftedRegion[armRegion], pair);
                draft.setInsertRegion(0);
                armResults.push_back(pair);
                // The handle keeps its own arm table: the close reads it, so the result is
                // recorded where the close will look for it, not only in this vector.
                branchOfBrch.at(ref).setArmResult(liftedRegion[armRegion], pair);
            }
            if (!complete) {
                break;
            }
            // The close: the type the arms write, the condition that chooses, the arm count. The
            // arms' results were written into the Join here, one per arm, in arm order.
            branchOfBrch.at(ref).finishBranch(
                joinTypeOfBrch.at(ref),
                condition.empty() ? rt::kInvalidNodeRef : condition.front());
        }
        if (!complete) {
            if (refusal.refusedConstruct.empty()) {
                // Nothing named why the lift stopped inside a branch, and an empty refusal prints
                // as `jvp has no forward transform for this function`, which says nothing about
                // this one. The construct is the branch; the reason is the arm the walk could not
                // build.
                refusal.refusedConstruct = "a branch the forward lift could not rebuild";
                refusal.refusedWhy       = branchGiveUp.empty()
                                               ? std::string(
                                                     "the walk stopped before the arms of "
                                                     "the branch were built")
                                               : branchGiveUp;
            }
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Branch) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Branch));
            discardBranches();
            return fail(refusal);
        }
        // A loop's wiring: its state input becomes a pair (the initial state and its zero tangent),
        // its body region keeps its ports -- the state port now a pair -- and its result becomes
        // the pair the body computes. The loop's value is then a lifted value like any other, so a
        // reader of it needs nothing special, including the body's exit.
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
                std::vector<gc_node_ref_t> order, sync, ctrl;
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
                for (gc_node_ref_t pred : function.ctrlInputsOf(ref)) {
                    const rt::GCNode *predNode =
                        pred < function.nodeCount() ? nodeOf(function, pred) : nullptr;
                    if (predNode != nullptr && predNode->kind != rt::GCNodeKind::Brch &&
                        copied[pred]) {
                        ctrl.push_back(copyOf[pred]);
                    }
                }
                if (!order.empty()) {
                    draft.setOrderInputs(loopCopy, order);
                }
                if (!sync.empty()) {
                    draft.setSyncInputs(loopCopy, sync);
                }
                if (!ctrl.empty()) {
                    draft.setCtrlInputs(loopCopy, ctrl);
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
            const bool liftCollections = loopLiftsCollections(ref, body, stateCount);
            // The body region comes first: its result is the pair the state becomes, and the loop
            // node's *first with-input* is that same result (LoopView::bodyResult reads it there),
            // so it has to be the pair and not the copy of the old exit.
            gc_node_ref_t newState = rt::kInvalidNodeRef;
            for (uint32_t r = 1; r < function.regionCount(); ++r) {
                const rt::GCRegion *part = function.region(r);
                if (part == nullptr || part->owner != ref ||
                    part->kind != rt::GCRegionKind::LoopBody) {
                    continue;
                }
                draft.setRegionOwner(liftedRegion[r], loopCopy, part->index);
                std::vector<gc_node_ref_t> ports;
                for (gc_node_ref_t port : function.regionPorts(r)) {
                    if (port >= function.nodeCount() || !copied[port]) {
                        complete = false;
                        loopGiveUp = "a port of the loop's body has no lifted copy";
                        break;
                    }
                    ports.push_back(copyOf[port]);
                }
                if (!complete) {
                    break;
                }
                if (!ports.empty()) {
                    draft.setRegionPorts(liftedRegion[r], ports);
                }
                const gc_node_ref_t exit = part->result;
                if (exit == rt::kInvalidNodeRef || !copied[exit]) {
                    complete = false;
                    loopGiveUp = "the body's result has no lifted copy";
                    break;
                }
                draft.setInsertRegion(liftedRegion[r]);
                if (body.collectionCount == 0 && stateCount == 1) {
                    // A loop that collects nothing and carries one state yields that state and
                    // nothing else, so its body's result *is* the value: the exit becomes the pair
                    // of it and its tangent, which is the path this lift has always taken.
                    if (tangentOf[exit] == rt::kInvalidNodeRef) {
                        // A state whose type has **no tangent space** -- the loop over a range
                        // keeps its iterator in the state -- has no pair: its lifted value is the
                        // value, which is what the loop node's own value type already says
                        // (`liftedLoopValueType`, read in the walk). Without this the body's exit
                        // has no tangent to pair it with and the whole loop was refused, which is
                        // how a range loop's `jvp` gave no answer at all.
                        if (valueTypeOf(exit) != nullptr &&
                            !camel::core::tangentSpaceOf(valueTypeOf(exit)).hasSpace()) {
                            newState = copyOf[exit];
                        } else {
                            complete = false;
                            loopGiveUp = "the walk stopped inside the loop";
                            break;
                        }
                    } else {
                        newState = liftedPair(valueTypeOf(exit), copyOf[exit], tangentOf[exit]);
                    }
                } else {
                    // More than one state, or a tape: the body yields `Tuple(next state…, value per
                    // collection slot)`, the state part is lifted component by component and the
                    // collection parts are spliced back as they are -- the same split the loop's
                    // own value type went through (`liftedLoopValueType`). Both halves are written,
                    // or neither is: a body yielding the pairs while the node's type still says
                    // `Tuple(state, array)` is a graph that builds and fails only at run time.
                    newState = liftedLoopBodyResult(
                        exit,
                        body.collectionCount,
                        stateCount,
                        liftCollections);
                }

                if (newState == rt::kInvalidNodeRef) {
                    complete = false;
                    loopGiveUp = "the next round's state has no lifted form";
                    break;
                }
                draft.setRegionResult(liftedRegion[r], newState);
                draft.setInsertRegion(0);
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
                if (part == nullptr || part->owner != ref ||
                    part->kind != rt::GCRegionKind::LoopCond) {
                    continue;
                }
                std::vector<gc_node_ref_t> ports;
                for (gc_node_ref_t port : function.regionPorts(r)) {
                    if (port >= function.nodeCount() || !copied[port]) {
                        complete = false;
                        loopGiveUp = "a port of the loop's condition has no lifted copy";
                        break;
                    }
                    ports.push_back(copyOf[port]);
                }
                if (!complete) {
                    break;
                }
                draft.setRegionOwner(liftedRegion[r], loopCopy, part->index);
                if (!ports.empty()) {
                    draft.setRegionPorts(liftedRegion[r], ports);
                }
                if (part->result == rt::kInvalidNodeRef || !copied[part->result]) {
                    complete = false;
                    loopGiveUp = "the walk stopped inside the loop";
                    break;
                }
                draft.setRegionResult(liftedRegion[r], copyOf[part->result]);
            }
            if (!complete || newState == rt::kInvalidNodeRef) {
                complete = false;
                loopGiveUp = "the next round's state has no lifted form";
                break;
            }
            std::vector<gc_node_ref_t> loopInputs;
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
                    complete = false;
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
                        const gc_node_ref_t zipped =
                            draft.addOperNode(zippedType, nullptr, ":struct/zip");
                        const std::array<gc_node_ref_t, 2> zipArguments{
                            valueArray,
                            iterableTangent};
                        draft.setNormInputs(zipped, zipArguments);
                        loopInputs.push_back(zipped);
                        continue;
                    }
                    if (iterableTangent != rt::kInvalidNodeRef &&
                        !zeroMade.contains(iterableTangent)) {
                        refusal.refusedOrigin =
                            static_cast<camel::source::origin_id_t>(function.nodeOrigin(ref));
                        refusal.refusedConstruct = "a loop over a value that has a tangent";
                        refusal.refusedWhy =
                            "the element the loop hands its body has the tangent of the array's "
                            "element, and no tangent of an element is carried";
                        return false;
                    }
                    loopInputs.push_back(copy);
                    continue;
                }
                if (in != nullptr && pairOf(in->dataType()) != nullptr) {
                    if (tangentOf[input] == rt::kInvalidNodeRef) {
                        complete = false;
                        loopGiveUp = "the state has no lifted pair (no tangent)";
                        break;
                    }
                    loopInputs.push_back(liftedPair(in->dataType(), copy, tangentOf[input]));
                } else {
                    loopInputs.push_back(copy);
                }
            }
            if (!complete) {
                break;
            }
            if (!loopInputs.empty()) {
                draft.setNormInputs(loopCopy, loopInputs);
            }
            // The first with-input is the body's result -- the new state; the rest (a round index,
            // what the body reads from outside) are copied as they are.
            std::vector<gc_node_ref_t> loopWith;
            loopWith.push_back(newState);
            const auto loopWithOriginals = function.withInputsOf(ref);
            for (size_t i = 1; i < loopWithOriginals.size(); ++i) {
                const gc_node_ref_t input = loopWithOriginals[i];
                if (input >= function.nodeCount() || !copied[input]) {
                    complete = false;
                    loopGiveUp = "an input of the loop has no lifted copy";
                    break;
                }
                loopWith.push_back(copyOf[input]);
            }
            if (!complete) {
                break;
            }
            draft.setWithInputs(loopCopy, loopWith);
        }
        if (!complete) {
            if (refusal.refusedConstruct.empty()) {
                // The walk stopped inside a loop and nothing said why, so the refusal it carries is
                // empty -- and an empty refusal prints as `jvp has no forward transform for this
                // function`, which is true of every refusal and therefore says nothing about this
                // one. Name the construct here, where the loop is the only thing that failed, and
                // leave the place alone: this transform has no node of its own to point at inside
                // the loop, so the fault stays where `jvp` was called (which `jvp_operator.cpp`
                // prints, and which a plan entry pins).
                refusal.refusedConstruct = "a loop the forward lift could not rebuild";
                refusal.refusedWhy =
                    loopGiveUp != nullptr ? loopGiveUp : "the walk stopped inside the loop";
            }
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Loop) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Loop));
            discardBranches();
            return fail(refusal);
        }
        // The value the copied chain produces: the node the original graph's exit names. The exit
        // node *is* the value-producing node of a compiled graph (its inputs are that node's
        // operands), so the value is the copy of the exit itself -- and a Gate only forwards, so it
        // is followed to what it carries.
        // valueBehindGates is the walk (camel/runtime/graph.h): the value a gate carries is its
        // first ordinary input.
        const gc_node_ref_t oldValue = valueBehindGates(function, function.exitNodeRef());
        if (oldValue >= function.nodeCount() || !copied[oldValue]) {
            os << "REINTERP jvp function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Value) << '\n';
            noteRefusal(RefusalReading("jvp", name, RefusalCause::Value));
            discardBranches();
            return fail(refusal);
        }
        const gc_node_ref_t chainValue = copyOf[oldValue];
        gc_node_ref_t chainTangent     = tangentOf[oldValue];
        // A body that ends at a branch already yields the pair -- the Join's type is the pair of
        // the value it yields -- so the exit is that value itself. A straight-line body yields a
        // value the rules gave a tangent for, and the exit is the pair built from the two.
        const rt::DraftNodeHeader *chain = draft.header(chainValue);
        TupleType *exitPair              = pairOf(valueTypeOf(oldValue));
        // The exit's own lifted shape (`Lift<exit type>`, the one law). A body whose exit holds a
        // function does not end in the pair: its exit *is* the lifted value the walk built for that
        // node (the per-component tuple, whose function member is that function's lifted self), and
        // there is no separate tangent half to close it with -- which is exactly what the law says,
        // not a case written here.
        const LiftedShape exitShape  = liftedShapeOf(valueTypeOf(oldValue));
        const bool exitIsLiftedValue = exitShape.type != nullptr && !exitShape.pair;
        // Whether the node's copy *is* the pair, or is a tuple of pairs the exit has to take apart.
        // The type cannot answer: a two-state loop's value is `Tuple(pair, pair)`, the same type as
        // the pair of the whole value, so only `pairIsTheCopy` knows which of the two this is.
        const bool alreadyLifted = chain != nullptr && exitPair != nullptr &&
                                   chain->dataType == exitPair && pairIsTheCopy.contains(oldValue);
        if (chainTangent == rt::kInvalidNodeRef && !alreadyLifted && !exitIsLiftedValue) {
            // A **discrete** answer -- a comparison's `bool`, a count's `int` -- is the one shape
            // where the walk has no tangent to hand over and the answer is still the law's: the
            // user's rule gives such a value a gradient of its own type, at zero (design
            // principles 9.9, `gradientTypeOf`), while the machinery's rule gives it no tangent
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
                if (const std::optional<slot_t> zero =
                        camel::core::discreteZeroSlot(exitValueType)) {
                    chainTangent =
                        draft.materializeStaticValue(*zero, exitValueType, rt::kGCNodeFlagConstant);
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
        // Route B: a lifted graph always ends in a two-member tuple `Fill`, so `split` keeps
        // its one cuttable shape and its criterion is not widened by a second one.
        //
        // `alreadyLifted` above says the exit's copy *is* the pair -- but not why. When an
        // application answered it, the pair is a callee's answer and not a `Fill` this graph
        // writes, and that is the shape `split` refuses (`ExitShape::NotAPair`): the exit node is
        // the application itself, `kind=GCNodeKind::Func`, two `with` inputs and two ordinary ones,
        // its lifted copy's type `(float, float)`. Hydrating it is
        // writing the two halves this graph already holds into the shape: `valueOf`/`tangentOf` are
        // the projections of the call's pair, made where the call was lifted. Both members are
        // written, so neither half is a hole a reader has to resolve through the callee.
        //
        // Only an application is hydrated. A branch's Join and a one-state loop also answer with
        // the pair, and their exits are the shapes `split` already cuts as `Branch` and `Loop`;
        // wrapping those in a `Fill` would hide a region behind a tuple and turn a cuttable exit
        // into a wall.
        const rt::GCNode *exitSource = nodeOf(function, oldValue);
        const bool exitIsApplication =
            exitSource != nullptr &&
            (exitSource->kind == rt::GCNodeKind::Call || exitSource->kind == rt::GCNodeKind::Func ||
             implCalleeAt.contains(oldValue));
        const bool hydrateExitPair = alreadyLifted && exitIsApplication &&
                                     valueOf[oldValue] != rt::kInvalidNodeRef &&
                                     tangentOf[oldValue] != rt::kInvalidNodeRef;
        // The exit is the lifted result: the value the copied chain computes and the tangent the
        // rules computed for it, which is the derivative of the chain at the values the caller
        // passed. Nothing is read back from the original graph: both halves are this graph's. A
        // node that hands its readers a value half (a lifted call, a loop of more than one state)
        // hands the exit the same half, so the pair is made of the two halves and not of the node.
        const gc_node_ref_t exitValue = !alreadyLifted && valueOf[oldValue] != rt::kInvalidNodeRef
                                            ? valueOf[oldValue]
                                            : chainValue;
        // A body whose exit *is* the lifted value hands that value on -- but "the lifted value" is
        // `Lift<exit type>` and not "the copy". For a tuple that lifts by component the copy is
        // what the walk built member by member, whose function member is that member's lifted self;
        // for an exit whose type **is** a function the copy is the closure the body wrote,
        // unlifted, and the law's answer is that function's lifted self (`liftedValueOf`:
        // `jvp(v)`). Handing the closure on as it is is a graph whose exit is not what it declares:
        // the value's type and the graph's declared exit disagree.
        const gc_node_ref_t exitLiftedValue = exitIsLiftedValue
                                                  ? liftedValueOf(oldValue, valueTypeOf(oldValue))
                                                  : rt::kInvalidNodeRef;
        if (exitIsLiftedValue && exitLiftedValue == rt::kInvalidNodeRef) {
            discardBranches();
            return fail(refusal);
        }
        const gc_node_ref_t out =
            exitIsLiftedValue
                ? exitLiftedValue
                : (hydrateExitPair
                       ? liftedPair(valueTypeOf(oldValue), valueOf[oldValue], tangentOf[oldValue])
                       : (alreadyLifted
                              ? chainValue
                              : liftedPair(valueTypeOf(oldValue), exitValue, chainTangent)));
        // The `sync` block's own ordering: in the original graph the exit passes through a GATE
        // that waits on the block's statements -- a print among them -- and that wait is the only
        // thing that keeps an effect whose result nobody reads from being dropped. The lifted exit
        // is a gate over the pair with the same waits, so the effect runs once, at the same point.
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
        draft.setExitNode(exit);
        draft.setOutputNode(exit);
        draft.setReturnNode(exit, rt::GCReturnKind::Self);
        // The reading: one line per graph the lift made -- the function asked for and every callee
        // it had to lift -- so "a function called twice is lifted once" is countable, not claimed.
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
           << " liftedFrom="
           << (rt::isValid(source) ? std::to_string(rt::toValue(source))
                                   : std::string("unassigned"))
           << " type=" << signature->toString() << " nodes=" << function.nodeCount()
           << " kinds=" << copiedKinds << '/' << seenKinds
           << " exit=Tuple{chain,tangent} tangent=computed source=ruleset rules="
           << (rules.empty() ? "-" : rules) << '\n';
        // The reading the next step needs: the graph the lift has just finished, in one line.
        // `graph` is the member it was reserved as, `nodes` and `regions` are what the draft holds
        // at this moment -- before the group is encoded, which only numbers what is here -- and
        // `exit` is the node the graph answers with, the pair or the gate over it. Nothing is read
        // back and nothing is decided here: the line is printed and the build goes on exactly as it
        // did, so moving this build to compile time can be checked by the same numbers.
        os << "REINTERP jvp built graph=" << rt::toValue(member) << " nodes=" << draft.nodeCount()
           << " exit=" << exit << " regions=" << draft.regionCount() << " function=" << name
           << '\n';
        // A branch the walk never closed is not a branch: the lift refuses rather than handing a
        // half pair on. The Join closes its branch, so a handle still open here means the walk
        // finished without reaching that Join.
        for (auto &entry : branchOfBrch) {
            if (entry.second.state() == rt::BranchState::Open) {
                discardBranches();
                return fail(refusal);
            }
        }
    }
    return true;
}

} // namespace

} // namespace camel::transforms
