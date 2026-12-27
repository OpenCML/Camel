// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Call selection for compile-time evaluation, read from the checker's records.
 */

#include "const_eval_call.h"

#include "camel/compile/template.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "const_eval.h"

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>

namespace camel::compile::const_eval {

using namespace camel::core::data;
using namespace camel::core::type;

namespace {

[[noreturn]] void refuse(std::string call, std::string why) {
    throw EvalFailure{EvalProblem::Construct, std::move(call), std::move(why)};
}

/// The constants a selected body reads from its own and its enclosing bodies. They are the
/// selection's own facts, not the caller's names, so they are asked before the caller's view.
class ConstasView final : public ConstEvalView {
  public:
    ConstasView(
        std::shared_ptr<const ConstEvalView> outer,
        const std::map<std::string, data_ptr_t> &constas,
        const std::map<std::string, data_ptr_t> &enclosing)
        : outer_(std::move(outer)), constas_(constas), enclosing_(enclosing) {}

    data_ptr_t valueNamed(const std::string &name) const override {
        if (const auto at = constas_.find(name); at != constas_.end() && at->second != nullptr) {
            return at->second;
        }
        if (const auto at = enclosing_.find(name);
            at != enclosing_.end() && at->second != nullptr) {
            return at->second;
        }
        return outer_ != nullptr ? outer_->valueNamed(name) : nullptr;
    }

    data_ptr_t valueOf(const GCT::node_ptr_t &node) const override {
        return outer_ != nullptr ? outer_->valueOf(node) : nullptr;
    }

    const GCT::TypedTree::TypedNode *recordOf(const GCT::node_ptr_t &node) const override {
        return outer_ != nullptr ? outer_->recordOf(node) : nullptr;
    }

