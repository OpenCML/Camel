// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "vmap.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "jvp.h"
#include "loop_to_each.h"
#include "reinterp_walk.h"

#include "camel/graph/graph_view.h"

#include "camel/runtime/node_operator_view.h"
#include "law_readings.h"
#include "lift.h"
#include "named_refusals.h"
#include "node_order.h"
#include "refusal_readings.h"
#include "rule_expand.h"
#include "rule_types.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/rule_templates.h"
#include "camel/core/derivative.h"
#include "camel/core/forward.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/extent.h"
#include "camel/core/type/tree.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using ::Array;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::ExtentForm;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;
using camel::transforms::rules::firstOperandTypeOf;
using camel::transforms::rules::ruleElementTypeOf;

namespace {

/// `RowsOf<T>`: the value with one dimension of unknown length in front of it. The same shape
/// `stdlib/types.cml` declares and `src/kernel/core/type/typecall.cpp` computes -- one element in
/// front of what the type states, so `T` with no dimension is one row of the batch.
Type *rowsOfType(Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() != TypeCode::Array) {
        return ArrayType::create(type);
    }
    const auto *array = tt::as_ptr<ArrayType>(type);
    std::vector<ExtentForm> forms;
    forms.reserve(array->rank() + 1);
    forms.push_back(ExtentForm::unknown());
    forms.insert(forms.end(), array->extents().begin(), array->extents().end());
    if (array->anyRank()) {
        return ArrayType::openRank(array->elemType(), forms);
    }
    return ArrayType::create(array->elemType(), forms, array->packName());
}

/// The signature a lifted function has: every ordinary parameter, every `with` parameter and the
/// result take the batch (`Lift<T>`), and a function-valued place takes its lifted self (a function
/// on rows), never a row of functions.
FunctionType *vmapMemberSignature(FunctionType *function);

/// `Lift<T>` for a type a value place takes: a tuple lifts to the tuple of its members' lifts (the
/// batch of a pair is a pair of batches), a function value lifts to its lifted self -- its own
/// signature lifted (`vmapMemberSignature`), which is what a lifted closure holds in the place of
/// the source's function -- and everything else is `RowsOf<T>`.
Type *liftedTypeOf(Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() == TypeCode::Function) {
        return vmapMemberSignature(tt::as_ptr<FunctionType>(type));
    }
    if (type->code() != TypeCode::Tuple) {
        return rowsOfType(type);
    }
    const auto *tuple = tt::as_ptr<camel::core::type::TupleType>(type);
    std::vector<Type *> members;
    members.reserve(tuple->size());
    for (size_t i = 0; i < tuple->size(); ++i) {
        Type *member = liftedTypeOf(tuple->typeAt(i));
        if (member == nullptr) {
            return nullptr;
        }
        members.push_back(member);
    }
    return camel::core::type::TupleType::create(members);
}

/// The type a port of a lifted signature takes: `RowsOf<T>`, and a function-valued port its lifted
/// self -- a function value a lifted body holds is a lifted closure, not one row of a batch of
/// functions.
Type *liftedPortType(Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    return type->code() == TypeCode::Function ? liftedTypeOf(type) : rowsOfType(type);
}

/// The parameter a repetition reads its row count from: the batch's first array parameter. A
/// closure carries its batch in its `with` parameters, so an ordinary parameter that holds a batch
/// is read first and a `with` parameter that holds one is read when there is none. `isWith` says
/// which list the index names; the answer is -1 when neither list holds an array.
size_t batchSampleParameter(FunctionType *signature, bool &isWith) {
    isWith = false;
    for (size_t i = 0; signature != nullptr && i < signature->normTypesCount(); ++i) {
        const Type *const type = signature->normTypeAt(i);
        if (type != nullptr && type->code() == TypeCode::Array) {
            return i;
        }
    }
    for (size_t i = 0; signature != nullptr && i < signature->withTypesCount(); ++i) {
        const Type *const type = signature->withTypeAt(i);
        if (type != nullptr && type->code() == TypeCode::Array) {
            isWith = true;
            return i;
        }
    }
    return static_cast<size_t>(-1);
}

/// The rule `family` files for `uri`, or nullptr and why not. The key -- the spelling the rule's
/// left side is written with, and its operand count -- is read off the operator itself
/// (`camel/core/forward.h#ruleKeyOf`): `tensor:matmul` is written `matmul(x, w)` because that is
/// the operator's name, and the two operators that cannot be spelled that way are named, with their
/// reasons, in `ruleKeyExceptions()`. Nothing is registered per operator.
std::optional<camel::core::RuleMatch>
ruleOfUri(const camel::core::RuleFamily &family, const std::string &uri, std::string &why) {
    const auto answer = family.ruleOf(uri);
    if (!answer.has_value()) {
        why = "the operator's own name says no key (no rule is written for a call of it)";
        return std::nullopt;
    }
    if (answer->status == camel::core::RuleLookup::NoRuleForPrimitive) {
        why = "the family holds no rule under that key";
    }
    return answer;
}

/// The rule's templates, by the name the index answered: what `genericRuleInstance` is asked for.
uint64_t ruleIdOf(camel::core::context::Context &context, const std::string &name) {
    const auto &table = camel::compile::gir::genericRuleTable(context);
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i] != nullptr && table[i]->name == name) {
            return static_cast<uint64_t>(i) + 1;
        }
    }
    return 0;
}

/// The rule of `family` that answers `uri` here: the key's one law, or -- when a key holds
/// several -- the law the operands' own types pick.
///
/// This family is the same choice the transpose family makes (`modules/transforms/transpose/
/// rules.cpp#chooseTransposedRule`) with one difference in what is compared: an instance here
/// is made at the **element** type of the operand, because that is the type a rule of this family
/// is generic in, and its ports are then compared with the operands' *batched* types --
/// `vmap_rule_idx:: <T>(xs: T[], i: int)` at `T = float` takes a `float[2, 3]` batch through its
/// `float[]` port. The relation is the call's (`Type::assignableFrom`, the port takes the operand),
/// and among the laws that take them the narrowest wins (`narrowerPortsThan`); two that both take
/// them with neither narrower are refused by name rather than picked by filing order.
std::optional<camel::core::RuleMatch> chooseRuleOfUri(
    const camel::core::RuleFamily &family, camel::core::context::Context &context,
    const camel::runtime::Program *program, const camel::graph::GraphView &function,
    gc_node_ref_t ref, const std::string &uri, std::string &why) {
    const std::vector<camel::core::RuleMatch> candidates = family.rulesOf(uri);
    if (candidates.empty()) {
        // One law, or no key, or no law: `ruleOfUri` says which, in the two reasons it already
        // spells.
        return ruleOfUri(family, uri, why);
    }
    const Type *operand = firstOperandTypeOf(function, ref);
    Type *elementType   = ruleElementTypeOf(
        operand != nullptr ? const_cast<Type *>(operand)
                           : const_cast<Type *>(function.typeOf(ref)));
    std::vector<Type *> actual;
    for (const camel::graph::NodeRef input :
         function.inputs(ref, camel::graph::PortGroup::Normal)) {
        actual.push_back(const_cast<Type *>(function.typeOf(input)));
    }
    // The ports past the data operands are the operator's own configuration -- `reshape`'s target
    // shape comes in `<>` position -- and a rule names them beside the value it batches, in port
    // order (`transpose/walk.cpp` says the same about the pullback's list). Without them a law that
    // names its shape would look like a law that names more ports than the operator has.
    for (const camel::graph::NodeRef input :
         function.inputs(ref, camel::graph::PortGroup::Context)) {
        actual.push_back(const_cast<Type *>(function.typeOf(input)));
    }
    // Which of the key's laws answers this batch is one question, asked in one place
    // (`rule_expand.cpp#chooseRuleAmong`); the batching family's own part is the type an instance
    // is made at -- the *element* of the operand, which is what makes `vmap_mul<float>` a law for a
    // `float[]` batch -- and the operand list, which carries the `<>` configuration beside the
    // value (so no lower bound is asked for here: `dataOperandCount` 0).
    const RuleChoice choice = chooseRuleAmong(
        context,
        program,
        candidates,
        std::vector<Type *>{elementType},
        actual,
        0,
        RuleChoiceWords{"law", "operands"});
    if (!choice.found()) {
        why = choice.why;
        return std::nullopt;
    }
    return camel::core::RuleMatch{camel::core::RuleLookup::Found, choice.rule};
}

// The lifting of a constant is a lambda beside the draft it writes through, not a free function:
// naming the draft's type in a signature would be one more transaction-external reference to it.
// The draft is written the same either way.

/// The name a graph is filed under, without its module qualifier and its type arguments: the leaf a
/// declaration writes. `rulesets.vmap::vmap_mul<float>` answers `vmap_mul`.
std::string leafNameOf(const std::string &filed) {
    size_t start     = filed.rfind("::");
    std::string leaf = start == std::string::npos ? filed : filed.substr(start + 2);
    const size_t cut = leaf.find_first_of("<$(");
    if (cut != std::string::npos) {
        leaf.resize(cut);
    }
    return leaf;
}

/// The function a rule's right side names, as a graph of the instance's program. The name is the
/// one the rule's syntax writes (`rhsCallee`, read by the same walk that files the rule); the graph
/// is what a function value is made from, and the instance is the program to make it in. A generic
/// function is filed under its declared name, so the graph is the one with that name.
rt::GCGraph *calleeGraphOf(
    const camel::compile::gir::GenericRuleInstance &instance, const std::string &name,
    std::string &why) {
    if (instance.program == nullptr) {
        why = "the rule has no right side to read";
        return nullptr;
    }
    if (name.empty()) {
        why = "the rule's right side calls no named function";
        return nullptr;
    }
    for (auto *graph : instance.program->graphs()) {
        if (graph != nullptr && graph->name() == name) {
            return graph;
        }
    }
    // A function of a module is filed under its qualified name, with the type arguments of a
    // generic instance after its own name: `rulesets.vmap::vmap_mul<float>` is the graph the rule's
    // right side names by `vmap_mul`. So the leaf of the filed name, without its qualifier and its
    // type arguments, is what the rule's syntax writes.
    for (auto *graph : instance.program->graphs()) {
        if (graph != nullptr && leafNameOf(graph->name()) == name) {
            return graph;
        }
    }
    std::string listed;
    size_t shown = 0;
    for (auto *graph : instance.program->graphs()) {
        if (graph == nullptr || shown++ >= 12) {
            continue;
        }
        listed += (listed.empty() ? "" : ", ") + graph->name();
    }
    why = "no graph of the rule's instance is named `" + name + "` (it holds: " + listed + ")";
    return nullptr;
}

/// Whether a node is written inside a branch's arm. An arm is a region of the body like any other,
/// and a node of it is in an arm when an arm region is an ancestor of the node's own -- the walk
/// reads through the `Block` and `Inline` regions in between (`isAncestorOf`, `graph.h`), which is
/// why an arm's region number is not the number every node of it is written into.
bool inArmRegion(const rt::GCGraph &function, gc_node_ref_t ref) {
    const uint32_t where = function.nodeRegion(ref);
    for (uint32_t r = 1; r < function.regionCount(); ++r) {
        const rt::GCRegion *region = function.region(r);
        if (region != nullptr && region->kind == rt::GCRegionKind::Arm &&
            function.isAncestorOf(r, where)) {
            return true;
        }
    }
    return false;
}

} // namespace

FunctionType *vmapSignature(FunctionType *function) {
    if (function == nullptr) {
        return nullptr;
    }
    // A `with` parameter has no port to enter the copied graph by (the same shape `jvp` states).
    if (function->withTypesCount() != 0) {
        return nullptr;
    }
    // A function a forward transform lifted: the batch is taken row by row over the lifted
    // function itself. Every port the lift gives it (a value and its tangent) takes rows and the
    // lifted answer's members take rows of their own, which is the lift of the signature the
    // un-lifted function batches to. The label names the lift (`Jvp<F>`); a function of the same
    // plain shape is a function of several parameters and is refused below.
    if (isLiftedCalleeType(function)) {
        return function->normTypesCount() > 0 ? vmapMemberSignature(function) : nullptr;
    }
    // One body is copied, so one ordinary parameter: a second ordinary parameter has no batching
    // rule to read its rows with.
    if (function->normTypesCount() != 1) {
        return nullptr;
    }
    Type *parameter = liftedPortType(function->normTypeAt(0));
    Type *result    = liftedTypeOf(function->exitType());
    if (parameter == nullptr || result == nullptr) {
        return nullptr;
    }
    camel::core::type::param_vec_t params;
    params.emplace_back(parameter, false);
    return FunctionType::create(camel::core::type::param_vec_t{}, params, result);
}

/// The reading of the ruleset's answers: how many primitives the walk asked about, how many the
/// family had a rule for, and how many it did not -- `missing` is the hole, and `asked=4 found=3
/// missing=1` is a rule that is missing, not a rule that was never asked for.
///
/// It is part of the transform's output, on stdout, always: a ruleset that is written is not a
/// ruleset that is used, so the count is what a reader checks, and a count behind an environment
/// variable would be a count nobody reads.
std::string askedFoundMissing(const WalkStop &graph) {
    const size_t missing = graph.asked > graph.found ? graph.asked - graph.found : 0;
    return std::format("asked={} found={} missing={}", graph.asked, graph.found, missing);
}

