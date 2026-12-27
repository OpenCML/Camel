// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Call selection for compile-time evaluation, read from the checker's records.
 */

#include "const_eval_call.h"

#include "camel/core/data/composite/composite.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "const_eval.h"

#include <functional>
#include <map>
#include <memory>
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

    data_ptr_t callFallback(
        const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
        const std::vector<data_ptr_t> &arguments, const std::vector<data_ptr_t> &withArguments,
        const type_bindings_t &vars, size_t depth, bool allowComposite,
        const ConstEvalRuntime &runtime, std::string &callName) const override {
        return outer_ != nullptr ? outer_->callFallback(
                                       call,
                                       callee,
                                       arguments,
                                       withArguments,
                                       vars,
                                       depth,
                                       allowComposite,
                                       runtime,
                                       callName)
                                 : nullptr;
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

const GCT::TypedTree::TypedNode *
recordFor(const ConstEvalScope &scope, const GCT::node_ptr_t &node) {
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

/// The type bindings a call's checked body is evaluated with. A generic call in a `static loop`
/// body is checked once per round on the same node, so its record carries the last round's
/// binding (`is_plain::<F>()` over the fields of a struct). The call's written type arguments
/// still name the round's type variables, so read them under the evaluator's current bindings:
/// the record supplies the declared order, the written arguments the round's types.
type_bindings_t callTypeBindings(
    const GCT::node_ptr_t &callee, const GCT::TypedTree::ResolutionRecord &resolution,
    const type_bindings_t &vars) {
    type_bindings_t bindings = resolution.bindings;
    std::vector<Type *> written;
    const std::function<void(const GCT::Node *)> collect = [&](const GCT::Node *applied) {
        if (applied == nullptr || applied->type() != GCT::NodeKind::TAPP) {
            return;
        }
        if (applied->size() > 0 && applied->at(0) != nullptr &&
            applied->at(0)->type() == GCT::NodeKind::TAPP) {
            collect(applied->at(0));
        }
        for (size_t i = 1; i < applied->size(); ++i) {
            const GCT::node_ptr_t &child = applied->at(i);
            if (child != nullptr && child->type() == GCT::NodeKind::TYPE) {
                written.push_back(child->dataType());
            }
        }
    };
    collect(callee);
    const size_t typeCount = resolution.typeBindings.size();
    for (size_t i = 0; i < written.size() && i < typeCount && i < bindings.size(); ++i) {
        Type *actual = written[i] != nullptr ? substituteTypeVars(written[i], vars) : nullptr;
        if (actual != nullptr && !containsTypeVar(actual)) {
            bindings[i].second = actual;
        }
    }
    return bindings;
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

} // namespace

data_ptr_t evaluateCall(
    const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
    const std::vector<data_ptr_t> &arguments, const std::vector<data_ptr_t> &withArguments,
    const ConstEvalScope &scope, const type_bindings_t &vars, std::size_t depth,
    const ConstEvalRuntime &runtime, bool allowComposite) {
    const std::string name = callName(callee);
    if (depth >= kMaxFoldedCallDepth) {
        throw EvalFailure{
            EvalProblem::TooDeep,
            name,
            "the call nests more than " + std::to_string(kMaxFoldedCallDepth) +
                " calls deep; a recursion that has no base case for these constants has no value "
                "at build time"};
    }
    const auto fallback = [&]() -> data_ptr_t {
        if (!scope.allowCallFallback || scope.view == nullptr) {
            return nullptr;
        }
        std::string selectedName = name;
        data_ptr_t value         = scope.view->callFallback(
            call,
            callee,
            arguments,
            withArguments,
            vars,
            depth,
            allowComposite,
            runtime,
            selectedName);
        return value;
    };
    const GCT::TypedTree::TypedNode *record = recordFor(scope, call);
    if (record == nullptr || record->resolution == nullptr) {
        if (data_ptr_t value = fallback(); value != nullptr) {
            return value;
        }
        refuse(
            name,
            "the checker recorded no selection for this call, so the call has no checked body");
    }
    const GCT::TypedTree::ResolutionRecord &resolution = *record->resolution;
    if (resolution.selectedNode == nullptr) {
        if (data_ptr_t value = fallback(); value != nullptr) {
            return value;
        }
        refuse(name, "the call's selected declaration has no checked body here");
    }
    if (resolution.checkedBody == nullptr) {
        // A native declaration and an operator rule have no body written in Camel to run here:
        // those are the only selections that legitimately carry no checked body. A declaration
        // written in Camel that the checker selected has its body in the record (a function's or
        // a resource-generic template's declaration body, or the generic instance copy it
        // checked), so a selection without one is a gap in the checker's records, not a property
        // of the program: it is the compiler's own error, never a refusal.
        const GCT::TypedTree::SelectedDecl &selected = record->selected;
        const bool bodiless = !selected.nativeUri.empty() ||
                              selected.kind == GCT::TypedTree::SelectedDecl::Kind::Rule ||
                              selected.kind == GCT::TypedTree::SelectedDecl::Kind::Operator;
        if (!bodiless) {
            throw std::logic_error(
                "const_eval: the selected declaration of '" + name +
                "' is written in Camel but its record carries no checked body");
        }
        if (data_ptr_t value = fallback(); value != nullptr) {
            return value;
        }
        refuse(name, "the call's selected declaration has no checked body here");
    }
    const type_bindings_t boundVars =
        resolution.bindings.empty() ? vars : callTypeBindings(callee, resolution, vars);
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
    if (declaredResult == nullptr && record->selected.signature != nullptr &&
        record->selected.signature->hasExitType()) {
        declaredResult = record->selected.signature->exitType();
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
    data_ptr_t value = nullptr;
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
        throw EvalFailure{failure.kind, failure.call.empty() ? name : failure.call, failure.why};
    }
    value = convertResult(value, declaredResult, name);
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