  private:
    std::shared_ptr<const ConstEvalView> outer_;
    const std::map<std::string, data_ptr_t> &constas_;
    const std::map<std::string, data_ptr_t> &enclosing_;
};

/// A declared effect keeps a call out of compile-time evaluation: a `var` parameter or a
/// resource use is an effect the build does not run. A declaration that says nothing is folded;
/// the walk refuses the effectful constructs it meets.
void checkPurity(const FunctionType &signature, const std::string &name) {
    const size_t withCount = signature.withTypesCount();
    for (size_t i = 0; i < withCount; ++i) {
        if (signature.withIsVarAt(i)) {
            throw EvalFailure{
                EvalProblem::Effects,
                name,
                "its 'with' parameter '" + std::string(signature.argNameAt(i)) + "' is a 'var'"};
        }
    }
    for (size_t i = 0; i < signature.normTypesCount(); ++i) {
        if (signature.normIsVarAt(i)) {
            throw EvalFailure{
                EvalProblem::Effects,
                name,
                "its parameter '" + std::string(signature.argNameAt(withCount + i)) +
                    "' is a 'var'"};
        }
    }
    const auto &resources = signature.resources();
    if (resources.mode == camel::core::sem::ResourceSignature::Mode::Concrete &&
        !resources.pure()) {
        std::vector<std::string_view> names;
        names.reserve(signature.argNamesCount());
        for (size_t i = 0; i < signature.argNamesCount(); ++i) {
            names.push_back(signature.argNameAt(i));
        }
        camel::core::sem::SignatureText text;
        text.argNames = names;
        throw EvalFailure{
            EvalProblem::Effects,
            name,
            "it declares effects: " + camel::core::sem::toString(resources, text)};
    }
}

std::string callName(const GCT::node_ptr_t &callee) {
    if (callee == nullptr) {
        return {};
    }
    if (callee->type() == GCT::NodeKind::DREF) {
        return camel::compile::const_eval::plainName(callee->name());
    }
    if (callee->type() == GCT::NodeKind::TAPP && callee->size() > 0) {
        return callName(callee->at(0));
    }
    return {};
}

/// The value the call gives at run time has the call's declared result type: an array body value
/// enters that type, and every other value is converted to it. A value that does not fit is not
/// this call's result.
data_ptr_t convertResult(data_ptr_t value, Type *declaredResult, const std::string &name) {
    if (value == nullptr) {
        refuse(name, "its body produces no value");
    }
    if (declaredResult == nullptr || value->type() == nullptr ||
        declaredResult->equals(value->type())) {
        return value;
    }
    const auto *declaredArray = camel::core::type::asArrayType(declaredResult);
    const auto *dataArray     = camel::core::type::asArrayType(value->type());
    if (declaredArray != nullptr && dataArray != nullptr) {
        if (declaredArray->anyRank()) {
            if (!declaredResult->assignableFrom(value->type())) {
                refuse(
                    name,
                    "its value of type '" + value->type()->toString() +
                        "' does not fit the declared result type '" + declaredResult->toString() +
                        "'");
            }
            return value;
        }
        const auto arrayData = std::dynamic_pointer_cast<ArrayData>(value);
        if (arrayData == nullptr) {
            refuse(name, "its value is not a resolved array");
        }
        bool shapeFits        = true;
        int64_t expectedNumel = 1;
        for (const ExtentForm &extent : declaredArray->extents()) {
            expectedNumel *= extent.constant();
        }
        if (dataArray->anyRank()) {
            shapeFits = dataArray->rank() == declaredArray->rank() &&
                        static_cast<int64_t>(arrayData->raw().size()) == expectedNumel;
        } else {
            shapeFits = dataArray->rank() == declaredArray->rank();
            for (size_t i = 0; shapeFits && i < declaredArray->extents().size(); ++i) {
                const ExtentForm &declaredExtent = declaredArray->extents()[i];
                const ExtentForm &dataExtent     = dataArray->extents()[i];
                if (declaredExtent.isConstant()) {
                    shapeFits = dataExtent.isConstant() &&
                                dataExtent.constant() == declaredExtent.constant();
                }
            }
        }
        if (shapeFits && declaredResult->assignableFrom(value->type())) {
            // An open declared extent takes the value's own extent. Converting to the open form
            // would erase the shape a compile-time fold reads, so the fitting value keeps its
            // concrete type; a value that only fits after an element conversion goes below.
            return value;
        }
        data_ptr_t converted = shapeFits ? convertDataTo(value, declaredResult) : nullptr;
        if (converted == nullptr || converted->type() == nullptr ||
            !converted->type()->equals(declaredResult)) {
            refuse(
                name,
                "its value of type '" + value->type()->toString() +
                    "' does not fit the declared result type '" + declaredResult->toString() + "'");
        }
        return converted;
    }
    if (data_ptr_t converted = convertDataTo(value, declaredResult);
        converted != nullptr && converted->type() != nullptr &&
        converted->type()->equals(declaredResult)) {
        return converted;
    }
    if (declaredResult->assignableFrom(value->type())) {
        return value;
    }
    refuse(
        name,
        "its value of type '" + value->type()->toString() +
            "' does not fit the declared result type '" + declaredResult->toString() + "'");
}

/// The type bindings a call's checked body is evaluated with, from the record of the round the
/// evaluation stands in. A generic call inside a static expansion is checked once per round on
/// the same node, so its record keeps the last round's `bindings` beside each round's own answer
/// by its round path. A round the record names is read from there; a record that names the round
/// and carries no answer for it is a gap in the checker's records, not a reason to run another
/// round's copy. Outside every round the site's own `bindings` stand.
const type_bindings_t &bindingsOfRound(
    const GCT::TypedTree::ResolutionRecord &resolution,
    const GCT::TypedTree::TypeOfRoundPath &round, const type_bindings_t &vars,
    const std::string &name) {
    if (resolution.bindings.empty()) {
        return vars;
    }
    if (resolution.roundBindings.empty() || round.empty()) {
        // The site was checked outside any round, or the evaluation stands outside the rounds
        // the record names: the record's own binding list is the answer.
        return resolution.bindings;
    }
    if (const auto exact = resolution.roundBindings.find(round);
        exact != resolution.roundBindings.end()) {
        return exact->second;
    }
    for (const auto &[path, bindings] : resolution.roundBindings) {
        if (path.size() != round.size()) {
            continue;
        }
        bool same = true;
        for (size_t i = 0; i < path.size() && same; ++i) {
            same = path[i].matches(round[i]);
        }
        if (same) {
            return bindings;
        }
    }
    throw std::logic_error(
        "const_eval: the selection record of '" + name +
        "' carries no type bindings for the round being evaluated");
}

/// The checked copy of a call's body for the type bindings the call runs with. A `static loop`
/// walks its body once per round on the same node, so the record keeps every round's copy by
/// the bindings it was made for; the record's `checkedBody` is the last round's copy. A call
/// whose record has one copy only (every site outside a loop) answers from `checkedBody`.
const GCT::Node *checkedBodyFor(
    const GCT::TypedTree::ResolutionRecord &resolution, const type_bindings_t &bindings) {
    if (resolution.instanceCopies.empty() || bindings.empty()) {
        return resolution.checkedBody;
    }
    for (const auto &copy : resolution.instanceCopies) {
        if (copy.body == nullptr || copy.bindings.size() != bindings.size()) {
            continue;
        }
        bool same = true;
        for (size_t i = 0; i < bindings.size() && same; ++i) {
            same = copy.bindings[i].first == bindings[i].first &&
                   typeEquals(copy.bindings[i].second, bindings[i].second);
        }
        if (same) {
            return copy.body;
        }
    }
    return resolution.checkedBody;
}

/// A prelude `map` whose closure and the shape it maps are known applies the closure here: each
/// round gives one element, and the array is the value with the shape of the rounds. The body of
/// `map` returns a comprehension, which is not a value the evaluation hands back, so the body is
/// not run for this call.
data_ptr_t evaluateKnownMapClosure(
    const GCT::TypedTree::SelectedDecl &selected,
    const GCT::TypedTree::ResolutionRecord &resolution,
    const camel::core::type::type_bindings_t &boundVars, const std::vector<data_ptr_t> &arguments,
    const std::vector<data_ptr_t> &withArguments, const ConstEvalRuntime &runtime) {
    if (runtime.context == nullptr || runtime.context->preludeModule() == nullptr) {
        return nullptr;
    }
    // The declaration's own identity says it is the prelude's `map` wherever the evaluation
    // stands: a call in a declaration built inside the prelude has no caller row to ask.
    const auto *declaring =
        static_cast<const camel::compile::Template *>(resolution.selectedTemplate);
    if (declaring == nullptr || declaring->name != "map" ||
        declaring->module != runtime.context->preludeModule().get()) {
        return nullptr;
    }
    const FunctionType *signature = selected.signature;
    if (signature == nullptr || !signature->hasExitType() || signature->exitType() == nullptr ||
        signature->exitType()->code() != TypeCode::Array || signature->withTypesCount() != 1 ||
        signature->normTypesCount() != 1 || withArguments.size() != 1 || arguments.size() != 1) {
        return nullptr;
    }
    const auto closure = std::dynamic_pointer_cast<ClosureData>(withArguments[0]);
    Type *receiverType = signature->normTypeAt(0);
    if (closure == nullptr || receiverType == nullptr ||
        (receiverType->code() != TypeCode::Array && receiverType->code() != TypeCode::Struct)) {
        return nullptr;
    }
    const data_ptr_t receiver   = arguments[0];
    Type *exitType              = substituteTypeVars(signature->exitType(), boundVars);
    const ArrayType *resultType = exitType != nullptr ? asArrayType(exitType) : nullptr;
    Type *elementType           = resultType != nullptr ? resultType->elemType() : nullptr;
    if (receiver == nullptr || resultType == nullptr || elementType == nullptr ||
        elementType->code() == TypeCode::TypeVar) {
        throw EvalFailure{
            EvalProblem::Construct,
            "map",
            "its array of values has no concrete element type"};
    }
    ArrayDataFactory factory;
    factory.setElemType(elementType);
    const auto addMapped = [&](const data_ptr_t &mapped) {
        if (mapped == nullptr || mapped->type() == nullptr) {
            throw EvalFailure{
                EvalProblem::Construct,
                "map",
                "its closure gives no value for an element"};
        }
        if (elementType->equals(mapped->type())) {
            factory.add(mapped);
            return;
        }
        data_ptr_t converted = convertDataTo(mapped, elementType);
        if (converted == nullptr || converted->type() == nullptr ||
            !elementType->equals(converted->type())) {
            throw EvalFailure{
                EvalProblem::TypeNotConcrete,
                "map",
                "its closure gives '" + mapped->type()->toString() + "' for an element of '" +
                    elementType->toString() + "'"};
        }
        factory.add(converted);
    };
    if (receiverType->code() == TypeCode::Array) {
        const auto array = std::dynamic_pointer_cast<ArrayData>(receiver);
        const ArrayType *arrayType =
            array != nullptr && array->type() != nullptr ? asArrayType(array->type()) : nullptr;
        if (array == nullptr || !array->resolved() || array->isRankZero() || arrayType == nullptr ||
            arrayType->anyRank() || arrayType->rank() != 1) {
            throw EvalFailure{
                EvalProblem::ArgumentNotConstant,
                "map",
                "its array must be a resolved one-dimensional value"};
        }
        for (const data_ptr_t &element : array->raw()) {
            addMapped(ConstantEvaluator::runClosure(closure, {element}));
        }
        // The built value states its one dimension: the length of the receiver it mapped, not
        // the open extent the declaration writes. A constant array is a value with a shape.
        const int64_t lengths[1] = {static_cast<int64_t>(array->raw().size())};
        factory.setExtents(lengths);
        return factory.build();
    }
    const auto range = std::dynamic_pointer_cast<StructData>(receiver);
    const StructType *rangeType =
        range != nullptr && range->type() != nullptr && range->type()->code() == TypeCode::Struct
            ? tt::as_ptr<StructType>(range->type())
            : nullptr;
    if (range == nullptr || !range->resolved() || rangeType == nullptr || rangeType->size() != 3) {
        throw EvalFailure{
            EvalProblem::ArgumentNotConstant,
            "map",
            "its receiver must be a resolved range value"};
    }
    int64_t ends[3] = {0, 0, 0};
    for (size_t i = 0; i < 3; ++i) {
        const data_ptr_t field = range->get(std::string(rangeType->fieldName(i)));
        const std::optional<literal::Value> literal = literalOf(field);
        const std::optional<int64_t> integer =
            literal.has_value() ? literal->asInt64() : std::nullopt;
        if (!integer.has_value()) {
            throw EvalFailure{
                EvalProblem::ArgumentNotConstant,
                "map",
                "its range must have integer ends and step"};
        }
        ends[i] = *integer;
    }
    const int64_t start = ends[0];
    const int64_t stop  = ends[1];
    const int64_t step  = ends[2];
    if (step == 0) {
        throw EvalFailure{EvalProblem::Construct, "map", "its range has a step of 0"};
    }
    uint64_t stride = 0;
    uint64_t span   = 0;
    if (step > 0) {
        if (stop > start) {
            span   = static_cast<uint64_t>(stop) - static_cast<uint64_t>(start);
            stride = static_cast<uint64_t>(step);
        }
    } else if (start > stop) {
        span   = static_cast<uint64_t>(start) - static_cast<uint64_t>(stop);
        stride = static_cast<uint64_t>(-(step + 1)) + 1;
    }
    size_t count = 0;
    if (span > 0) {
        const uint64_t add = stride - 1;
        if (span > std::numeric_limits<uint64_t>::max() - add) {
            throw EvalFailure{EvalProblem::Construct, "map", "its range names too many elements"};
        }
        const uint64_t rounds = (span + add) / stride;
        if (rounds > std::numeric_limits<size_t>::max()) {
            throw EvalFailure{EvalProblem::Construct, "map", "its range names too many elements"};
        }
        count = static_cast<size_t>(rounds);
    }
    int64_t value = start;
    for (size_t at = 0; at < count; ++at) {
        data_ptr_t argument = std::make_shared<PrimaryData<int64_t>>(value);
        addMapped(ConstantEvaluator::runClosure(closure, {argument}));
        if (at + 1 < count) {
            if (step > 0) {
                if (value > std::numeric_limits<int64_t>::max() - step) {
                    throw EvalFailure{
                        EvalProblem::Construct,
                        "map",
                        "its range leaves the integer values"};
                }
            } else if (value < std::numeric_limits<int64_t>::min() - step) {
                throw EvalFailure{
                    EvalProblem::Construct,
                    "map",
                    "its range leaves the integer values"};
            }
            value += step;
        }
    }
    // As for an array receiver, the mapped value states the length it has: the rounds the range
    // names, not the open extent the declaration writes.
    const int64_t lengths[1] = {static_cast<int64_t>(count)};
    factory.setExtents(lengths);
    return factory.build();
}

/// A range value the build makes from the three integers the call writes: the runtime kernel
/// gives an object, while a compile-time evaluation holds values, so the operator's range is
/// built here from its arguments. Null when the operator is not a range.
data_ptr_t knownRangeValue(
    const GCT::TypedTree::ResolvedOperator &identity, const std::string &name,
    const std::vector<data_ptr_t> &arguments) {
    if (identity.uri != camel::core::uri::StructRange &&
        identity.uri != camel::core::uri::ToRange) {
        return nullptr;
    }
    if (arguments.size() != 3) {
        throw EvalFailure{
            EvalProblem::Construct,
            name,
            "a range value is made of a start, a stop and a step"};
    }
    int64_t values[3] = {0, 0, 0};
    for (size_t i = 0; i < 3; ++i) {
        const std::optional<literal::Value> literal = literalOf(arguments[i]);
        const std::optional<int64_t> integer =
            literal.has_value() ? literal->asInt64() : std::nullopt;
        if (!integer.has_value()) {
            throw EvalFailure{
                EvalProblem::ArgumentNotConstant,
                name,
                "its start, stop and step must be integer constants"};
        }
        values[i] = *integer;
    }
    if (values[2] == 0) {
        throw EvalFailure{
            EvalProblem::Construct,
            name,
            "its step is 0; a range needs a step that moves"};
    }
    StructType *rangeType         = nullptr;
    const FunctionType *signature = identity.funcType;
    if (signature != nullptr && signature->hasExitType()) {
        Type *resultType = signature->exitType();
        if (resultType != nullptr && resultType->code() == TypeCode::Struct) {
            rangeType = tt::as_ptr<StructType>(resultType);
        }
    }
    if (rangeType == nullptr || rangeType->size() != 3) {
        throw EvalFailure{
            EvalProblem::Construct,
            name,
            "its result is not the Range record with three fields"};
    }
    StructDataFactory factory;
    factory.add(
        std::string(rangeType->fieldName(0)),
        std::make_shared<PrimaryData<int64_t>>(values[0]));
    factory.add(
        std::string(rangeType->fieldName(1)),
        std::make_shared<PrimaryData<int64_t>>(values[1]));
    factory.add(
        std::string(rangeType->fieldName(2)),
        std::make_shared<PrimaryData<int64_t>>(values[2]));
    const std::shared_ptr<StructData> range = factory.buildAs(rangeType);
    if (range == nullptr) {
        throw EvalFailure{EvalProblem::Construct, name, "its range value does not build"};
    }
    return range;
}

} // namespace

const GCT::TypedTree::TypedNode *
recordOf(const ConstEvalScope &scope, const GCT::node_ptr_t &node) {
    if (scope.view != nullptr) {
        return scope.view->recordOf(node);
    }
    if (scope.tree == nullptr || scope.records == nullptr || node == nullptr) {
        return nullptr;
    }
    const GCT::Tree::NodeId id = scope.tree->idOf(node);
    if (id == GCT::Tree::kInvalidNodeId) {
        return nullptr;
    }
    return scope.records->find(id);
}

data_ptr_t evaluateCall(
    const GCT::node_ptr_t &call, const std::string &name, const GCT::TypedTree::TypedNode *target,
    const std::vector<data_ptr_t> &arguments, const std::vector<data_ptr_t> &withArguments,
    const ConstEvalScope &scope, const GCT::TypedTree::TypeOfRoundPath &round,
    const type_bindings_t &vars, std::size_t depth, const ConstEvalRuntime &runtime,
    bool allowComposite) {
    // An operator over constants is the one the resolved rule names, computed by its runtime
    // kernel: the selection's identity says which kernel, and no Camel body is run.
    // The round path the evaluation stands in: a call inside a static round reads the operator
    // and the checked body that round's record names.
    const GCT::TypedTree::ResolvedOperator *identity = resolvedOperatorOf(call, round);
    if (identity != nullptr && identity->native) {
        // A range is the three integers the call writes: the build makes the value from them,
        // and no runtime object is asked for.
        if (const data_ptr_t range = knownRangeValue(*identity, name, arguments);
            range != nullptr) {
            return range;
        }
        if (runtime.context == nullptr) {
            refuse(
                name,
                "it calls an operator whose runtime kernel this build-time evaluation cannot "
                "reach");
        }
        data_ptr_t value = invokeOperatorKernel(*identity, arguments, runtime);
        if (value == nullptr || value->type() == nullptr || !isConstantKind(value->type())) {
            throw EvalFailure{
                EvalProblem::ResultNotConstantKind,
                name,
                "its value is not a kind a compile-time constant has"};
        }
        return value;
    }
    // An operator kernel is computed in place, not entered as a call: the depth the fold counts is
    // the nesting of Camel bodies, so an operator an argument expression writes uses none of it.
    if (depth >= kMaxFoldedCallDepth) {
        throw EvalFailure{
            EvalProblem::TooDeep,
            name,
            "the call nests more than " + std::to_string(kMaxFoldedCallDepth) +
                " calls deep; a recursion that has no base case for these constants has no value "
                "at build time"};
    }
    if (target == nullptr || target->resolution == nullptr) {
        refuse(
            name,
            "the checker recorded no selection for this call, so the call has no checked body");
    }
    const GCT::TypedTree::ResolutionRecord &resolution = *target->resolution;
    if (resolution.selectedNode == nullptr) {
        refuse(name, "the call's selected declaration has no checked body here");
    }
    if (resolution.checkedBody == nullptr) {
        // A native declaration and an operator rule have no body written in Camel to run here:
        // those are the only selections that legitimately carry no checked body. A declaration
        // written in Camel that the checker selected has its body in the record (a function's or
        // a resource-generic template's declaration body, or the generic instance copy it
        // checked), so a selection without one is a gap in the checker's records, not a property
        // of the program: it is the compiler's own error, never a refusal.
        const GCT::TypedTree::SelectedDecl &selected = target->selected;
        const bool bodiless = !selected.nativeUri.empty() ||
                              selected.kind == GCT::TypedTree::SelectedDecl::Kind::Rule ||
                              selected.kind == GCT::TypedTree::SelectedDecl::Kind::Operator;
        if (!bodiless) {
            throw std::logic_error(
                "const_eval: the selected declaration of '" + name +
                "' is written in Camel but its record carries no checked body");
        }
        refuse(name, "the call's selected declaration has no checked body here");
    }
    const type_bindings_t &boundVars = bindingsOfRound(resolution, round, vars, name);
    const GCT::node_ptr_t body = const_cast<GCT::Node *>(checkedBodyFor(resolution, boundVars));
    if (body == nullptr || body->type() != GCT::NodeKind::FUNC || body->size() < 2) {
        refuse(name, "the call's checked body is not a function");
    }
    // The selection's type bindings are the call's own; a generic instance's body is already its
    // concrete copy. The body's header states its parameters, including the compile-time ones.
    if (const FunctionType *signature = asFunctionType(body->at(0)->dataType());
        signature != nullptr) {
        checkPurity(*signature, name);
    }
    ConstEvalScope calleeScope = scope;
    calleeScope.allowComposite = allowComposite || scope.allowComposite;
    // A call's body is checked where the call is written: a declaration body continues the round
    // the call stands in. An instance body is checked in its own context, its rounds starting
    // from the body itself, so a run of it starts outside the caller's rounds.
    calleeScope.round = resolution.instanceKey.empty() ? &round : nullptr;
    if (scope.view != nullptr || !resolution.constas.empty() ||
        !resolution.enclosingConstas.empty()) {
        calleeScope.view = std::make_shared<ConstasView>(
            scope.view,
            resolution.constas,
            resolution.enclosingConstas);
    }
    Type *declaredResult = nullptr;
    if (FunctionType *type = asFunctionType(body->at(0)->dataType());
        type != nullptr && type->hasExitType()) {
        // A checked body can still state the type variables of its declaration (a generic
        // instance's copy keeps the header the call's bindings are read against): read its
        // result in the bindings the selection recorded, as the body itself runs.
        declaredResult = substituteTypeVars(type->exitType(), boundVars);
    }
    if (declaredResult == nullptr && target->selected.signature != nullptr &&
        target->selected.signature->hasExitType()) {
        declaredResult = target->selected.signature->exitType();
    }
    if (declaredResult == nullptr) {
        throw EvalFailure{EvalProblem::ResultNotConstantKind, name, "it has no result type"};
    }
    if (!isConstantKind(declaredResult) &&
        !(allowComposite && isCompositeConstantKind(declaredResult))) {
        throw EvalFailure{
            EvalProblem::ResultNotConstantKind,
            name,
            "its result type is '" + declaredResult->toString() +
                "', not a number, a bool or a string, or an array of them"};
    }
    // A `map` of the prelude whose closure and receiver the build knows is applied here: the
    // comprehension its body returns is not a value the evaluation hands back, and the array the
    // rounds give states its own shape.
    data_ptr_t value = evaluateKnownMapClosure(
        target->selected,
        resolution,
        boundVars,
        arguments,
        withArguments,
        runtime);
    if (value == nullptr) {
        // A checked body that is an instance copy reads its nodes' records through the instance
        // table the stage holds: the stage puts the call's instance in force for the run and takes
        // it off after, so a call inside the body is answered by its own record and by the table
        // that holds it.
        std::unique_ptr<ConstEvalInstanceScope> instanceScope;
        if (scope.view != nullptr && !resolution.instanceKey.empty()) {
            instanceScope = scope.view->enterInstance(resolution.instanceKey);
        }
        try {
            value = ConstantEvaluator::runFunction(
                body,
                boundVars,
                arguments,
                withArguments,
                calleeScope,
                depth + 1,
                &runtime);
        } catch (const EvalFailure &failure) {
            throw EvalFailure{
                failure.kind,
                failure.call.empty() ? name : failure.call,
                failure.why};
        }
        value = convertResult(value, declaredResult, name);
    }
    if (value->type() == nullptr || (!isConstantKind(value->type()) &&
                                     !(allowComposite && isCompositeConstantKind(value->type())))) {
        throw EvalFailure{
            EvalProblem::ResultNotConstantKind,
            name,
            "its value is not a kind a compile-time constant has"};
    }
    if (value->type()->code() == TypeCode::Array && !isConstantArrayValue(value)) {
        throw EvalFailure{
            EvalProblem::ResultNotConstantKind,
            name,
            "its value is not a resolved array of compile-time constants with a concrete shape"};
    }
    return value;
}

} // namespace camel::compile::const_eval