namespace {

/// The batched form of a value projection: the batched port type (`liftedPortType`) of each
/// ordinary and each `with` parameter, and the answer batched the way a lifted signature batches
/// it (`liftedTypeOf`). The projection a `JvpTangent` label names is a plain function, so its
/// batch is a plain function of the batched ports: a function-valued port takes its lifted self,
/// the same as in `vmapMemberSignature`.
FunctionType *liftedProjectionSignature(FunctionType *function) {
    camel::core::type::param_vec_t params;
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        Type *const parameter = liftedPortType(function->normTypeAt(i));
        if (parameter == nullptr) {
            return nullptr;
        }
        params.emplace_back(parameter, false);
    }
    camel::core::type::param_vec_t withs;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (function->withIsVarAt(i)) {
            return nullptr;
        }
        Type *const with = liftedPortType(function->withTypeAt(i));
        if (with == nullptr) {
            return nullptr;
        }
        withs.emplace_back(with, false);
    }
    Type *const result = liftedTypeOf(function->exitType());
    if (result == nullptr) {
        return nullptr;
    }
    return FunctionType::create(withs, params, result);
}

/// `JvpTangent<F, T>` batched: `JvpTangent<vmap F, vmap T>`. The label is part of the type's
/// identity (`lift.h`, the `JvpTangent` type function) and it is how a call reader takes the value
/// count from (`jvpValueCountOf`): the batch of a helper variant is a helper variant of the
/// batched computation, in the same positions, so the label survives the batch. A label that says
/// captures move has no projection expansion here, and the plain batched signature is written for
/// it instead.
FunctionType *vmapJvpTangentSignature(FunctionType *function) {
    if (!function->isInstanceOfTypeFunction("JvpTangent") ||
        !function->nominalValueArguments().empty()) {
        return nullptr;
    }
    const std::vector<Type *> &arguments = function->nominalTypeArguments();
    if (arguments.size() != 2 || arguments[0] == nullptr || arguments[1] == nullptr ||
        arguments[0]->code() != camel::core::type::TypeCode::Function ||
        arguments[1]->code() != camel::core::type::TypeCode::Tuple) {
        return nullptr;
    }
    auto *const projection     = static_cast<FunctionType *>(arguments[0]);
    const auto *const tangents = static_cast<const camel::core::type::TupleType *>(arguments[1]);
    if (projection->isOpen() || tangents->isCell() || tangents->isTagged()) {
        return nullptr;
    }
    FunctionType *const liftedProjection = liftedProjectionSignature(projection);
    if (liftedProjection == nullptr) {
        return nullptr;
    }
    std::vector<Type *> liftedTangents;
    for (size_t i = 0; i < tangents->size(); ++i) {
        Type *const tangent = rowsOfType(tangents->typeAt(i));
        if (tangent == nullptr) {
            return nullptr;
        }
        liftedTangents.push_back(tangent);
    }
    Type *const liftedTangentTuple =
        camel::core::type::TupleType::create(std::move(liftedTangents));
    return liftedTangentTuple != nullptr ? jvpTangentSignature(liftedProjection, liftedTangentTuple)
                                         : nullptr;
}

FunctionType *vmapMemberSignature(FunctionType *function) {
    if (function == nullptr ||
        (function->withTypesCount() == 0 && function->normTypesCount() == 0)) {
        return nullptr;
    }
    if (FunctionType *const lifted = vmapJvpTangentSignature(function)) {
        return lifted;
    }
    camel::core::type::param_vec_t params;
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        Type *parameter = liftedPortType(function->normTypeAt(i));
        if (parameter == nullptr) {
            return nullptr;
        }
        params.emplace_back(parameter, false);
    }
    camel::core::type::param_vec_t withs;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (function->withIsVarAt(i)) {
            return nullptr;
        }
        Type *with = liftedPortType(function->withTypeAt(i));
        if (with == nullptr) {
            return nullptr;
        }
        withs.emplace_back(with, false);
    }
    Type *result = liftedTypeOf(function->exitType());
    if (result == nullptr) {
        return nullptr;
    }
    return FunctionType::create(withs, params, result);
}

/// A constant lifted: the batch of one row (`[3.0]` is what a constant becomes, and every rule
/// broadcasts it over the batch it meets; `at` in `rulesets/vmap.cml` reads one row as that row at
/// every index). An array constant lifts the same way -- the array is the row, and the batch is
/// that one row -- which is what a body that multiplies by a written matrix needs.
gc_node_ref_t liftConstantBatch(
    WalkDraft &draft, Type *constantType, Type *liftedType, slot_t value, std::string &why) {
    if (liftedType == nullptr || liftedType->code() != TypeCode::Array) {
        why = "the lifted type of a constant is not an array";
        return rt::kInvalidNodeRef;
    }
    auto *one =
        Array::create(mm::autoSpace(), tt::as_ptr<ArrayType>(liftedType), static_cast<size_t>(1));
    if (one == nullptr) {
        why = "no array for the lifted constant";
        return rt::kInvalidNodeRef;
    }
    if (constantType->code() == TypeCode::Array) {
        // The row is the constant's own elements, so the batch is those bytes under one
        // leading extent of length one, and the shape is read from the value rather than
        // from the type: the type states no extent the value does not.
        const auto *source = fromSlot<Array *>(value);
        if (source == nullptr || source->isSlots()) {
            why = "a constant array whose elements are not stored as bytes";
            return rt::kInvalidNodeRef;
        }
        std::vector<int64_t> extents;
        extents.reserve(source->rank() + 1);
        extents.push_back(1);
        extents.insert(extents.end(), source->shape(), source->shape() + source->rank());
        auto *batch = Array::create(
            mm::autoSpace(),
            tt::as_ptr<ArrayType>(liftedType),
            std::span<const int64_t>(extents));
        if (batch == nullptr || batch->byteSize() != source->byteSize()) {
            why = "no array for the lifted constant";
            return rt::kInvalidNodeRef;
        }
        std::memcpy(batch->rawData(), source->rawData(), source->byteSize());
        return draft.staticValue(toSlot<Array *>(batch), liftedType, true);
    }
    switch (constantType->code()) {
    case TypeCode::Float64:
        one->dataAs<double>()[0] = fromSlot<double>(value);
        break;
    case TypeCode::Float32:
        one->dataAs<float>()[0] = fromSlot<float>(value);
        break;
    case TypeCode::Int64:
        one->dataAs<int64_t>()[0] = fromSlot<int64_t>(value);
        break;
    case TypeCode::Int32:
        one->dataAs<int32_t>()[0] = fromSlot<int32_t>(value);
        break;
    case TypeCode::Bool:
        one->dataAs<bool>()[0] = fromSlot<bool>(value);
        break;
    default:
        why = "a constant of a type this transform has no batch for";
        return rt::kInvalidNodeRef;
    }
    return draft.staticValue(toSlot<Array *>(one), liftedType, true);
}

/// What `rulesets.vmap` answers to the walk.
class VmapHost final : public WalkHost {
  public:
    explicit VmapHost(WalkState &state) : st_(state) {}

    std::vector<std::string> usedRules;
    std::vector<std::string> usedElements;

    const char *name() const override { return "vmap"; }
    Type *liftedType(Type *type) override { return liftedTypeOf(type); }
    FunctionType *liftedSignature(FunctionType *function) override {
        return vmapMemberSignature(function);
    }
    /// `vmap` is a transform the run time applies to a function value (`vmapKernel`): the value's
    /// closure names its code, and the kernel lifts that code with the value's captures. The lifted
    /// signature is the one a lifted callee takes (`vmapMemberSignature`, every port a row), the
    /// same signature `liftedSignature` answers for a callee the walk lifts by its code.
    const char *valueLiftOperator() const override { return "transforms:vmap"; }

    /// A function value is not a value the batch spreads over: its lift is its lifted self (the
    /// code of the function lifted with its captures), not a row of values the rules batch. A node
    /// answering one, nothing of whose inputs varies with the batch, is kept as the source wrote
    /// it: the rule set has no row for it and the body that would answer it is not entered (the
    /// call of a function that does not vary, like the gradient function of `vmap(grad(f))`).
    bool keepsAsSource(Type *answer) override {
        if (answer == nullptr) {
            return false;
        }
        if (answer->code() == TypeCode::Function) {
            return true;
        }
        if (answer->code() == TypeCode::Tuple) {
            const auto *tuple = tt::as_ptr<camel::core::type::TupleType>(answer);
            for (size_t i = 0; i < tuple->size(); ++i) {
                if (!keepsAsSource(tuple->typeAt(i))) {
                    return false;
                }
            }
            return true;
        }
        return false;
    }

    bool liftConstant(
        ReinterpWalk &walk, gc_node_ref_t node, Type *type, slot_t value, Lift &out,
        std::string &why) override {
        (void)node;
        // A value that holds no data -- the rules value of a rule set is the empty value of a
        // nominal type -- has no rows to batch: it lifts as itself, and reads the same at every
        // row. It is the source graph's value, so the lift's slot takes a count of its own.
        if (type != nullptr && type->code() == TypeCode::Struct &&
            camel::core::aggregateSize(type) == 0) {
            out = Lift{walk.draft().staticValue(value, type, true, true)};
            return out.valid();
        }
        const gc_node_ref_t made =
            liftConstantBatch(walk.draft(), type, rowsOfType(type), value, why);
        out = Lift{made};
        return made != rt::kInvalidNodeRef;
    }

    bool liftPrimitive(ReinterpWalk &walk, gc_node_ref_t ref, Lift &out) override {
        const rt::GCGraph &function = walk.source();
        WalkStop &stop              = st_.stop;
        const auto *body            = function.nodeBodyAs<rt::GCOperBody>(ref);
        const std::string uri(body->uri());
        // An arm of a branch: `vmap` runs both arms of an elementwise choice over the whole batch,
        // so an operator with an effect would run for the rows the mask did not choose. The check
        // is made here, where the operator is met, because the walk lifts in dependency order: an
        // arm's operators are met before the `Pick` itself. An operator that declares no effect at
        // all is read as having one (design principles 3.3).
        if (inArmRegion(function, ref) && camel::core::OperatorTable::instance().effectOf(uri) !=
                                              camel::core::sem::Effect::Pure) {
            st_.stop.construct = "a branch whose arm has an effect";
            st_.stop.uri       = uri;
            walk.stopAt(
                ref,
                "a branch whose arm has an effect",
                uri,
                std::format(
                    "an arm of the branch runs `{}`, which is not pure, and both arms of an "
                    "elementwise choice run over the whole batch: the rows the mask does not "
                    "choose would run it too",
                    uri));
            return false;
        }
        ++stop.asked;
        std::string why;
        const auto match = chooseRuleOfUri(
            st_.family,
            *st_.context,
            st_.program(),
            function.view(),
            ref,
            uri,
            why);
        if (!match.has_value() || match->status != camel::core::RuleLookup::Found) {
            walk.stopAt(
                ref,
                "",
                uri,
                !match.has_value() ? why
                                   : (match->status == camel::core::RuleLookup::NoSuchFamily
                                          ? "no ruleset module of that name is loaded"
                                          : "the ruleset holds no rule for this operator and "
                                            "operand count"));
            return false;
        }
        ++stop.found;
        usedRules.push_back(match->rule.name);
        noteLawApplied(LawReading{"vmap", function.name(), match->rule.name, uri});
        const gc_node_ref_t made = batchThroughRule(walk, ref, uri, *match);
        out                      = Lift{made};
        return made != rt::kInvalidNodeRef;
    }

    bool liftCallByRule(
        ReinterpWalk &walk, gc_node_ref_t ref, const std::string &filed, Lift &out,
        bool &handled) override {
        const rt::GCGraph &function = walk.source();
        WalkStop &stop              = st_.stop;
        const std::string name      = leafNameOf(filed);
        const size_t operands       = function.normInputsOf(ref).size();
        // A call is asked about like a primitive, by the key the family files a function under:
        // the callee's name and how many arguments the call passes. A family may hold a rule for a
        // function, and then the rule says which function does the batched work. A call the family
        // holds nothing for is not a hole: the callee is lifted itself, and the ask is not counted.
        ++stop.asked;
        const auto match = st_.family.ruleByHead(name, static_cast<uint32_t>(operands));
        if (match.status == camel::core::RuleLookup::NoRuleForPrimitive) {
            --stop.asked;
            handled = false;
            return true;
        }
        if (match.status != camel::core::RuleLookup::Found) {
            walk.stopAt(ref, "a call", name, "no ruleset module of that name is loaded");
            return false;
        }
        ++stop.found;
        usedRules.push_back(match.rule.name);
        noteLawApplied(LawReading{"vmap", function.name(), match.rule.name, name});
        const gc_node_ref_t made = batchThroughRule(walk, ref, name, match);
        if (made == rt::kInvalidNodeRef) {
            st_.stop.construct = "a call";
            return false;
        }
        out     = Lift{made};
        handled = true;
        return true;
    }

    bool liftBranch(ReinterpWalk &walk, gc_node_ref_t ref, Lift &out) override {
        // A branch under `vmap` is taken: both arms are lifted, and the walk closes the branch on
        // the lifted type of the value it yields once the arms have yielded. Neither arm runs
        // twice, so a branch whose arms are pure is answered here and nowhere else.
        //
        // An arm that writes, prints or otherwise leaves the program with a fact of its own is not
        // lifted, and the check is made where the operator is met (`liftPrimitive` asks whether the
        // node it is lifting lies in an arm), because the walk lifts in dependency order: an arm's
        // operators are met before the `Pick` itself, so a scan begun here would miss them.
        (void)walk;
        (void)ref;
        (void)out;
        return true;
    }

