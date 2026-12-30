// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "vmap.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "jvp.h"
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
// naming the draft's type in a signature would be one more transaction-external reference to it,
// and the ledger of direct connections to the graph store only lets those numbers fall
// (test/cases/runtime/graph_draft_ledger). The draft is written the same either way.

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
            std::vector<gc_node_ref_t> arguments;
            arguments.push_back(chosen.chain);
            for (const auto &entry : armRegions) {
                arguments.push_back(walk.lifted(source.region(entry.second)->result).chain);
            }
            const gc_node_ref_t made =
                batchChoiceRule(walk, ref, match, arguments, armRegions.size());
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
        const std::vector<gc_node_ref_t> &arguments, size_t armCount) {
        (void)armCount;
        const rt::GCGraph *function = &walk.source();
        WalkDraft &draft            = walk.draft();
        WalkStop &refused           = st_.stop;
        const auto &context         = st_.context;
        const std::string uri("select_choice");
        // The rule is generic in the element of the arrays it chooses between: the arms are those
        // arrays, and their lifted values are the arguments past the mask, so the type the rule is
        // instantiated at is the element of what the branch yields.
        Type *elementType = ruleElementTypeOf(const_cast<Type *>(function->view().typeOf(ref)));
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
        Type *resultType = liftedTypeOf(function->node(ref)->dataType());
        return draft.call(resultType, arguments, std::span<const gc_node_ref_t>(&named, 1));
    }

    WalkState &st_;
};

/// What a loop's round count is computed from, as far as a batch can tell.
enum class LoopCount {
    /// The condition reads neither the example nor a value the loop carries: every row runs the
    /// same
    /// number of rounds.
    Constant,
    /// The condition reads the value the batch is spread over: each row would run its own number of
    /// rounds.
    TheExample,
    /// The condition reads a value a round carries. Whether every row's state keeps the count equal
    /// is not something a reading of the body settles.
    TheCarried,
};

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

/// The first loop of the body, in the order the walk meets the body's nodes; absent when the body
/// has no loop.
std::optional<gc_node_ref_t> loopOf(const rt::GCGraph &function) {
    for (const gc_node_ref_t ref : dependencyOrderOf(function)) {
        const rt::GCNode *node = function.node(ref);
        if (node != nullptr && node->kind == rt::GCNodeKind::Loop) {
            return ref;
        }
    }
    return std::nullopt;
}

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
    // A loop is not batched here, and the refusal is written before the walk so that it names
    // the loop. The walk copies node by node and the value a round carries is a port of the loop's
    // own regions, so it reaches those ports before the `LOOP` node that owns them (the node takes
    // the body's result): a refusal written where the walk stops names a port of the loop, which is
    // true of the walk and says nothing about the program. What the condition of the loop is
    // computed from is the fact that decides how far a batched loop has to go -- the same number of
    // rounds at every row, or the slowest row with the finished rows masked out (the decision of
    // recorded in `docs/design/transforms/README.cn.md`) -- and neither shape is
    // built yet. The three sentences below say which shape this loop would need and that it is not
    // built; they are a reading of the tier as it stands, not a statement that the design forbids
    // the loop.
    // A construct this transform has no reading for is refused at the construct, by name, before
    // the walk: `each arrived`, a `->first` read and a stream (`named_refusals.h`). The stream is
    // asked before the loop refusal below so a stream-delivering loop is named as the stream it
    // delivers; a loop that is not a stream is still refused by the loop sentences below.
    if (const auto named =
            firstNamedRefusal(*function, program, &context->factsStore(), StreamQuestion::Any);
        named.has_value()) {
        VmapGraph built;
        built.stop = *named;
        return built;
    }
    if (const std::optional<gc_node_ref_t> loop = loopOf(*function); loop.has_value()) {
        std::string construct;
        std::string why;
        switch (loopCountSourceOf(*function, *loop)) {
        case LoopCount::TheExample:
            construct = "a loop whose round count depends on the example";
            why       = "the loop's condition reads a value the batch is spread over, so the rows "
                        "do not all run the same number of rounds: batching this one needs the "
                        "masked loop (run to the slowest row, the rows that finished keep their "
                        "state), and that is not built yet";
            break;
        case LoopCount::TheCarried:
            construct = "a loop whose round count is computed from the values it carries";
            why       = "the loop's condition reads a value a round carries, so whether every row "
                        "runs the same number of rounds cannot be read off the body alone: the "
                        "batched form of a loop that carries a batch is not built yet";
            break;
        case LoopCount::Constant:
            construct = "a loop";
            why = "the loop runs the same number of rounds at every row, so batching it needs "
                  "no mask: the tier has no batched loop at all yet, and the values a round "
                  "carries would have to be batched while the loop stays";
            break;
        }
        os << "REINTERP vmap function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Loop) << " construct=" << construct
           << '\n';
        noteRefusal(
            RefusalReading("vmap", function->name(), RefusalCause::Loop).atConstruct(construct));
        VmapGraph built;
        built.stop.origin    = static_cast<camel::source::origin_id_t>(function->nodeOrigin(*loop));
        built.stop.construct = construct;
        built.stop.why       = why;
        return built;
    }
    camel::runtime::GraphDraftGroup group(context, program);
    const GraphId member = group.reserve(
        "vmap_of_" + std::string(function->name()),
        "vmap_of_" + std::string(function->name()),
        function->nameComesFromSource());
    WalkState state{context, group, os, {}, {}, {}, {}, family};
    VmapHost host(state);
    ReinterpWalk walk(state, host, *function, member, signature, captured);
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
            ? context->programOfRuntimeGraphForFacts(*function->graph(), function->envTable())
            : nullptr,
        function != nullptr ? function->graph() : nullptr,
        captured,
        os,
        family,
        signature);
}

} // namespace camel::transforms