    bool closeBranch(
        ReinterpWalk &walk, gc_node_ref_t ref, gc_node_ref_t condition,
        std::span<const uint32_t> arms, Lift &out) override {
        // The value that chooses the arm is a value the walk lifted. Under this rule set every
        // lifted value that is not a constant is a batch, so a condition that is not constant is a
        // batch of choices: one branch cannot hold it, because a branch picks one arm for the whole
        // of its value and the rows of the batch do not all ask for the same one. The answer is the
        // elementwise choice of the two arms, and that choice is a rule of this family
        // (`vmap_rule_select`), written `select(c, a, b)` over the same lifted values.
        //
        // The rule is asked for by its head and its arity, not through a node: a branch is not a
        // call, so there is no callee to name and no function value to make. The rule set files a
        // head like any primitive, and its right side is Camel the front end compiled already --
        // `select` there is an ordinary call, so no library instance is asked of this transform.
        const Lift &chosen = walk.lifted(condition);
        if (chosen.valid() && !chosen.constant) {
            const auto match = st_.family.ruleByHead("select_choice", 3);
            if (match.status != camel::core::RuleLookup::Found) {
                walk.stopAt(
                    ref,
                    "a branch",
                    "select",
                    "the value that chooses the arm is a batch, and the rule set holds no rule for "
                    "`select_choice` with three arguments, so the two arms cannot be chosen "
                    "between element by element");
                out = Lift{};
                return false;
            }
            // What a branch yields is a value of its own type lifted the way this rule set lifts
            // every value (`liftedTypeOf`): a tuple is the tuple of its members' batches, and a
            // member that is not a tuple is one batch. The choice is made member by member down
            // that structure's leaves, which is the tree `camel::core::type::tree` defines.
            const rt::GCNode *const branch = walk.source().node(ref);
            Type *const valueType =
                branch != nullptr ? const_cast<Type *>(branch->dataType()) : nullptr;
            Type *const liftedValue = liftedTypeOf(valueType);
            if (liftedValue == nullptr) {
                walk.stopAt(
                    ref,
                    "a branch",
                    "select",
                    "the value the branch yields has no lifted type, so the two arms cannot be "
                    "chosen between element by element");
                out = Lift{};
                return false;
            }
            // A leaf that is not a batch of rows -- a function value, which lifts to a function on
            // batches rather than to a batch -- has no row to choose between: the branch is
            // refused, naming the member and its type rather than a sentence true of every
            // failure.
            if (const auto rejected =
                    camel::core::type::tree::firstRejectedLeaf(liftedValue, [](Type *leaf) {
                        return leaf != nullptr && leaf->code() == TypeCode::Array;
                    })) {
                const std::string leafType =
                    rejected->second != nullptr ? rejected->second->toString() : std::string("?");
                const std::string where =
                    rejected->first.empty()
                        ? std::string("the value the branch yields")
                        : "member `" + rejected->first + "` of the value the branch yields";
                const bool function =
                    rejected->second != nullptr && rejected->second->code() == TypeCode::Function;
                walk.stopAt(
                    ref,
                    "a branch",
                    "select",
                    std::format(
                        "{} is {}`{}`, which is not a batch of rows: the two arms cannot be chosen "
                        "between element by element",
                        where,
                        function ? "a function value " : "",
                        leafType));
                out = Lift{};
                return false;
            }
            // The arms are the branch's regions of the source graph, in the order the branch
            // writes them (`GCRegion::index`, not the region number): the values to choose between
            // are what each of them lifted, which is what `setArmResult` was given a line ago.
            std::vector<std::pair<uint32_t, uint32_t>> armRegions;
            const rt::GCGraph &source = walk.source();
            for (uint32_t r = 1; r < source.regionCount(); ++r) {
                const rt::GCRegion *arm = source.region(r);
                if (arm == nullptr || arm->kind != rt::GCRegionKind::Arm || arm->owner != ref) {
                    continue;
                }
                if (arm->result >= source.nodeCount() || !walk.hasLift(arm->result)) {
                    walk.stopAt(ref, "a branch", "select", "an arm of the branch was not lifted");
                    out = Lift{};
                    return false;
                }
                armRegions.emplace_back(arm->index, r);
            }
            std::sort(
                armRegions.begin(),
                armRegions.end(),
                [](const auto &left, const auto &right) { return left.first < right.first; });
            std::vector<gc_node_ref_t> armValues;
            armValues.reserve(armRegions.size());
            for (const auto &entry : armRegions) {
                armValues.push_back(walk.lifted(source.region(entry.second)->result).chain);
            }
            const gc_node_ref_t made =
                chooseMembers(walk, ref, match, chosen.chain, liftedValue, armValues);
            if (made == rt::kInvalidNodeRef) {
                out = Lift{};
                return false;
            }
            out = Lift{made};
            return true;
        }
        // A condition that does not vary with the batch: the branch is the body's own branch, on
        // the lifted type of the value it yields.
        return WalkHost::closeBranch(walk, ref, condition, arms, out);
    }

    /// The elementwise choice of the arms' values, member by member down the tree of what the
    /// branch yields (`camel::core::type::tree`): `values` holds the same place of every arm, and
    /// `type` is that place's lifted type. An inner node -- a tuple, since a struct's lift is a
    /// batch of rows and so a leaf -- is chosen member by member under the same mask and put back
    /// together into the same structure; every other type is a leaf, a batch, chosen once at the
    /// element of its array. A leaf that is not an array is not a row of a batch, and
    /// `closeBranch` refuses it by name before the choice begins.
    gc_node_ref_t chooseMembers(
        ReinterpWalk &walk, gc_node_ref_t ref, const camel::core::RuleMatch &match,
        gc_node_ref_t mask, Type *type, const std::vector<gc_node_ref_t> &values) {
        WalkDraft &draft = walk.draft();
        if (!camel::core::type::tree::isInternal(type)) {
            std::vector<gc_node_ref_t> arguments;
            arguments.reserve(values.size() + 1);
            arguments.push_back(mask);
            arguments.insert(arguments.end(), values.begin(), values.end());
            return batchChoiceRule(walk, ref, match, arguments, ruleElementTypeOf(type), type);
        }
        const auto count = camel::core::type::tree::arity(type);
        if (!count.has_value()) {
            walk.stopAt(
                ref,
                "a branch",
                "select",
                "the value the branch yields is not a structure whose members can be chosen");
            return rt::kInvalidNodeRef;
        }
        std::vector<gc_node_ref_t> members;
        members.reserve(*count);
        for (size_t i = 0; i < *count; ++i) {
            std::vector<gc_node_ref_t> reads;
            reads.reserve(values.size());
            for (gc_node_ref_t value : values) {
                const gc_node_ref_t read = draft.memberRead(type, i);
                if (read == rt::kInvalidNodeRef) {
                    walk.stopAt(
                        ref,
                        "a branch",
                        "select",
                        "a member of the value the branch yields was not read");
                    return rt::kInvalidNodeRef;
                }
                draft.setNormInputs(read, std::span<const gc_node_ref_t>(&value, 1));
                reads.push_back(read);
            }
            const gc_node_ref_t member = chooseMembers(
                walk,
                ref,
                match,
                mask,
                camel::core::type::tree::childType(type, i),
                reads);
            if (member == rt::kInvalidNodeRef) {
                return member;
            }
            members.push_back(member);
        }
        const gc_node_ref_t built = draft.construct(type, members);
        if (built == rt::kInvalidNodeRef) {
            walk.stopAt(
                ref,
                "a branch",
                "select",
                "the chosen members were not put back into a value");
        }
        return built;
    }

    bool acceptsAnswer(ReinterpWalk &walk, gc_node_ref_t node, const Lift &lift) override {
        if (!lift.constant) {
            return true;
        }
        // The body's whole answer is a constant, so its batch is the one row `liftConstant` wrote
        // and not the batch the caller has: a constant is a fine operand, but as an answer it is a
        // length the caller did not ask for.
        walk.stopAt(
            node,
            "an answer of one row",
            "the exit",
            "the body's answer is a constant, whose batch is one row, and the batched graph has no "
            "node that spreads one row over the caller's batch");
        return false;
    }

    /// A callee the walk lifts by its code -- a `flatten` inside the body, a function the body
    /// calls, a body it takes as a value -- is read the way the body is: its loops are judged
    /// and rewritten into repetitions first, in a program this host keeps, and the walk lifts
    /// the rewritten graph.
    std::vector<LoopToEach> rewrittenCallees;
    bool calleeToLift(const rt::GCGraph *&graph, const rt::Program *&program) override {
        if (graph == nullptr) {
            return true;
        }
        LoopToEach asked = loopToEachOf(st_.context, program, *graph);
        if (asked.graph == nullptr) {
            return true;
        }
        if (asked.refusedLoop != rt::kInvalidNodeRef) {
            st_.stop.origin =
                static_cast<camel::source::origin_id_t>(graph->nodeOrigin(asked.refusedLoop));
            st_.stop.construct = asked.construct;
            st_.stop.why       = asked.why;
            st_.os << "REINTERP vmap function=" << graph->name()
                   << " skip=" << refusalCauseName(RefusalCause::Loop)
                   << " construct=" << asked.construct << '\n';
            noteRefusal(RefusalReading("vmap", graph->name(), RefusalCause::Loop)
                            .atConstruct(asked.construct));
            return false;
        }
        st_.group.adopt(*asked.program.get());
        rewrittenCallees.push_back(std::move(asked));
        graph   = rewrittenCallees.back().graph;
        program = rewrittenCallees.back().program.get();
        return true;
    }
    void readMember(
        ReinterpWalk &walk, GraphId member, FunctionType *signature, size_t copied,
        size_t seen) override {
        std::string rules;
        for (const std::string &rule : usedRules) {
            rules += (rules.empty() ? "" : ",") + rule;
        }
        std::string elements;
        for (const std::string &element : usedElements) {
            elements += (elements.empty() ? "" : ",") + element;
        }
        st_.os << "REINTERP vmap function=" << walk.source().name()
               << " graph=" << rt::toValue(member) << " type=" << signature->toString()
               << " nodes=" << walk.source().nodeCount() << " kinds=" << copied << '/' << seen
               << " " << askedFoundMissing(st_.stop) << " rules=" << (rules.empty() ? "-" : rules)
               << " elements=" << (elements.empty() ? "-" : elements) << '\n';
    }

    void readStop(ReinterpWalk &walk) override {
        const WalkStop &stop        = st_.stop;
        const std::string_view name = walk.source().name();
        if (stop.construct == "the exit" && stop.why == "the lifted value has no type") {
            st_.os << "REINTERP vmap function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::ExitType) << '\n';
            noteRefusal(
                RefusalReading("vmap", name, RefusalCause::ExitType).atConstruct("the exit"));
            return;
        }
        if (stop.construct == "the exit") {
            st_.os << "REINTERP vmap function=" << name
                   << " skip=" << refusalCauseName(RefusalCause::Exit) << '\n';
            noteRefusal(RefusalReading("vmap", name, RefusalCause::Exit).atConstruct("the exit"));
            return;
        }
        st_.os << "REINTERP vmap function=" << name
               << " skip=" << refusalCauseName(RefusalCause::Body)
               << " construct=" << (stop.construct.empty() ? "-" : stop.construct)
               << " uri=" << (stop.uri.empty() ? "-" : stop.uri) << askedFoundMissing(stop) << '\n';
        noteRefusal(RefusalReading("vmap", name, RefusalCause::Body)
                        .atUri(stop.uri)
                        .atConstruct(stop.construct));
    }

    /// A repetition of the source body lifted into the batched graph.
    ///
    /// `docs/design/transforms/library.cn.md` §4 lifts a repetition: the body's region is lifted
    /// by the same rules as the rest of the body, the iteration space and the condition stay the
    /// ones the source wrote (they are one for every row of the batch), and the rounds' values
    /// are gathered into `[round, row, ...]` and then have their first two dimensions exchanged.
    /// So:
    ///
    ///  - the space is written unbatched in the lifted graph (an interval keeps its range and its
    ///    two bounds; an array form keeps its array): one space for the whole batch;
    ///  - the element of a round and the round's number are one value for the whole batch and are
    ///    read as a batch of one row (`lift`, through the carrier rule `vmap_rule_one_row`), which
    ///    broadcasts the way a constant does; the condition is one value for the whole batch and
    ///    its region is copied unbatched (constants, primitives and calls as the source wrote
    ///    them);
    ///  - the body's region is the lifted round's value, of type `RowsOf<R>`; the EACH's own value
    ///    is `RowsOf<R[]>` (`[round, row, ...]`), and a call to `swap_rounds_rows` (through
    ///    `vmap_rule_swap_rounds_rows`) exchanges the first two dimensions into `[row, round,
    ///    ...]`. The row count is the batch's length, a plain `len` of the batch's first array
    ///    parameter, so a batch of no round still has its rows.
    struct LiftedEach {
        gc_node_ref_t each            = rt::kInvalidNodeRef;
        uint32_t parentRegion         = 0;
        uint32_t bodyRegion           = 0;
        uint32_t condRegion           = 0;
        gc_node_ref_t roundPort       = rt::kInvalidNodeRef;
        gc_node_ref_t bodyWrap        = rt::kInvalidNodeRef;
        gc_node_ref_t roundWrap       = rt::kInvalidNodeRef;
        gc_node_ref_t condRead        = rt::kInvalidNodeRef;
        gc_node_ref_t sourceBodyPort  = rt::kInvalidNodeRef;
        gc_node_ref_t sourceCondPort  = rt::kInvalidNodeRef;
        gc_node_ref_t sourceRoundPort = rt::kInvalidNodeRef;
        Type *elementType             = nullptr;
        Type *roundType               = nullptr;
        size_t sampleParameter        = static_cast<size_t>(-1);
        bool sampleIsWith             = false;
        bool keep                     = false;
        bool interval                 = false;
        bool elementVoid              = false;
        // A round whose result is an array, a struct or a tuple is lifted as two repetitions: a
        // collecting repetition over the rows of the batch (`each`, the node the walk lifts to),
        // and inside its body the source's own repetition over the rounds (`innerEach`), whose body
        // is the source's round copied for one row. The nodes of the source's regions are copied
        // where they are read, with the row's own values, into the row's body and condition regions
        // (`rowBodyRegion`, `rowCondRegion`).
        bool rowWise                 = false;
        gc_node_ref_t innerEach      = rt::kInvalidNodeRef;
        uint32_t sourceBodyRegion    = 0;
        uint32_t sourceCondRegion    = 0;
        uint32_t outerBodyRegion     = 0;
        uint32_t rowBodyRegion       = 0;
        uint32_t rowCondRegion       = 0;
        gc_node_ref_t outerBodyPort  = rt::kInvalidNodeRef;
        gc_node_ref_t outerRoundPort = rt::kInvalidNodeRef;
        gc_node_ref_t innerBodyPort  = rt::kInvalidNodeRef;
        gc_node_ref_t innerCondPort  = rt::kInvalidNodeRef;
        gc_node_ref_t innerRoundPort = rt::kInvalidNodeRef;
    };
    // The repetitions of the source body, by the source's EACH node; the source port nodes that
    // read a round's element or number, by the source's EACH node; the source's body and condition
    // regions of a row-wise repetition, by the repetition; and the nodes the lift writes as the
    // source wrote them (a condition's constants, primitives and calls, and an interval's range):
    // the ones the rule set is not asked about.
    std::unordered_map<gc_node_ref_t, LiftedEach> eachOf_;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> portEach_;
    std::unordered_map<uint32_t, gc_node_ref_t> rowEachOf_;
    std::unordered_set<gc_node_ref_t> plainNodes_;
    // What the source-constant check has answered so far: 0 unknown, 1 no, 2 yes.
    std::vector<uint8_t> sourceConstant_;

    /// The params of a region with one port: the round's element.
    static FunctionType *onePortParams(Type *type) {
        camel::core::type::param_vec_t params;
        params.push_back({type, false});
        return FunctionType::create(camel::core::type::param_vec_t{}, params, Type::Void());
    }

    /// Whether an array type states every length its rows have: the batch of one row a round's
    /// element is read as has to have the dimensions the element has.
    static bool arrayExtentsKnown(Type *type) {
        if (type == nullptr || type->code() != TypeCode::Array) {
            return true;
        }
        const auto *const arrayType = tt::as_ptr<ArrayType>(type);
        if (arrayType->anyRank()) {
            return false;
        }
        for (const auto &extent : arrayType->extents()) {
            if (!extent.isConstant()) {
                return false;
            }
        }
        return true;
    }

    /// Whether the source's node reads the same at every row: a constant, a capture, or a
    /// primitive or call over values that are.
    bool sourceConstantNode(ReinterpWalk &walk, gc_node_ref_t ref) {
        const rt::GCGraph &source = walk.source();
        if (ref >= source.nodeCount()) {
            return false;
        }
        uint8_t &memo = sourceConstant_[ref];
        if (memo != 0) {
            return memo == 2;
        }
        const rt::GCNode *const node = source.node(ref);
        bool answer                  = false;
        if (node != nullptr) {
            switch (node->kind) {
            case rt::GCNodeKind::Data:
                answer = true;
                break;
            case rt::GCNodeKind::Port:
                for (gc_node_ref_t capture :
                     source.view().ports(camel::graph::PortGroup::Capture)) {
                    answer = answer || capture == ref;
                }
                break;
            case rt::GCNodeKind::Oper:
            case rt::GCNodeKind::Func: {
                const Type *const type = node->dataType();
                answer                 = type != nullptr && type->code() != TypeCode::Function &&
                                         type->code() != TypeCode::Tuple;
                for (gc_node_ref_t input : source.normInputsOf(ref)) {
                    answer = answer && sourceConstantNode(walk, input);
                }
                for (gc_node_ref_t input : source.withInputsOf(ref)) {
                    answer = answer && sourceConstantNode(walk, input);
                }
                break;
            }
            default:
                break;
            }
        }
        memo = answer ? 2 : 1;
        return answer;
    }

    /// The value of a helper of the rule set at one type: `head` is the rule a helper's own
    /// carrier names (a rule no node of a body answers to), instantiated at `types`, and the
    /// helper's graph is the name its right side calls. The instance's program is adopted as
    /// `ruleCalleeOf` does, and the call passes the arguments given.
    gc_node_ref_t helperCall(
        ReinterpWalk &walk, gc_node_ref_t ref, const std::string &head, const std::string &at,
        std::span<Type *const> types, Type *resultType,
        const std::vector<gc_node_ref_t> &arguments) {
        const rt::GCGraph *function = &walk.source();
        WalkDraft &draft            = walk.draft();
        WalkStop &refused           = st_.stop;
        const auto &context         = st_.context;
        const auto fail             = [&](std::string why) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = at;
            refused.why    = std::move(why);
            return rt::kInvalidNodeRef;
        };
        const auto match = st_.family.ruleByHead(head, static_cast<uint32_t>(arguments.size()));
        if (match.status != camel::core::RuleLookup::Found) {
            return fail("the rule set has no rule that names the " + head + " helper");
        }
        usedRules.push_back(match.rule.name);
        noteLawApplied(LawReading{"vmap", function->name(), match.rule.name, head});
        const uint64_t ruleId = ruleIdOf(*context, match.rule.name);
        if (ruleId == 0) {
            return fail("the rule is named in the index but not registered");
        }
        const size_t at0 = camel::compile::gir::genericRuleInstance(
            *context,
            st_.program(),
            ruleId,
            std::vector<Type *>(types.begin(), types.end()),
            {});
        const auto *entry = camel::compile::gir::genericRuleEntry(*context, ruleId);
        const camel::compile::gir::GenericRuleInstance *found =
            camel::compile::gir::genericRuleInstanceAt(*context, st_.program(), ruleId, at0);
        if (entry == nullptr || found == nullptr || !found->made) {
            return fail(
                found != nullptr && !found->why.empty() ? found->why
                                                        : "no instance of the rule at this type");
        }
        std::string calleeWhy;
        auto *callee = ruleCalleeOf(*found, match.rule.rhsCallee, calleeWhy);
        if (callee == nullptr || found->program == nullptr) {
            return fail(
                calleeWhy.empty() ? "the rule's helper is not a graph a value can name"
                                  : calleeWhy);
        }
        const auto *closureType = camel::core::type::TupleType::create(std::vector<Type *>{});
        auto *functionValue     = ::Function::create(
            callee,
            closureType,
            mm::autoSpace(),
            camel::runtime::holderTableOf(*found->program, callee));
        if (functionValue == nullptr) {
            return fail("the rule's function is not a graph a value can name");
        }
        const gc_node_ref_t named = draft.staticValue(
            toSlot<::Function *>(functionValue),
            const_cast<FunctionType *>(callee->funcType()),
            false);
        return draft.call(resultType, arguments, std::span<const gc_node_ref_t>(&named, 1));
    }

    /// A node written as the source wrote it, unbatched: a constant, a primitive, or a direct
    /// call, its inputs the plain values `plainOf` reads. Used for an interval's range and for
    /// everything a repetition's condition is written from.
    gc_node_ref_t
    plainCopy(ReinterpWalk &walk, gc_node_ref_t ref, std::vector<gc_node_ref_t> &stack) {
        const rt::GCGraph &source    = walk.source();
        const rt::GCNode *const node = source.node(ref);
        if (node == nullptr) {
            return rt::kInvalidNodeRef;
        }
        WalkDraft &draft      = walk.draft();
        Type *const type      = const_cast<Type *>(node->dataType());
        const uint32_t region = walk.liftedRegionOf(source.nodeRegion(ref));
        draft.writeIn(region);
        if (node->kind == rt::GCNodeKind::Data) {
            const auto value = source.view().constantOf(ref);
            if (!value.has_value()) {
                return rt::kInvalidNodeRef;
            }
            return draft.staticValue(*value, type, true, true);
        }
        draft.writeIn(region);
        std::vector<gc_node_ref_t> norm;
        std::vector<gc_node_ref_t> with;
        for (gc_node_ref_t input : source.normInputsOf(ref)) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            if (!plainOf(walk, input, plain, stack)) {
                return rt::kInvalidNodeRef;
            }
            norm.push_back(plain);
        }
        for (gc_node_ref_t input : source.withInputsOf(ref)) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            if (!plainOf(walk, input, plain, stack)) {
                return rt::kInvalidNodeRef;
            }
            with.push_back(plain);
        }
        if (node->kind == rt::GCNodeKind::Oper) {
            const auto *const body = source.nodeBodyAs<rt::GCOperBody>(ref);
            if (body == nullptr) {
                return rt::kInvalidNodeRef;
            }
            draft.writeIn(region);
            const gc_node_ref_t made = draft.primitive(type, body->uri(), 0, body->signature);
            if (made == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            if (!norm.empty()) {
                draft.setNormInputs(made, norm);
            }
            if (!with.empty()) {
                draft.setWithInputs(made, with);
            }
            return made;
        }
        if (node->kind == rt::GCNodeKind::Func) {
            const rt::Program *const program = walk.program();
            const rt::GCGraph *const named =
                program != nullptr ? program->calleeOf(program->enclosingTable(source), source, ref)
                                   : nullptr;
            if (named == nullptr) {
                return rt::kInvalidNodeRef;
            }
            draft.writeIn(region);
            const gc_node_ref_t made = draft.directCall(named->id(), type, norm, with);
            return made;
        }
        return rt::kInvalidNodeRef;
    }

    /// The plain value behind a lift: what was kept as the source wrote it, or the one row of a
    /// batch of one row. False when the value varies with the row of the batch.
    bool plainOf(
        ReinterpWalk &walk, gc_node_ref_t input, gc_node_ref_t &out,
        std::vector<gc_node_ref_t> &stack) {
        const rt::GCGraph &source = walk.source();
        if (input >= source.nodeCount() || !walk.hasLift(input)) {
            return false;
        }
        const Lift &lift = walk.lifted(input);
        if (lift.unlifted) {
            out = lift.chain;
            return true;
        }
        if (!lift.constant && !sourceConstantNode(walk, input)) {
            return false;
        }
        const rt::GCNode *const node = source.node(input);
        if (node == nullptr || node->dataType() == nullptr) {
            return false;
        }
        WalkDraft &draft = walk.draft();
        // A constant the whole batch reads is written as the source wrote it -- a static, a
        // primitive over plain values, a direct call -- where the value is not one the closure
        // holds; a capture is read as the one row of its batch of one row.
        if (node->kind != rt::GCNodeKind::Port) {
            if (std::find(stack.begin(), stack.end(), input) == stack.end()) {
                stack.push_back(input);
                const gc_node_ref_t plain = plainCopy(walk, input, stack);
                stack.pop_back();
                if (plain != rt::kInvalidNodeRef) {
                    out = plain;
                    return true;
                }
            }
        }
        const gc_node_ref_t zero =
            draft.staticValue(toSlot<int64_t>(0), Type::Int64(), true, false);
        const gc_node_ref_t made =
            draft.primitive(const_cast<Type *>(node->dataType()), camel::core::uri::IndexArr);
        if (made == rt::kInvalidNodeRef) {
            return false;
        }
        const gc_node_ref_t arguments[] = {lift.chain, zero};
        draft.setNormInputs(made, arguments);
        out = made;
        return true;
    }

    bool prepareRepetitions(ReinterpWalk &walk, std::vector<uint32_t> &liftedRegion) override {
        (void)liftedRegion;
        const rt::GCGraph &source = walk.source();
        sourceConstant_.assign(source.nodeCount(), 0);
        for (gc_node_ref_t ref = 0; ref < source.nodeCount(); ++ref) {
            const rt::GCNode *const node = source.node(ref);
            if (node == nullptr || node->kind != rt::GCNodeKind::Each) {
                continue;
            }
            if (!prepareEach(walk, ref)) {
                return false;
            }
        }
        return true;
    }

    bool prepareEach(ReinterpWalk &walk, gc_node_ref_t ref) {
        const rt::GCGraph &source = walk.source();
        WalkDraft &draft          = walk.draft();
        const auto refuse         = [&](std::string construct, std::string why) {
            walk.stopAt(ref, std::move(construct), "", std::move(why));
            return false;
        };
        const rt::GCNode *const eachNode = source.node(ref);
        if (eachNode == nullptr) {
            return refuse("an each", "the repetition has no node");
        }
        const rt::GCEachBody each = source.eachBodyOf(ref);
        if (each.join == rt::EachJoin::Arrived) {
            return refuse(
                "an each arrived",
                "a repetition that arrives is not lifted: its rounds are "
                "read by arrival, and the batch has one place per row");
        }
        const bool keep     = each.join == rt::EachJoin::Keep;
        const bool interval = each.spaceForm == 1;
        const std::vector<gc_node_ref_t> norm(
            source.normInputsOf(ref).begin(),
            source.normInputsOf(ref).end());
        const std::vector<gc_node_ref_t> with(
            source.withInputsOf(ref).begin(),
            source.withInputsOf(ref).end());
        if (with.size() != (keep ? size_t{3} : size_t{2})) {
            return refuse(
                "an each",
                "the repetition's `with` inputs are not its round's value, its condition (when "
                "it keeps) and its round's number");
        }
        uint32_t bodyRegion = 0;
        uint32_t condRegion = 0;
        for (uint32_t r = 1; r < source.regionCount(); ++r) {
            const rt::GCRegion *const region = source.region(r);
            if (region == nullptr || region->owner != ref) {
                continue;
            }
            if (region->kind == rt::GCRegionKind::EachBody && bodyRegion == 0) {
                bodyRegion = r;
            } else if (region->kind == rt::GCRegionKind::EachCond && condRegion == 0) {
                condRegion = r;
            }
        }
        if (bodyRegion == 0) {
            return refuse("an each", "the repetition has no body region");
        }
        if (keep && condRegion == 0) {
            return refuse("an each", "the repetition keeps its rounds and has no condition region");
        }
        const auto bodyPorts = source.regionPorts(bodyRegion);
        if (bodyPorts.size() != 1 || source.node(bodyPorts[0]) == nullptr ||
            source.node(bodyPorts[0])->dataType() == nullptr) {
            return refuse(
                "an each",
                "the body region of a repetition gives its round one element, and this one does "
                "not");
        }
        const gc_node_ref_t sourceBodyPort = bodyPorts[0];
        Type *const elementType = const_cast<Type *>(source.node(sourceBodyPort)->dataType());
        if (!arrayExtentsKnown(elementType)) {
            return refuse(
                "an each whose element is an array whose length is not written",
                "the element of a round is one value the whole batch reads, and the batch of one "
                "row it is read as has no length to give an element whose own length is not "
                "written");
        }
        if (elementType->code() == TypeCode::Function) {
            return refuse(
                "an each whose element is a function value",
                "the element of a round is read as the batch of one row, and a function value is "
                "not a row of a batch");
        }
        // The round's result: the row of the lifted EACH's value, or -- for an array, a struct or a
        // tuple, none of which is a row the elementwise lift writes -- the value of the inner
        // repetition of a row-wise lift.
        const rt::GCNode *const roundNode =
            with[0] < source.nodeCount() ? source.node(with[0]) : nullptr;
        if (roundNode == nullptr || roundNode->dataType() == nullptr) {
            return refuse("an each", "the value of a round has no type");
        }
        Type *const roundType    = const_cast<Type *>(roundNode->dataType());
        const TypeCode roundCode = roundType->code();
        // A round whose result is an array, a struct or a tuple is not a row the elementwise lift
        // writes: its values are a repetition of their own, so the repetition is lifted as two of
        // them -- the rows of the batch over the source's rounds, the source's round copied for
        // one row. A tuple has no row of its own either: its lift is its members' batches.
        const bool rowWise = roundCode == TypeCode::Array || roundCode == TypeCode::Struct ||
                             roundCode == TypeCode::Tuple;
        if (roundCode == TypeCode::Function) {
            return refuse(
                "an each whose round's result is a function value",
                "a round's result is the row the lifted value gives each row of the batch, and a "
                "function value is not a row of a batch");
        }
        // The space is one for every row of the batch and is written unbatched.
        if (interval) {
            if (norm.size() != 3 || source.node(norm[0]) == nullptr) {
                return refuse(
                    "an each over a range",
                    "the interval the repetition walks is not a range and its two bounds");
            }
            const rt::GCNodeKind kind = source.node(norm[0])->kind;
            if (kind != rt::GCNodeKind::Oper && kind != rt::GCNodeKind::Data) {
                return refuse(
                    "an each over a range",
                    "the range the repetition walks is not one the source wrote: it is read from "
                    "a value of the body, and one repetition is one space for the whole batch");
            }
            if (!sourceConstantNode(walk, norm[1]) || !sourceConstantNode(walk, norm[2])) {
                return refuse(
                    "an each whose space is not the same for every row",
                    "the bounds of the repetition's range are not written constants: the rows of "
                    "the batch would walk different ranges, and one repetition is one space");
            }
            plainNodes_.insert(norm[0]);
        } else {
            if (norm.size() != 1) {
                return refuse(
                    "an each",
                    "the array form of a repetition walks one array, and this one does not");
            }
            if (!sourceConstantNode(walk, norm[0])) {
                return refuse(
                    "an each whose space is not the same for every row",
                    "the array the repetition walks is not a constant the whole batch reads: the "
                    "rows of the batch would walk their own arrays, and one repetition is one "
                    "space");
            }
        }
        // The round number: the last `with` input, a plain int port of the EACH.
        const gc_node_ref_t sourceRoundPort = with.back();
        {
            const rt::GCNode *const port =
                sourceRoundPort < source.nodeCount() ? source.node(sourceRoundPort) : nullptr;
            if (port == nullptr || port->kind != rt::GCNodeKind::Port ||
                port->dataType() == nullptr || port->dataType()->code() != TypeCode::Int64) {
                return refuse(
                    "an each",
                    "the round's number of the repetition is not a plain int port: the rounds "
                    "are counted in one slot per EACH");
            }
        }
        gc_node_ref_t sourceCondPort = rt::kInvalidNodeRef;
        if (keep) {
            const auto condPorts = source.regionPorts(condRegion);
            if (condPorts.size() != 1 || source.node(condPorts[0]) == nullptr) {
                return refuse(
                    "an each",
                    "the condition region of a repetition gives its round one element, and this "
                    "one does not");
            }
            sourceCondPort                 = condPorts[0];
            const rt::GCRegion *const cond = source.region(condRegion);
            if (cond == nullptr || cond->result == rt::kInvalidNodeRef ||
                source.node(cond->result) == nullptr ||
                source.node(cond->result)->dataType() == nullptr ||
                source.node(cond->result)->dataType()->code() != TypeCode::Bool) {
                return refuse(
                    "an each",
                    "the condition of a repetition yields no bool: the rounds a repetition keeps "
                    "are chosen by one value for the whole batch");
            }
            for (gc_node_ref_t x = 0; x < source.nodeCount(); ++x) {
                const rt::GCNode *const node = source.node(x);
                if (node == nullptr || x == ref ||
                    !source.isAncestorOf(condRegion, source.nodeRegion(x))) {
                    continue;
                }
                if (source.nodeRegion(x) != condRegion) {
                    return refuse(
                        "an each whose condition holds a region of its own",
                        "the condition of a repetition is copied as the source wrote it: "
                        "constants, operators, calls and the round's element");
                }
                if (x == sourceCondPort) {
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Data || node->kind == rt::GCNodeKind::Oper) {
                    plainNodes_.insert(x);
                } else if (node->kind == rt::GCNodeKind::Func) {
                    const rt::Program *const program = walk.program();
                    const rt::GCGraph *const named =
                        program != nullptr
                            ? program->calleeOf(program->enclosingTable(source), source, x)
                            : nullptr;
                    const Type *const type = node->dataType();
                    const bool valueNode = type != nullptr && type->code() == TypeCode::Function &&
                                           (named == nullptr || type->equals(named->funcType()));
                    if (named == nullptr || valueNode) {
                        return refuse(
                            "an each whose condition reads a function value",
                            "a function value computed in the condition is its own value per "
                            "row, and a condition of a repetition is one value for the whole "
                            "batch");
                    }
                    plainNodes_.insert(x);
                } else {
                    return refuse(
                        "an each whose condition is written from another kind of node",
                        "the condition of a repetition is copied as the source wrote it: "
                        "constants, operators, calls and the round's element");
                }
            }
            // Everything the condition reads from outside its region is a constant the whole
            // batch reads; a value that varies with the row is refused by name, rather than
            // copied as the first row's.
            const auto checkInput = [&](gc_node_ref_t input) -> bool {
                if (input >= source.nodeCount() || source.node(input) == nullptr) {
                    return false;
                }
                if (source.isAncestorOf(condRegion, source.nodeRegion(input))) {
                    return true;
                }
                const rt::GCNode *const node = source.node(input);
                if (node->kind == rt::GCNodeKind::Port) {
                    for (gc_node_ref_t capture :
                         source.view().ports(camel::graph::PortGroup::Capture)) {
                        if (capture == input) {
                            return true;
                        }
                    }
                    return false;
                }
                if (node->kind == rt::GCNodeKind::Data) {
                    return true;
                }
                return sourceConstantNode(walk, input);
            };
            for (gc_node_ref_t x = 0; x < source.nodeCount(); ++x) {
                const rt::GCNode *const node = source.node(x);
                if (node == nullptr || x == ref || x == sourceCondPort ||
                    source.nodeRegion(x) != condRegion ||
                    (node->kind != rt::GCNodeKind::Oper && node->kind != rt::GCNodeKind::Func)) {
                    continue;
                }
                for (gc_node_ref_t input : source.normInputsOf(x)) {
                    if (!checkInput(input)) {
                        return refuse(
                            "an each whose condition is not the same for every row",
                            "the condition of the repetition reads a value that varies with the "
                            "row of the batch, and a condition is one for the whole batch");
                    }
                }
                for (gc_node_ref_t input : source.withInputsOf(x)) {
                    if (!checkInput(input)) {
                        return refuse(
                            "an each whose condition is not the same for every row",
                            "the condition of the repetition reads a value that varies with the "
                            "row of the batch, and a condition is one for the whole batch");
                    }
                }
            }
        }
        // The rows a repetition takes its count from: the batch's first array parameter.
        bool sampleIsWith            = false;
        const size_t sampleParameter = batchSampleParameter(walk.signature(), sampleIsWith);
        if (sampleParameter == static_cast<size_t>(-1)) {
            return refuse(
                "an each",
                "the batch has no array among the lifted parameters, and a repetition takes the "
                "rows of its rounds from the length of one");
        }
        const uint32_t parent = walk.liftedRegionOf(source.nodeRegion(ref));
        LiftedEach lifted;
        lifted.sourceBodyPort  = sourceBodyPort;
        lifted.sourceCondPort  = sourceCondPort;
        lifted.sourceRoundPort = sourceRoundPort;
        lifted.elementType     = elementType;
        lifted.roundType       = roundType;
        lifted.sampleParameter = sampleParameter;
        lifted.sampleIsWith    = sampleIsWith;
        lifted.keep            = keep;
        lifted.interval        = interval;
        lifted.parentRegion    = parent;
        lifted.elementVoid     = elementType->code() == TypeCode::Void;
        if (rowWise) {
            lifted.rowWise = true;
            if (!prepareRowEach(walk, ref, lifted, each, bodyRegion, condRegion)) {
                return false;
            }
            portEach_[sourceBodyPort]  = ref;
            portEach_[sourceRoundPort] = ref;
            if (keep) {
                portEach_[sourceCondPort] = ref;
            }
            eachOf_[ref] = lifted;
            return true;
        }
        rt::GCEachBody liftedBody{};
        liftedBody.join      = each.join;
        liftedBody.spaceForm = each.spaceForm;
        draft.writeIn(parent);
        // The repetition's value is one row-batch per round (ArrayType(RowsOf<R>)): the rows
        // come first here and the exchange into Lift<R[]> is the swap call the node lifts to.
        Type *const eachValueType      = ArrayType::create(rowsOfType(roundType));
        const gc_node_ref_t liftedEach = draft.addEach(liftedBody, eachValueType);
        if (liftedEach == rt::kInvalidNodeRef) {
            return refuse("an each", "the repetition was not written");
        }
        lifted.each = liftedEach;
        // The body's and the condition's regions were copied with the rest of the body before the
        // walk (one per region of the source, owned by nothing yet): the repetition owns them
        // instead, and the body's nodes are written into them as the source wrote them.
        lifted.bodyRegion = walk.liftedRegionOf(bodyRegion);
        lifted.condRegion = keep ? walk.liftedRegionOf(condRegion) : 0;
        if (lifted.bodyRegion == 0 || (keep && lifted.condRegion == 0)) {
            return refuse("an each", "the repetition's regions were not copied with the body");
        }
        draft.setRegionOwner(lifted.bodyRegion, liftedEach, source.region(bodyRegion)->index);
        if (keep) {
            draft.setRegionOwner(lifted.condRegion, liftedEach, source.region(condRegion)->index);
        }
        draft.writeIn(lifted.bodyRegion);
        const gc_node_ref_t bodyPort       = draft.addPortIn(lifted.bodyRegion, elementType);
        const gc_node_ref_t bodyPortList[] = {bodyPort};
        draft.setRegionPorts(lifted.bodyRegion, bodyPortList);
        draft.setRegionParams(lifted.bodyRegion, onePortParams(elementType));
        gc_node_ref_t condPort = rt::kInvalidNodeRef;
        if (keep) {
            draft.writeIn(lifted.condRegion);
            condPort                           = draft.addPortIn(lifted.condRegion, elementType);
            const gc_node_ref_t condPortList[] = {condPort};
            draft.setRegionPorts(lifted.condRegion, condPortList);
            draft.setRegionParams(lifted.condRegion, onePortParams(elementType));
        }
        lifted.condRead = condPort;
        draft.writeIn(parent);
        lifted.roundPort = draft.addPortIn(parent, Type::Int64());
        // The element of a round and the round's number are one value for the whole batch: each
        // is read as the batch of one row (`lift`).
        if (lifted.elementVoid) {
            lifted.bodyWrap = bodyPort;
        } else {
            draft.writeIn(lifted.bodyRegion);
            lifted.bodyWrap = helperCall(
                walk,
                ref,
                "one_row_rule",
                "an each",
                std::span<Type *const>(&elementType, 1),
                rowsOfType(elementType),
                std::vector<gc_node_ref_t>{bodyPort});
            if (lifted.bodyWrap == rt::kInvalidNodeRef) {
                return refuse(
                    "an each",
                    st_.stop.why.empty()
                        ? "the element of the round was not written as a batch of one row"
                        : st_.stop.why);
            }
        }
        {
            Type *const intType = Type::Int64();
            draft.writeIn(lifted.bodyRegion);
            lifted.roundWrap = helperCall(
                walk,
                ref,
                "one_row_rule",
                "an each",
                std::span<Type *const>(&intType, 1),
                rowsOfType(intType),
                std::vector<gc_node_ref_t>{lifted.roundPort});
            if (lifted.roundWrap == rt::kInvalidNodeRef) {
                return refuse(
                    "an each",
                    st_.stop.why.empty()
                        ? "the round's number was not written as a batch of one row"
                        : st_.stop.why);
            }
        }
        // The body's and the condition's regions read the ports of the lifted repetition, and the
        // source's EACH node reads its round's value and condition through them.
        portEach_[sourceBodyPort]  = ref;
        portEach_[sourceRoundPort] = ref;
        if (keep) {
            portEach_[sourceCondPort] = ref;
        }
        eachOf_[ref] = lifted;
        return true;
    }

    /// A repetition whose round's result is an array, a struct or a tuple: two repetitions, the
    /// batch's rows outside and the source's rounds inside. The outer repetition walks the batch's
    /// sample array (its elements are the rows; its round's number is the row's index) and its
    /// round's value is the source's own repetition, over the source's space and condition. The
    /// nodes of the source's body and condition are written for one row where they stand
    /// (`rowPlainCopy`), so the round's result is whatever the source's round builds -- an array, a
    /// struct, a value the elementwise lift of a round has no row for.
    bool prepareRowEach(
        ReinterpWalk &walk, gc_node_ref_t ref, LiftedEach &lifted, const rt::GCEachBody &each,
        uint32_t bodyRegion, uint32_t condRegion) {
        const rt::GCGraph &source = walk.source();
        WalkDraft &draft          = walk.draft();
        const auto refuse         = [&](std::string construct, std::string why) {
            walk.stopAt(ref, std::move(construct), "", std::move(why));
            return false;
        };
        // One round of one row is the source's round as it stands: its nodes are constants,
        // operators, calls and ports. A region inside the round -- a branch or a repetition --
        // would be a value of every round and every row at once, not one round's value.
        for (uint32_t r = 1; r < source.regionCount(); ++r) {
            const rt::GCRegion *const region = source.region(r);
            if (region == nullptr) {
                continue;
            }
            const bool inBody = r != bodyRegion && source.isAncestorOf(bodyRegion, r);
            const bool inCond =
                lifted.keep && r != condRegion && source.isAncestorOf(condRegion, r);
            if (inBody || inCond) {
                return refuse(
                    "an each whose round's result is an array, a struct or a tuple and whose round "
                    "holds a "
                    "region of its own",
                    "a round whose result is an array, a struct or a tuple is read row by row as "
                    "the source "
                    "wrote it, and a branch or a repetition inside the round is not one round's "
                    "value");
            }
        }
        for (const uint32_t r : {bodyRegion, condRegion}) {
            if (r == 0) {
                continue;
            }
            for (gc_node_ref_t x = 0; x < source.nodeCount(); ++x) {
                const rt::GCNode *const node = source.node(x);
                if (node == nullptr || x == ref || source.nodeRegion(x) != r) {
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Data || node->kind == rt::GCNodeKind::Oper ||
                    node->kind == rt::GCNodeKind::Func || node->kind == rt::GCNodeKind::Port) {
                    continue;
                }
                return refuse(
                    "an each whose round's result is an array, a struct or a tuple and whose round "
                    "holds "
                    "another kind of node",
                    "a round whose result is an array, a struct or a tuple is read row by row as "
                    "the source "
                    "wrote it: its nodes are constants, operators, calls and ports");
            }
        }
        // A struct or a tuple a node of the round reads from outside it -- the template a fill
        // builds its value from -- is kept as the source wrote it, as the constants of a
        // condition are: a struct is not a value this lift spreads over the rows.
        for (const uint32_t r : {bodyRegion, condRegion}) {
            if (r == 0) {
                continue;
            }
            for (gc_node_ref_t x = 0; x < source.nodeCount(); ++x) {
                if (source.node(x) == nullptr || x == ref || source.nodeRegion(x) != r) {
                    continue;
                }
                for (gc_node_ref_t input : source.normInputsOf(x)) {
                    const rt::GCNode *const in =
                        input < source.nodeCount() ? source.node(input) : nullptr;
                    if (in == nullptr || in->kind != rt::GCNodeKind::Data ||
                        in->dataType() == nullptr || source.nodeRegion(input) == r) {
                        continue;
                    }
                    const TypeCode inputCode = in->dataType()->code();
                    if (inputCode == TypeCode::Struct || inputCode == TypeCode::Tuple) {
                        plainNodes_.insert(input);
                    }
                }
            }
        }
        const rt::GCNode *const eachNode = source.node(ref);
        Type *const eachSourceType       = const_cast<Type *>(eachNode->dataType());
        if (eachSourceType == nullptr) {
            return refuse("an each", "the value of the repetition has no type");
        }
        FunctionType *const sourceSignature = source.funcType();
        if (sourceSignature == nullptr) {
            return refuse("an each", "the batch has no signature to read a row's type from");
        }
        Type *const sampleRowType =
            lifted.sampleIsWith
                ? const_cast<Type *>(sourceSignature->withTypeAt(lifted.sampleParameter))
                : const_cast<Type *>(sourceSignature->normTypeAt(lifted.sampleParameter));
        if (sampleRowType == nullptr) {
            return refuse("an each", "the batch's sample parameter has no row type");
        }
        const uint32_t parent     = lifted.parentRegion;
        const uint32_t copiedBody = walk.liftedRegionOf(bodyRegion);
        const uint32_t copiedCond = lifted.keep ? walk.liftedRegionOf(condRegion) : 0;
        draft.writeIn(parent);
        rt::GCEachBody outerBody{};
        outerBody.join      = rt::EachJoin::Collect;
        outerBody.spaceForm = 0;
        // The outer repetition's rows are the rounds' values themselves, arrays, structs or
        // tuples: its value is one dimension of the source's value, the rows' values as the
        // source's repetition gives them. `stack` of that value, applied where the repetition is
        // lifted, is the flat block the lifted value is.
        const gc_node_ref_t outerEach = draft.addEach(outerBody, ArrayType::create(eachSourceType));
        if (outerEach == rt::kInvalidNodeRef) {
            return refuse("an each", "the repetition of the batch's rows was not written");
        }
        lifted.each            = outerEach;
        lifted.outerBodyRegion = draft.addRegion(rt::GCRegionKind::EachBody, parent, outerEach, 0);
        draft.writeIn(lifted.outerBodyRegion);
        lifted.outerBodyPort             = draft.addPortIn(lifted.outerBodyRegion, sampleRowType);
        const gc_node_ref_t outerPorts[] = {lifted.outerBodyPort};
        draft.setRegionPorts(lifted.outerBodyRegion, outerPorts);
        draft.setRegionParams(lifted.outerBodyRegion, onePortParams(sampleRowType));
        draft.writeIn(parent);
        lifted.outerRoundPort = draft.addPortIn(parent, Type::Int64());
        // The source's own repetition, inside the outer body: its space and its rounds are the
        // source's, and its body and condition are the regions the source's nodes are written
        // into, one row at a time.
        draft.writeIn(lifted.outerBodyRegion);
        const gc_node_ref_t innerEach = draft.addEach(each, eachSourceType);
        if (innerEach == rt::kInvalidNodeRef) {
            return refuse("an each", "the repetition of the source's rounds was not written");
        }
        lifted.innerEach         = innerEach;
        lifted.sourceBodyRegion  = bodyRegion;
        lifted.sourceCondRegion  = condRegion;
        const uint32_t bodyIndex = source.region(bodyRegion)->index;
        lifted.rowBodyRegion     = draft.addRegion(
            rt::GCRegionKind::EachBody,
            lifted.outerBodyRegion,
            innerEach,
            bodyIndex);
        draft.writeIn(lifted.rowBodyRegion);
        lifted.innerBodyPort = draft.addPortIn(lifted.rowBodyRegion, lifted.elementType);
        const gc_node_ref_t rowBodyPorts[] = {lifted.innerBodyPort};
        draft.setRegionPorts(lifted.rowBodyRegion, rowBodyPorts);
        draft.setRegionParams(lifted.rowBodyRegion, onePortParams(lifted.elementType));
        if (lifted.keep) {
            const uint32_t condIndex = source.region(condRegion)->index;
            lifted.rowCondRegion     = draft.addRegion(
                rt::GCRegionKind::EachCond,
                lifted.outerBodyRegion,
                innerEach,
                condIndex);
            draft.writeIn(lifted.rowCondRegion);
            lifted.innerCondPort = draft.addPortIn(lifted.rowCondRegion, lifted.elementType);
            const gc_node_ref_t rowCondPorts[] = {lifted.innerCondPort};
            draft.setRegionPorts(lifted.rowCondRegion, rowCondPorts);
            draft.setRegionParams(lifted.rowCondRegion, onePortParams(lifted.elementType));
        }
        draft.writeIn(lifted.outerBodyRegion);
        lifted.innerRoundPort = draft.addPortIn(lifted.outerBodyRegion, Type::Int64());
        // The source's body and condition are written into the row's regions; the copies the walk
        // made of them before the nodes are written are not used.
        walk.redirectRegion(bodyRegion, lifted.rowBodyRegion);
        if (lifted.keep) {
            walk.redirectRegion(condRegion, lifted.rowCondRegion);
        }
        if (copiedBody != 0) {
            draft.retireRegion(copiedBody);
        }
        if (copiedCond != 0) {
            draft.retireRegion(copiedCond);
        }
        rowEachOf_[bodyRegion] = ref;
        if (lifted.keep) {
            rowEachOf_[condRegion] = ref;
        }
        return true;
    }

    bool liftNode(ReinterpWalk &walk, gc_node_ref_t node, Lift &out, bool &dropped) override {
        // A node of a row-wise repetition's own round: written for one row where the source wrote
        // it, its inputs the row's plain values. Ports are lifted by `liftRegionPort`.
        {
            const rt::GCGraph &source = walk.source();
            const rt::GCNode *const sourceNode =
                node < source.nodeCount() ? source.node(node) : nullptr;
            if (sourceNode != nullptr && sourceNode->kind != rt::GCNodeKind::Port) {
                const auto row = rowEachOf_.find(source.nodeRegion(node));
                if (row != rowEachOf_.end()) {
                    const LiftedEach &lifted  = eachOf_.at(row->second);
                    const gc_node_ref_t plain = rowPlainCopy(walk, node, lifted);
                    if (plain == rt::kInvalidNodeRef) {
                        return false;
                    }
                    out     = Lift{plain, rt::kInvalidNodeRef, true, true};
                    dropped = false;
                    return true;
                }
            }
        }
        const auto each = eachOf_.find(node);
        if (each != eachOf_.end()) {
            const gc_node_ref_t value = liftEach(walk, node, each->second);
            if (value == rt::kInvalidNodeRef) {
                return false;
            }
            out     = Lift{value};
            dropped = false;
            return true;
        }
        if (plainNodes_.count(node) != 0) {
            std::vector<gc_node_ref_t> stack;
            const gc_node_ref_t plain = plainCopy(walk, node, stack);
            if (plain == rt::kInvalidNodeRef) {
                return false;
            }
            out     = Lift{plain, rt::kInvalidNodeRef, true, true};
            dropped = false;
            return true;
        }
        return false;
    }

    bool liftRegionPort(ReinterpWalk &walk, gc_node_ref_t node, Lift &out, bool &dropped) override {
        const auto each = portEach_.find(node);
        if (each == portEach_.end()) {
            return false;
        }
        const LiftedEach &lifted = eachOf_.at(each->second);
        dropped                  = false;
        if (lifted.rowWise) {
            // The round's own round read for one row: the source's element and round number are
            // the inner repetition's, the ports the row's nodes read.
            const uint32_t region = walk.source().nodeRegion(node);
            if (node == lifted.sourceRoundPort) {
                out = Lift{lifted.innerRoundPort, rt::kInvalidNodeRef, true, true};
                return true;
            }
            if (lifted.keep && region == lifted.sourceCondRegion) {
                out = Lift{lifted.innerCondPort, rt::kInvalidNodeRef, true, true};
                return true;
            }
            if (region == lifted.sourceBodyRegion) {
                out = Lift{lifted.innerBodyPort, rt::kInvalidNodeRef, true, true};
                return true;
            }
            return false;
        }
        if (node == lifted.sourceBodyPort) {
            if (lifted.elementVoid) {
                out = Lift{lifted.bodyWrap, rt::kInvalidNodeRef, true, true};
            } else {
                out = Lift{lifted.bodyWrap};
            }
            return true;
        }
        if (node == lifted.sourceRoundPort) {
            out = Lift{lifted.roundWrap};
            return true;
        }
        if (node == lifted.sourceCondPort) {
            out = Lift{lifted.condRead, rt::kInvalidNodeRef, true, true};
            return true;
        }
        return false;
    }

    /// The plain value a row's node reads from `input`: a value that reads the same at every row
    /// as the source wrote it (or as the one row of its batch), and a value that varies with the
    /// row as its row of the batch. Written in `target`, the region of the row's node.
    bool rowValue(
        ReinterpWalk &walk, gc_node_ref_t input, const LiftedEach &lifted, uint32_t target,
        std::vector<gc_node_ref_t> &stack, gc_node_ref_t &out) {
        const rt::GCGraph &source = walk.source();
        if (input >= source.nodeCount() || !walk.hasLift(input)) {
            return false;
        }
        WalkDraft &draft             = walk.draft();
        const rt::GCNode *const node = source.node(input);
        if (node == nullptr || node->dataType() == nullptr) {
            return false;
        }
        const Lift &lift = walk.lifted(input);
        if (lift.unlifted) {
            out = lift.chain;
            return true;
        }
        if (lift.constant || sourceConstantNode(walk, input)) {
            if (node->kind != rt::GCNodeKind::Port) {
                if (std::find(stack.begin(), stack.end(), input) != stack.end()) {
                    return false;
                }
                stack.push_back(input);
                draft.writeIn(target);
                const gc_node_ref_t plain = plainCopy(walk, input, stack);
                stack.pop_back();
                if (plain != rt::kInvalidNodeRef) {
                    out = plain;
                    return true;
                }
            }
            draft.writeIn(target);
            const gc_node_ref_t zero =
                draft.staticValue(toSlot<int64_t>(0), Type::Int64(), true, false);
            const gc_node_ref_t at =
                draft.primitive(const_cast<Type *>(node->dataType()), camel::core::uri::IndexArr);
            if (at == rt::kInvalidNodeRef) {
                return false;
            }
            const gc_node_ref_t arguments[] = {lift.chain, zero};
            draft.setNormInputs(at, arguments);
            out = at;
            return true;
        }
        // A value that varies with the row: its row of the batch. A tuple or a function value has
        // no batch to take a row from: its lift is one value per member, or its lifted self.
        Type *const plain = const_cast<Type *>(node->dataType());
        if (plain->code() == TypeCode::Tuple || plain->code() == TypeCode::Function) {
            return false;
        }
        draft.writeIn(target);
        const gc_node_ref_t at = draft.primitive(plain, camel::core::uri::IndexArr);
        if (at == rt::kInvalidNodeRef) {
            return false;
        }
        const gc_node_ref_t arguments[] = {lift.chain, lifted.outerRoundPort};
        draft.setNormInputs(at, arguments);
        out = at;
        return true;
    }

    /// One node of a row-wise round, written for one row: the source's node as it stands, its
    /// inputs the row's values (`rowValue`). A constant, an operator or a call over plain values
    /// is the same node over the source's types, so a round that answers an array, a struct or a
    /// tuple is whatever the source's round builds.
    gc_node_ref_t rowPlainCopy(ReinterpWalk &walk, gc_node_ref_t ref, const LiftedEach &lifted) {
        const rt::GCGraph &source    = walk.source();
        const rt::GCNode *const node = source.node(ref);
        if (node == nullptr) {
            return rt::kInvalidNodeRef;
        }
        WalkDraft &draft            = walk.draft();
        const uint32_t sourceRegion = source.nodeRegion(ref);
        const uint32_t region =
            sourceRegion == lifted.sourceBodyRegion
                ? lifted.rowBodyRegion
                : (lifted.keep && sourceRegion == lifted.sourceCondRegion ? lifted.rowCondRegion
                                                                          : 0);
        const auto fail = [&](std::string why) {
            walk.stopAt(
                ref,
                "an each whose round's result is an array, a struct or a tuple",
                "",
                std::move(why));
            return rt::kInvalidNodeRef;
        };
        if (region == 0) {
            return fail("the node of the round stands outside the round's own regions");
        }
        Type *const type = const_cast<Type *>(node->dataType());
        draft.writeIn(region);
        if (node->kind == rt::GCNodeKind::Data) {
            const auto value = source.view().constantOf(ref);
            if (!value.has_value()) {
                return fail("the slot of a constant of the round is not readable");
            }
            return draft.staticValue(*value, type, true, true);
        }
        std::vector<gc_node_ref_t> stack;
        std::vector<gc_node_ref_t> norm;
        std::vector<gc_node_ref_t> with;
        for (gc_node_ref_t input : source.normInputsOf(ref)) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            if (!rowValue(walk, input, lifted, region, stack, plain)) {
                return fail(
                    "the round reads a value that has no row in the batch: a tuple or a function "
                    "value, or a value the walk has not lifted");
            }
            norm.push_back(plain);
        }
        for (gc_node_ref_t input : source.withInputsOf(ref)) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            if (!rowValue(walk, input, lifted, region, stack, plain)) {
                return fail(
                    "the round reads a value that has no row in the batch: a tuple or a function "
                    "value, or a value the walk has not lifted");
            }
            with.push_back(plain);
        }
        draft.writeIn(region);
        if (node->kind == rt::GCNodeKind::Oper) {
            const auto *const body = source.nodeBodyAs<rt::GCOperBody>(ref);
            if (body == nullptr) {
                return fail("an operator of the round has no body to write for one row");
            }
            const gc_node_ref_t made = draft.primitive(type, body->uri(), 0, body->signature);
            if (made == rt::kInvalidNodeRef) {
                return fail("an operator of the round was not written for one row");
            }
            if (!norm.empty()) {
                draft.setNormInputs(made, norm);
            }
            if (!with.empty()) {
                draft.setWithInputs(made, with);
            }
            return made;
        }
        if (node->kind == rt::GCNodeKind::Func) {
            const rt::Program *const program = walk.program();
            const rt::GCGraph *const named =
                program != nullptr ? program->calleeOf(program->enclosingTable(source), source, ref)
                                   : nullptr;
            if (named == nullptr) {
                return fail("a call of the round names no callee the program holds");
            }
            return draft.directCall(named->id(), type, norm, with);
        }
        return fail("a node of the round is not a constant, an operator, a call or a port");
    }

    /// The value of a row-wise repetition: the outer repetition over the batch's rows, whose
    /// round's value is the source's own repetition over the rows, its round's value and condition
    /// the row's plain copies; the rows it collected are stacked into one block (`stack`), the
    /// flat rows-of the source's value.
    gc_node_ref_t liftRowEach(ReinterpWalk &walk, gc_node_ref_t ref, const LiftedEach &lifted) {
        const rt::GCGraph &source = walk.source();
        WalkDraft &draft          = walk.draft();
        const auto fail           = [&](std::string why) {
            walk.stopAt(ref, "an each", "", std::move(why));
            return rt::kInvalidNodeRef;
        };
        const std::vector<gc_node_ref_t> norm(
            source.normInputsOf(ref).begin(),
            source.normInputsOf(ref).end());
        const std::vector<gc_node_ref_t> with(
            source.withInputsOf(ref).begin(),
            source.withInputsOf(ref).end());
        if (with.size() < (lifted.keep ? size_t{3} : size_t{2}) || !walk.hasLift(with[0])) {
            return fail("the round's value was not copied for its row");
        }
        std::vector<gc_node_ref_t> stack;
        std::vector<gc_node_ref_t> space;
        for (gc_node_ref_t input : norm) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            draft.writeIn(lifted.parentRegion);
            if (!plainOf(walk, input, plain, stack)) {
                return fail(
                    "the repetition's space was not lifted as one plain value: it is not the "
                    "same for every row of the batch");
            }
            space.push_back(plain);
        }
        gc_node_ref_t roundPlain = walk.lifted(with[0]).chain;
        if (source.nodeRegion(with[0]) != lifted.sourceBodyRegion) {
            std::vector<gc_node_ref_t> rowStack;
            if (!rowValue(walk, with[0], lifted, lifted.rowBodyRegion, rowStack, roundPlain)) {
                return fail("the round's value was not copied for its row");
            }
        }
        gc_node_ref_t condPlain = rt::kInvalidNodeRef;
        if (lifted.keep) {
            if (!walk.hasLift(with[1])) {
                return fail("the round's condition was not copied for its row");
            }
            condPlain = walk.lifted(with[1]).chain;
            if (source.nodeRegion(with[1]) != lifted.sourceCondRegion) {
                std::vector<gc_node_ref_t> rowStack;
                if (!rowValue(walk, with[1], lifted, lifted.rowCondRegion, rowStack, condPlain)) {
                    return fail("the round's condition was not copied for its row");
                }
            }
        }
        draft.writeIn(lifted.outerBodyRegion);
        draft.setNormInputs(lifted.innerEach, space);
        std::vector<gc_node_ref_t> innerWith;
        innerWith.push_back(roundPlain);
        if (lifted.keep) {
            innerWith.push_back(condPlain);
        }
        innerWith.push_back(lifted.innerRoundPort);
        draft.setWithInputs(lifted.innerEach, innerWith);
        draft.setRegionResult(lifted.rowBodyRegion, roundPlain);
        if (lifted.keep) {
            draft.setRegionResult(lifted.rowCondRegion, condPlain);
        }
        const gc_node_ref_t sample = lifted.sampleIsWith
                                         ? walk.liftedWithParameters()[lifted.sampleParameter]
                                         : walk.liftedParameters()[lifted.sampleParameter];
        draft.writeIn(lifted.parentRegion);
        const gc_node_ref_t outerNorm[] = {sample};
        draft.setNormInputs(lifted.each, outerNorm);
        const gc_node_ref_t outerWith[] = {lifted.innerEach, lifted.outerRoundPort};
        draft.setWithInputs(lifted.each, outerWith);
        draft.setRegionResult(lifted.outerBodyRegion, lifted.innerEach);
        // The rows the repetition collected are stacked into one block: `stack` flattens the
        // rows' own arrays into the block's dimensions, so the value is the flat rows-of the
        // source's value (`RowsOf`), and rows of different shapes are an error naming the row.
        Type *const eachType = const_cast<Type *>(source.node(ref)->dataType());
        if (eachType == nullptr) {
            return fail("the value of the repetition has no type");
        }
        const gc_node_ref_t block = helperCall(
            walk,
            ref,
            "stack_rows_rule",
            "an each",
            std::span<Type *const>(&eachType, 1),
            liftedTypeOf(eachType),
            std::vector<gc_node_ref_t>{lifted.each});
        if (block == rt::kInvalidNodeRef) {
            return fail(
                st_.stop.why.empty() ? "the rows of the repetition were not stacked into one "
                                       "block"
                                     : st_.stop.why);
        }
        return block;
    }

    /// The lifted repetition's value: the EACH's `[round, row, ...]` exchanged into `[row,
    /// round, ...]` by `swap_rounds_rows`, the rows being the batch's length.
    gc_node_ref_t liftEach(ReinterpWalk &walk, gc_node_ref_t ref, const LiftedEach &lifted) {
        if (lifted.rowWise) {
            return liftRowEach(walk, ref, lifted);
        }
        const rt::GCGraph &source = walk.source();
        WalkDraft &draft          = walk.draft();
        const auto fail           = [&](std::string why) {
            walk.stopAt(ref, "an each", "", std::move(why));
            return rt::kInvalidNodeRef;
        };
        const std::vector<gc_node_ref_t> norm(
            source.normInputsOf(ref).begin(),
            source.normInputsOf(ref).end());
        const std::vector<gc_node_ref_t> with(
            source.withInputsOf(ref).begin(),
            source.withInputsOf(ref).end());
        std::vector<gc_node_ref_t> stack;
        std::vector<gc_node_ref_t> space;
        draft.writeIn(lifted.parentRegion);
        for (gc_node_ref_t input : norm) {
            gc_node_ref_t plain = rt::kInvalidNodeRef;
            if (!plainOf(walk, input, plain, stack)) {
                return fail(
                    "the repetition's space was not lifted as one plain value: it is not the "
                    "same for every row of the batch");
            }
            space.push_back(plain);
        }
        if (with.size() < (lifted.keep ? size_t{3} : size_t{2}) || !walk.hasLift(with[0])) {
            return fail("the round's value was not lifted");
        }
        const Lift &round = walk.lifted(with[0]);
        if (round.unlifted) {
            return fail(
                "the round's value was kept as the source wrote it, not lifted as a batch of rows");
        }
        gc_node_ref_t condLifted = rt::kInvalidNodeRef;
        if (lifted.keep) {
            if (!walk.hasLift(with[1])) {
                return fail("the round's condition was not lifted");
            }
            const Lift &cond = walk.lifted(with[1]);
            if (!cond.unlifted) {
                return fail(
                    "the round's condition was lifted as a batch, not as one value for the batch");
            }
            condLifted = cond.chain;
        }
        draft.writeIn(lifted.parentRegion);
        std::vector<gc_node_ref_t> withInputs;
        withInputs.push_back(round.chain);
        if (lifted.keep) {
            withInputs.push_back(condLifted);
        }
        withInputs.push_back(lifted.roundPort);
        draft.setNormInputs(lifted.each, space);
        draft.setWithInputs(lifted.each, withInputs);
        draft.setRegionResult(lifted.bodyRegion, round.chain);
        if (lifted.keep) {
            draft.setRegionResult(lifted.condRegion, condLifted);
        }
        // The rows of the batch: the length of the batch's first array parameter, a plain `len`.
        const gc_node_ref_t sample = lifted.sampleIsWith
                                         ? walk.liftedWithParameters()[lifted.sampleParameter]
                                         : walk.liftedParameters()[lifted.sampleParameter];
        const gc_node_ref_t rows   = draft.primitive(Type::Int64(), camel::core::uri::StructLenArr);
        if (rows == rt::kInvalidNodeRef) {
            return fail("the row count of the batch was not written");
        }
        draft.setNormInputs(rows, std::span<const gc_node_ref_t>(&sample, 1));
        Type *const roundType       = lifted.roundType;
        const gc_node_ref_t swapped = helperCall(
            walk,
            ref,
            "swap_rounds_rows_rule",
            "an each",
            std::span<Type *const>(&roundType, 1),
            liftedTypeOf(source.node(ref)->dataType()),
            std::vector<gc_node_ref_t>{lifted.each, rows});
        if (swapped == rt::kInvalidNodeRef) {
            return fail(
                st_.stop.why.empty() ? "the rounds' rows were not exchanged into the rows' rounds"
                                     : st_.stop.why);
        }
        return swapped;
    }

  private:
    /// The graph a rule's right side calls (`rulesets.vmap::vmap_mul<float>`), for the batched
    /// graph to name as its callee. The rule instance holds a program of its own, with that graph
    /// in it; adopting the program into this build's program makes the graph one this program
    /// holds, so the function value the batched graph carries names a graph the batched graph
    /// records as a static reference (its program's table resolves the id). Without the adoption
    /// the value points at a graph no program of the batched graph's program holds, its static
    /// reference is left empty, and a transpose of the batched graph cannot read the callee's
    /// code (`staticFunctionGraphOf`: `not-a-static-reference`; nested-transforms 2.5: a call's
    /// callee is its static code).
    rt::GCGraph *ruleCalleeOf(
        const camel::compile::gir::GenericRuleInstance &instance, const std::string &name,
        std::string &why) {
        auto *callee = calleeGraphOf(instance, name, why);
        if (callee != nullptr && instance.program != nullptr) {
            st_.group.adopt(*instance.program);
        }
        return callee;
    }

    /// A node the family answered for: the rule's right side names the function that does the
    /// batched work, and the transform calls it with the batches of this node's operands. The
    /// caller has already asked (and counted the ask); what is left is the instance, at the
    /// primitive's element type -- the type a rule of this family is generic in.
    gc_node_ref_t batchThroughRule(
        ReinterpWalk &walk, gc_node_ref_t ref, const std::string &uri,
        const camel::core::RuleMatch &match) {
        const rt::GCGraph *function = &walk.source();
        WalkDraft &draft            = walk.draft();
        WalkStop &refused           = st_.stop;
        const auto &context         = st_.context;
        auto &usedElements          = this->usedElements;

        // The instance is made at the element type the primitive works on, because that is the
        // type the rule is generic in -- read from an operand, not from the node, whose type is
        // what the primitive answers.
        Type *operandType = firstOperandTypeOf(function->view(), ref);
        Type *elementType = ruleElementTypeOf(
            operandType != nullptr ? operandType
                                   : const_cast<Type *>(function->view().typeOf(ref)));
        // What the instance was made at, in the reading: a rule is generic in its operands'
        // element, so this is the one fact a wrong reading of the element would show.
        const std::string element = elementType != nullptr ? elementType->toString() : "-";
        bool seenElement          = false;
        for (const std::string &known : usedElements) {
            seenElement = seenElement || known == element;
        }
        if (!seenElement) {
            usedElements.push_back(element);
        }
        const uint64_t ruleId = ruleIdOf(*context, match.rule.name);
        if (ruleId == 0) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = "the rule is named in the index but not registered";
            return rt::kInvalidNodeRef;
        }
        const size_t at = camel::compile::gir::genericRuleInstance(
            *context,
            st_.program(),
            ruleId,
            std::vector<Type *>{elementType},
            {});
        const auto *entry = camel::compile::gir::genericRuleEntry(*context, ruleId);
        const camel::compile::gir::GenericRuleInstance *found =
            camel::compile::gir::genericRuleInstanceAt(*context, st_.program(), ruleId, at);
        if (entry == nullptr || found == nullptr || !found->made) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = found != nullptr && !found->why.empty()
                                 ? found->why
                                 : "no instance of the rule at this type";
            return rt::kInvalidNodeRef;
        }
        std::string calleeWhy;
        auto *callee = ruleCalleeOf(*found, match.rule.rhsCallee, calleeWhy);
        if (callee == nullptr || found->program == nullptr) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = calleeWhy;
            return rt::kInvalidNodeRef;
        }
        const auto *closureType = camel::core::type::TupleType::create(std::vector<Type *>{});
        auto *functionValue     = ::Function::create(
            callee,
            closureType,
            mm::autoSpace(),
            camel::runtime::holderTableOf(*found->program, callee));
        if (functionValue == nullptr) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = "the rule's function is not a graph a value can name";
            return rt::kInvalidNodeRef;
        }
        const gc_node_ref_t named = draft.staticValue(
            toSlot<::Function *>(functionValue),
            const_cast<FunctionType *>(callee->funcType()),
            false);
        // The arguments are the node's ports in port order: the normal ones, then the context
        // (`with`) ones -- `dataPortsOf` is that one list and `portRoleOf` says where the role
        // changes (camel/runtime/draft.h), and an operator that writes `withAfterNorm` declares
        // its parameters in the same order (`OpDef::params`: `reshape` is `t` then `shape`,
        // `unsqueeze` is `t` then `axis`). A `with` argument is a rule's argument too, just not
        // one read by name: the target shape of a `reshape` and the axis of an `unsqueeze` are
        // values the batched body has to be given, and a rule's right side is a function whose
        // ports follow the same order as the primitive's. They are lifted like any operand -- a
        // constant becomes the batch of one row -- so the callee receives a batch for every
        // port, exactly as it does for the normal ones.
        std::vector<gc_node_ref_t> arguments;
        for (gc_node_ref_t input : function->normInputsOf(ref)) {
            if (input >= function->nodeCount() || !walk.hasLift(input)) {
                refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
                refused.uri    = uri;
                refused.why    = "an operand was not lifted";
                return rt::kInvalidNodeRef;
            }
            arguments.push_back(walk.lifted(input).chain);
        }
        for (gc_node_ref_t input : function->withInputsOf(ref)) {
            if (input >= function->nodeCount() || !walk.hasLift(input)) {
                refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
                refused.uri    = uri;
                refused.why    = "a `with` argument was not lifted";
                return rt::kInvalidNodeRef;
            }
            arguments.push_back(walk.lifted(input).chain);
        }
        Type *resultType = liftedTypeOf(function->node(ref)->dataType());
        return draft.call(resultType, arguments, std::span<const gc_node_ref_t>(&named, 1));
    }

    /// A rule of this family reached by its head and arity rather than by a node of the body: the
    /// same instantiation `batchThroughRule` makes (`genericRuleInstance`, the entry's program and
    /// callee), with the arguments given instead of read from a node's ports -- a branch is not a
    /// call and has no operands to be a call's arguments.
    gc_node_ref_t batchChoiceRule(
        ReinterpWalk &walk, gc_node_ref_t ref, const camel::core::RuleMatch &match,
        const std::vector<gc_node_ref_t> &arguments, Type *elementType, Type *resultType) {
        const rt::GCGraph *function = &walk.source();
        WalkDraft &draft            = walk.draft();
        WalkStop &refused           = st_.stop;
        const auto &context         = st_.context;
        const std::string uri("select_choice");
        // The rule is generic in the element of the arrays it chooses between: the arguments past
        // the mask are those arrays, and `elementType` is the element the rule is instantiated at
        // -- the element of what the branch yields, or the element of the member chosen.
        const uint64_t ruleId = ruleIdOf(*context, match.rule.name);
        if (ruleId == 0) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = "the rule is named in the index but not registered";
            return rt::kInvalidNodeRef;
        }
        const size_t at = camel::compile::gir::genericRuleInstance(
            *context,
            st_.program(),
            ruleId,
            std::vector<Type *>{elementType},
            {});
        const auto *entry = camel::compile::gir::genericRuleEntry(*context, ruleId);
        const camel::compile::gir::GenericRuleInstance *found =
            camel::compile::gir::genericRuleInstanceAt(*context, st_.program(), ruleId, at);
        if (entry == nullptr || found == nullptr || !found->made) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = found != nullptr && !found->why.empty()
                                 ? found->why
                                 : "no instance of the rule at this type";
            return rt::kInvalidNodeRef;
        }
        std::string calleeWhy;
        auto *callee = ruleCalleeOf(*found, match.rule.rhsCallee, calleeWhy);
        if (callee == nullptr || found->program == nullptr) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = calleeWhy;
            return rt::kInvalidNodeRef;
        }
        const auto *closureType = camel::core::type::TupleType::create(std::vector<Type *>{});
        auto *functionValue     = ::Function::create(
            callee,
            closureType,
            mm::autoSpace(),
            camel::runtime::holderTableOf(*found->program, callee));
        if (functionValue == nullptr) {
            refused.origin = static_cast<camel::source::origin_id_t>(function->nodeOrigin(ref));
            refused.uri    = uri;
            refused.why    = "the rule's function is not a graph a value can name";
            return rt::kInvalidNodeRef;
        }
        const gc_node_ref_t named = draft.staticValue(
            toSlot<::Function *>(functionValue),
            const_cast<FunctionType *>(callee->funcType()),
            false);
        return draft.call(resultType, arguments, std::span<const gc_node_ref_t>(&named, 1));
    }

    WalkState &st_;
};

} // namespace

// The reading of the ruleset's answers lives with the member that stopped; see `readStop`.

static VmapGraph buildVmapGraphInProgram(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    camel::runtime::GCGraph *function, const ::Tuple *captured, std::ostream &os,
    const camel::core::RuleFamily &family, FunctionType *signature) {
    if (program == nullptr || function == nullptr) {
        return VmapGraph{};
    }
    if (signature == nullptr) {
        os << "REINTERP vmap function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Signature) << '\n';
        noteRefusal(RefusalReading("vmap", function->name(), RefusalCause::Signature));
        return VmapGraph{};
    }
    // A construct this transform has no reading for is refused at the construct, by name, before
    // the walk: `each arrived`, a `->first` read and a stream (`named_refusals.h`). The stream is
    // asked before the loops so a stream-delivering loop is named as the stream it delivers.
    if (const auto named =
            firstNamedRefusal(*function, program, &context->factsStore(), StreamQuestion::Any);
        named.has_value()) {
        VmapGraph built;
        built.stop = *named;
        return built;
    }
    // The loops of the body are judged and each one that can run as a repetition is written as an
    // EACH before the walk copies anything (`loop_to_each.h`): the loop, the state it carried, the
    // append that grew it and the branch that kept a round have no lifted node. The walk then
    // lifts the repetition, the space it walks, the round's value and its condition by its own
    // rules (`docs/design/transforms/library.cn.md` §4). A loop that cannot run as a repetition is
    // refused here, by name, for the condition of the repetition that failed.
    LoopToEach rewritten = loopToEachOf(context, program, *function);
    if (rewritten.refusedLoop != rt::kInvalidNodeRef) {
        os << "REINTERP vmap function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Loop)
           << " construct=" << rewritten.construct << '\n';
        noteRefusal(RefusalReading("vmap", function->name(), RefusalCause::Loop)
                        .atConstruct(rewritten.construct));
        VmapGraph built;
        built.stop.origin =
            static_cast<camel::source::origin_id_t>(function->nodeOrigin(rewritten.refusedLoop));
        built.stop.construct = rewritten.construct;
        built.stop.why       = rewritten.why;
        return built;
    }
    if (rewritten.graph == nullptr || rewritten.program.get() == nullptr) {
        return VmapGraph{};
    }
    camel::runtime::GraphDraftGroup group(context, rewritten.program.get());
    const GraphId member = group.reserve(
        "vmap_of_" + std::string(function->name()),
        "vmap_of_" + std::string(function->name()),
        function->nameComesFromSource());
    WalkState state{context, group, os, {}, {}, {}, {}, family};
    VmapHost host(state);
    ReinterpWalk
        walk(state, host, *rewritten.graph, member, signature, captured, rewritten.program.get());
    const auto asGraph = [&]() {
        VmapGraph built;
        built.stop.origin      = state.stop.origin;
        built.stop.uri         = state.stop.uri;
        built.stop.why         = state.stop.why;
        built.stop.construct   = state.stop.construct;
        built.asked            = state.stop.asked;
        built.found            = state.stop.found;
        return built;
    };
    if (!walk.run()) {
        return asGraph();
    }
    group.encode();
    const auto *made = group.encoded(member);
    VmapGraph built  = asGraph();
    built.program    = camel::runtime::ProgramHold(*context, group.program());
    built.graph      = const_cast<rt::GCGraph *>(made);
    built.rules      = std::move(host.usedRules);
    return built;
}

VmapGraph buildVmapGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    const ::Tuple *captured, std::ostream &os, const camel::core::RuleFamily &family,
    FunctionType *answerSignature) {
    // Which batch signature the value has. The two readers of "this function is a lift" each answer
    // what it can see. A value's type carries the `Jvp` label only when the lift was made from a
    // closed signature, and `vmapSignature` reads that label. A lift of a declaration is built from
    // the declaration's open signature (`Builder::openSignature_`), and an open signature cannot
    // carry a type function application (`FunctionType::withNominalApplication` guards `!open_`;
    // `liftSignature` returns the bare lifted type for it), so no label can name this lift; the
    // record the lift wrote where it made the graph (`liftedSourceOf`, `GCGraph::lineage`) is the
    // fact a kernel handed the graph reads instead. An ordinary function of the same plain shape
    // has no record and keeps the refusal by name.
    FunctionType *signature = nullptr;
    if (function != nullptr && function->graph() != nullptr && context != nullptr) {
        FunctionType *const graphType = function->graph()->funcType();
        signature                     = vmapSignature(graphType);
        if (signature == nullptr && graphType != nullptr &&
            liftedSourceOf(*function, *context).code != nullptr) {
            signature = vmapMemberSignature(graphType);
        }
        // A call the walk wrote (`transforms:vmap` on a function value the body computes, whose
        // type the public `vmap` signature does not batch -- it refuses a `with` parameter and
        // takes one ordinary parameter): the type the call was answered with is the lifted
        // signature of the value's type, the one a callee lifted by its code takes. Nothing of
        // the source's type names that batch, and the call being the source's own lifted body
        // says it. A call the resolver typed never reaches this: `vmapSignature` answers it.
        if (signature == nullptr && answerSignature != nullptr && graphType != nullptr &&
            answerSignature->equals(vmapMemberSignature(graphType))) {
            signature = answerSignature;
        }
    }
    // The built graph's direct calls name graphs of the program the source value lives in: the
    // group that builds it is made over that program, not over a closure copy of the value's
    // graphs, so every direct call keeps its target in the program the value is run with. A
    // closure copy holds only the graphs the value reaches and leaves the call target out, and
    // the node VM refuses a direct call whose graph the program does not hold.
    return buildVmapGraphInProgram(
        context,
        function != nullptr && function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                  *function->graph(),
                  function->envTable())
            : nullptr,
        function != nullptr ? function->graph() : nullptr,
        captured,
        os,
        family,
        signature);
}

} // namespace camel::transforms
