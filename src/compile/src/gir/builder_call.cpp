// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A LINK node -- a call -- becomes a graph here (visitLinkNode): the callee and its arguments
 * are built in the types their positions expect, an operator's overload is chosen, a function
 * value is called or instantiated, and the result is the call's value.
 *
 * One function, because the steps share the state the call is built in; it is the next file to
 * split, by those steps.
 */

#include "builder.h"

#include "builder_helpers.h"
#include "builder_support.h"
#include "typecheck/report.h"

#include "camel/compile/gct/argument_entering.h"
#include "camel/compile/gct/value_type_functions.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/ref.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/parse/ast/rule_match.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/debug.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/diagnostics/messages/syntax.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/other.h"

#include <algorithm>
#include <atomic>
#include <cctype>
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

namespace {

/// Whether a call of the rule that wrote `resolver` hands the argument at `index` (the `with` list
/// or the ordinary one) to a function the operator itself calls: the parameter is declared as a
/// function type. An argument at a parameter the rule declares as a type variable is a value the
/// operator passes on (`timed(stages, place)` hands `place` to `stages`), and a function value that
/// is handed on is not called by the operator, whatever parameters it has. A rule that declares no
/// signature keeps the conservative answer.
bool ruleCallsArgumentAt(const resolver_ptr_t &resolver, bool with, size_t index) {
    const FunctionType *declared = resolver->declaredSignature();
    if (declared == nullptr) {
        declared = resolver->graftedSignature();
    }
    if (declared == nullptr) {
        return true;
    }
    const size_t count = with ? declared->withTypesCount() : declared->normTypesCount();
    if (index >= count) {
        return true;
    }
    const Type *parameter = with ? declared->withTypeAt(index) : declared->normTypeAt(index);
    return parameter == nullptr || parameter->code() == TypeCode::Function;
}

const camel::parse::ast::RuleMatchShape *
ruleShapeOfName(const camel::core::module::Module *module, const std::string &name) {
    return module != nullptr ? camel::compile::ruleShapeInScope(*module, name) : nullptr;
}

/// Whether `type` still contains a `Match<rules>` whose rule set the call did not settle. A
/// default `null` stays an untyped `void` value: it is no value of the deferred record, and
/// turning it into the unsettled parameter would put an unresolved type into a runtime slot.
bool containsDeferredMatch(const Type *type, int depth = 0) {
    if (type == nullptr || depth > 16) {
        return false;
    }
    if (type->code() == TypeCode::Tuple) {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (Type *member : tuple->types()) {
            if (containsDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    if (type->code() == TypeCode::Function) {
        const auto *function = static_cast<const FunctionType *>(type);
        for (Type *member : function->withTypesSpan()) {
            if (containsDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        for (Type *member : function->normTypesSpan()) {
            if (containsDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        return function->hasExitType() && containsDeferredMatch(function->exitType(), depth + 1);
    }
    if (type->code() == TypeCallType::typeCode()) {
        const auto *call = static_cast<const TypeCallType *>(type);
        for (const TypeValue &value : call->valuesSpan()) {
            if (value.isParam()) {
                return true;
            }
        }
        for (Type *argument : call->paramsSpan()) {
            if (containsDeferredMatch(argument, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

/*
 * The rule names a with argument written as a literal rule set carries. The GCT reads a rule name
 * in value position as a reference, so `[a, b]` arrives as the array data whose elements are the
 * references `a` and `b` (in that order); a name the program computes, a variable or any other
 * shape answers no static value. The value layer learns the call-time value from this literal and
 * resolves the declaration's deferred types (`Match<rules>`) before the arguments are matched.
 */
bool ruleSetNamesOfData(
    const data_ptr_t &data, const camel::core::module::Module *module,
    std::vector<const camel::parse::ast::RuleMatchShape *> &shapes) {
    if (data == nullptr || data->type() == nullptr || data->type()->code() != TypeCode::Array) {
        return false;
    }
    const auto array = std::dynamic_pointer_cast<ArrayData>(data);
    if (array == nullptr) {
        return false;
    }
    const std::vector<std::string> refs = array->refs();
    if (refs.empty() || refs.size() != array->raw().size()) {
        return false;
    }
    std::vector<const camel::parse::ast::RuleMatchShape *> resolved;
    resolved.reserve(refs.size());
    for (const std::string &name : refs) {
        const auto *shape = ruleShapeOfName(module, name);
        if (shape == nullptr) {
            return false;
        }
        resolved.push_back(shape);
    }
    shapes.insert(shapes.end(), resolved.begin(), resolved.end());
    return true;
}

bool literalRuleSetOf(
    const GCT::node_ptr_t &expr, const camel::core::module::Module *module,
    std::vector<const camel::parse::ast::RuleMatchShape *> &shapes) {
    if (expr == nullptr) {
        return false;
    }
    // An array value holds its computed elements as names bound to their expressions and may put
    // a written conversion around one; both say nothing about the value and are read through.
    if (expr->type() == GCT::NodeKind::NREF || expr->type() == GCT::NodeKind::CAST) {
        return expr->size() == 1 && literalRuleSetOf(expr->at(0), module, shapes);
    }
    // A literal array of rule names is one DATA value: an `ArrayData` whose unresolved elements are
    // the references the GCT made for the names, in the order written. `refs()` answers those names
    // (not their display text); the hole count must cover the whole array, so a computed or
    // non-reference element makes the literal something other than a rule set this call gives.
    if (expr->type() == GCT::NodeKind::DATA) {
        return ruleSetNamesOfData(expr->data(), module, shapes);
    }
    if (expr->type() == GCT::NodeKind::DREF) {
        const auto *shape = ruleShapeOfName(module, expr->name());
        if (shape == nullptr) {
            return false;
        }
        shapes.push_back(shape);
        return true;
    }
    if (expr->type() != GCT::NodeKind::EXEC) {
        return false;
    }
    bool sawArray       = false;
    const size_t before = shapes.size();
    for (size_t i = 0; i < expr->size(); ++i) {
        const GCT::node_ptr_t child = expr->at(i);
        if (child == nullptr) {
            return false;
        }
        if (child->type() == GCT::NodeKind::DATA && child->data() != nullptr &&
            child->data()->type() != nullptr && child->data()->type()->code() == TypeCode::Array) {
            sawArray = true;
            continue;
        }
        if (child->type() == GCT::NodeKind::DREF) {
            const auto *shape = ruleShapeOfName(module, child->name());
            if (shape == nullptr) {
                return false;
            }
            shapes.push_back(shape);
            continue;
        }
        if (child->type() == GCT::NodeKind::EXEC || child->type() == GCT::NodeKind::NREF ||
            child->type() == GCT::NodeKind::CAST) {
            if (!literalRuleSetOf(child, module, shapes)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return sawArray && shapes.size() > before;
}

} // namespace

void Builder::reportInternalError(const GCT::node_ptr_t &origin, const std::string &message) {
    diags_->of(InternalDiag::UnknownInternalError)
        .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
        .commit(message);
    throw BuildAbortException();
}

/*
 * The rule names a call's `with` value gives when it is known at compile time. A literal rule set
 * (`[a, b]`, `a`) is read as written; a top-level constant array of rules is its constant value;
 * and `concat` of two such values is their concatenation. Every operand must be a full rule name:
 * the rule set selects the `Match<rules>` record the call's types are made with, so a value only
 * the program can compute has no answer here. A name is read in the scope of the module whose
 * code the call is in: a rule it declares, or a rule one of its imports binds the name to. That
 * is the builder's module: the unit's own at its top level, and the module declaring a template
 * for the body of its instance, whichever unit asked for the instance.
 */
bool Builder::compileTimeRuleSetOf(
    const GCT::node_ptr_t &expr, std::vector<const camel::parse::ast::RuleMatchShape *> &shapes,
    int depth) {
    if (expr == nullptr || depth > 8) {
        return false;
    }
    const camel::core::module::Module *ruleScope = module_.get();
    switch (expr->type()) {
    case GCT::NodeKind::NREF:
    case GCT::NodeKind::CAST:
        return expr->size() == 1 && compileTimeRuleSetOf(expr->at(0), shapes, depth + 1);
    case GCT::NodeKind::DREF:
        if (literalRuleSetOf(expr, ruleScope, shapes)) {
            return true;
        }
        if (data_ptr_t data = tagTopLevelConstant(expr->name()); data != nullptr) {
            return ruleSetNamesOfData(data, ruleScope, shapes);
        }
        return false;
    case GCT::NodeKind::LINK: {
        if (expr->size() != 3 || expr->at(0) == nullptr ||
            expr->at(0)->type() != GCT::NodeKind::DREF) {
            return false;
        }
        const std::string &callee = expr->at(0)->name();
        const bool concat =
            callee == "concat" ||
            (callee.size() >= 8 && callee.compare(callee.size() - 8, 8, "::concat") == 0);
        if (!concat) {
            return false;
        }
        std::vector<const camel::parse::ast::RuleMatchShape *> left;
        std::vector<const camel::parse::ast::RuleMatchShape *> right;
        if (!compileTimeRuleSetOf(expr->at(1), left, depth + 1) ||
            !compileTimeRuleSetOf(expr->at(2), right, depth + 1)) {
            return false;
        }
        shapes.insert(shapes.end(), left.begin(), left.end());
        shapes.insert(shapes.end(), right.begin(), right.end());
        return true;
    }
    default:
        return literalRuleSetOf(expr, ruleScope, shapes);
    }
}

// Whether an interval is written with an end left out: the `..` link of `a..b`, `a..`, `..b` or
// `..`, whose missing end is the word the AST put in the tree with no type of its own (`a..`/`..b`/
// `..` are values with one end, or both, left out; design principles 6.2). The place the word
// stands in gives it `int?`, so it arrives as a `void` data node and nothing else marks it.
bool Builder::isOpenIntervalExpr(const GCT::node_ptr_t &expr) {
    if (expr == nullptr || expr->type() != GCT::NodeKind::LINK || expr->size() != 3 ||
        expr->at(0)->type() != GCT::NodeKind::DREF ||
        expr->at(0)->name() != camel::core::kCompositionCall) {
        return false;
    }
    const auto leftOut = [](const GCT::node_ptr_t &operand) {
        return operand != nullptr && operand->type() == GCT::NodeKind::DATA &&
               operand->data() != nullptr && operand->data()->type()->code() == TypeCode::Void;
    };
    return leftOut(expr->at(1)) || leftOut(expr->at(2));
}

// The entering operator (`prelude.cml`, `from 'std:op/enter'`), whose id the compiler resolved once
// (`camel::core::constructedOperators`). It is asked by id rather than by URI because the question
// is about a **call the program wrote** against the one `Builder::castNodeTo` writes itself: both
// are the same operator, and the builder decides what the call means by comparing that identity.

FunctionType *Builder::resolveDependentSignature(
    FunctionType *funcType, const std::vector<Argument> &writtenWith,
    camel::core::type::type_bindings_t *valueBindings) {
    std::map<std::string, TypeValue> values;
    for (size_t i = 0; i < funcType->withTypesCount() && i < writtenWith.size(); ++i) {
        if (writtenWith[i].left || writtenWith[i].expr == nullptr) {
            continue;
        }
        const std::string name(funcType->argNameAt(i));
        if (name.empty()) {
            continue;
        }
        std::vector<const camel::parse::ast::RuleMatchShape *> ruleShapes;
        if (!compileTimeRuleSetOf(writtenWith[i].expr, ruleShapes)) {
            continue;
        }
        std::vector<std::string> ruleNames;
        std::vector<std::string> ruleElements;
        ruleNames.reserve(ruleShapes.size());
        ruleElements.reserve(ruleShapes.size());
        for (const camel::parse::ast::RuleMatchShape *shape : ruleShapes) {
            ruleNames.push_back(shape->name);
            ruleElements.push_back(camel::compile::gct::ruleSetNameOf(*shape));
        }
        std::string display;
        if (ruleNames.size() == 1) {
            display = ruleNames.front();
        } else {
            display = "[";
            for (size_t at = 0; at < ruleNames.size(); ++at) {
                display += (at == 0 ? "" : ", ") + ruleNames[at];
            }
            display += "]";
        }
        const TypeValue value =
            camel::compile::gct::ruleSetValue(ruleElements, ruleElements.size() == 1, display);
        // A set the program writes as a type somewhere has its record built already; one it only
        // hands to a call whose metrics never read it needs no type yet.
        Type *matchType = camel::compile::gct::findMatchType(value);
        if (matchType == nullptr) {
            continue;
        }
        values[name] = value;
        if (valueBindings != nullptr) {
            valueBindings->emplace_back("$value:" + name, matchType);
            valueBindings->emplace_back(
                "$valuekey:" + name,
                camel::core::type::TypeVarType::create(
                    "$valuekey:" + name + ":" + value.staticKind + ":" + value.staticKey,
                    false));
        }
    }
    if (values.empty()) {
        return funcType;
    }
    FunctionType *result = funcType;
    for (size_t i = 0; i < funcType->withTypesCount(); ++i) {
        Type *held = funcType->withTypeAt(i);
        Type *next = substituteTypeValues(held, values);
        if (next != held) {
            result = result->withWithTypeAt(i, next);
        }
    }
    for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
        Type *held = funcType->normTypeAt(i);
        Type *next = substituteTypeValues(held, values);
        if (next != held) {
            result = result->withNormTypeAt(i, next);
        }
    }
    if (funcType->hasExitType()) {
        Type *held = funcType->exitType();
        Type *next = substituteTypeValues(held, values);
        if (next != held) {
            result = result->withExitType(next);
        }
    }
    return result;
}

FunctionType *Builder::resolveDependentCallSignature(
    FunctionType *funcType, const std::vector<Argument> &writtenWith, const type_vec_t &withTypes,
    const std::string &callee, const GCT::node_ptr_t &origin,
    camel::core::type::type_bindings_t *valueBindings) {
    FunctionType *signature = resolveDependentSignature(funcType, writtenWith, valueBindings);
    // A `with` parameter whose type reads `Match<rules>` and whose rule set this call leaves as a
    // runtime value can only be null: the record has no set to be built from. Passing a metric
    // there is refused by name here, before the parameter is matched, for a generic function and
    // a native operator's declaration alike.
    if (withTypes.size() != signature->withTypesCount()) {
        return signature;
    }
    const camel::core::type::type_bindings_t noBindings;
    const camel::core::type::type_bindings_t &bindings =
        valueBindings != nullptr ? *valueBindings : noBindings;
    for (size_t i = 0; i < signature->withTypesCount(); ++i) {
        Type *pattern = signature->withTypeAt(i);
        if (pattern == nullptr || !containsUnboundMatch(pattern, bindings)) {
            continue;
        }
        Type *actual = withTypes[i] != nullptr ? valueTypeOf(withTypes[i]) : nullptr;
        if (actual == nullptr || actual->code() == TypeCode::Void) {
            continue;
        }
        const GCT::node_ptr_t &at =
            i < writtenWith.size() && writtenWith[i].expr != nullptr ? writtenWith[i].expr : origin;
        diags_->of(SemanticDiag::MetricRuleSetNotKnown)
            .atOrigin(at->origin())
            .commit(
                callee,
                i < signature->argNamesCount() ? std::string(signature->argNameAt(i))
                                               : std::string("?"));
        throw BuildAbortException();
    }
    return signature;
}

std::vector<camel::core::type::StaticArg> Builder::callStaticsFor(
    const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs) const {
    std::vector<camel::core::type::StaticArg> statics;
    statics.reserve(normInputs.size() + withInputs.size());
    for (const Argument &input : normInputs) {
        statics.push_back(staticArgOf(input.node));
    }
    for (const Argument &input : withInputs) {
        statics.push_back(staticArgOf(input.node));
    }
    return statics;
}

camel::core::type::type_vec_t Builder::takeExplicitTypesOf(node_handle_t target) {
    camel::core::type::type_vec_t taken;
    if (auto typed = explicitOperatorTypes_.find(target); typed != explicitOperatorTypes_.end()) {
        taken = std::move(typed->second);
        explicitOperatorTypes_.erase(typed);
    }
    return taken;
}

Type *Builder::editBlockResultType(Type *fallback) const {
    if (currGraph_ == nullptr || currGraph_->funcType() == nullptr ||
        !currGraph_->funcType()->hasExitType()) {
        return fallback;
    }
    Type *payload = determinedByPosition(currGraph_->funcType()->exitType());
    if (payload == nullptr) {
        return fallback;
    }
    if (containsTypeVar(payload)) {
        payload = substituteTypeVars(payload, typeBindings_);
    }
    if (payload != nullptr && payload->code() == TypeCode::Function && !containsTypeVar(payload)) {
        return payload;
    }
    // A position that still holds a type variable states no function the block must give;
    // its result is the function the draft was opened on.
    return fallback;
}

void Builder::checkReferenceWriteSource(
    node_handle_t target, const std::vector<Argument> &normInputs) {
    if (!referenceWriteTargets_.erase(target)) {
        return;
    }
    // The call an edit block's lowering makes to thaw its draft (the construction mark, not a
    // name), for a `:=` write. The source is the one operand, and the write is through a reference:
    // a plain name has no box to write the new version back to.
    const Argument *source = nullptr;
    for (const Argument &input : normInputs) {
        if (!input.left && input.node != nullptr) {
            source = &input;
            break;
        }
    }
    Type *sourceType = source != nullptr ? nodeTypeOf(source->node) : nullptr;
    if (!RefType::is(sourceType)) {
        const auto where =
            source != nullptr ? boundNodeOrigin(source->node) : camel::source::kInvalidOriginId;
        diags_->of(SemanticDiag::ReferenceWriteRootNotReference)
            .atOrigin(where)
            .commit(sourceType != nullptr ? sourceType->toString() : "this value");
        throw BuildAbortException();
    }
}

Builder::CallResolutionInputs Builder::takeCallResolutionInputs(
    node_handle_t target, const std::vector<Argument> &withInputs,
    const std::vector<Argument> &normInputs) {
    CallResolutionInputs inputs;
    inputs.statics       = callStaticsFor(withInputs, normInputs);
    inputs.explicitTypes = takeExplicitTypesOf(target);
    if (blockCommitTargets_.contains(target)) {
        // The call an edit block's lowering makes to hand its draft over (the construction mark,
        // not a name). Its declaration is the block's, not the callee's: `F` is the function the
        // draft was opened on -- read off the argument's own `Draft<F>`, which is what `open(f)`
        // answered -- and `G` is the type the block states, or `F` when it states none (design
        // `graph-editing` 2: without an expectation the declaration is the original function's
        // type). Both are written here, in the layer that lowers the block: the type checker knows
        // no operator by name and has no default to fill. A reference's commit has no `Draft<F>`
        // among its operands: it resolves as the ordinary operator of its source and draft.
        blockCommitTargets_.erase(target);
        const camel::core::type::OtherType *draft = nullptr;
        const Argument *source                    = nullptr;
        for (const Argument &input : normInputs) {
            if (!input.left && input.node != nullptr) {
                source = &input;
                break;
            }
        }
        Type *sourceType = source != nullptr ? nodeTypeOf(source->node) : nullptr;
        // The graph commit's declaration is read off its draft; a reference commit has no draft
        // and resolves from the source and the value the block wrote.
        if (sourceType == nullptr || sourceType->code() != TypeCode::Ref) {
            for (auto input = normInputs.rbegin(); input != normInputs.rend(); ++input) {
                if (input->left || input->node == nullptr) {
                    continue;
                }
                const auto *candidate =
                    dynamic_cast<const camel::core::type::OtherType *>(nodeTypeOf(input->node));
                if (candidate != nullptr && candidate->typeArguments() &&
                    candidate->paramCount() >= 1 &&
                    candidate->mangle().rfind("graph.Draft", 0) == 0) {
                    draft = candidate;
                    break;
                }
            }
        }
        if (draft != nullptr) {
            Type *opened = draft->paramsSpan()[0];
            // The block closure's declared result is the type the position outside the block
            // states. A call clears the expected type while its arguments are built, so the
            // expectation is read from the closure graph the commit call is being built in.
            inputs.explicitTypes.insert(inputs.explicitTypes.begin(), opened);
            inputs.explicitTypes.push_back(editBlockResultType(opened));
        }
    }
    return inputs;
}

node_handle_t Builder::visitFollowedBy(const GCT::node_ptr_t &gct, const GCT::node_ptr_t &callee) {
    const GCT::node_ptr_t &receiver = gct->at(1);
    const GCT::node_ptr_t &fExpr    = callee->at(1);
    const size_t first              = currGraph_->transaction().edit().nodeSlotCount();
    Type *receiverType              = nullptr;
    const auto reject               = [&](const std::string &reason) {
        diags_->of(SemanticDiag::ArgumentsRejected)
            .atOrigin(gct->origin())
            .commit(
                "followed_by",
                receiverType != nullptr ? receiverType->toString() : std::string("<none>"),
                reason);
        throw BuildAbortException();
    };
    node_handle_t receiverNode = valueNodeOf(visit(receiver));
    if (receiverNode == nullptr) {
        reject("the stream has no value");
    }
    receiverType       = valueTypeOf(nodeTypeOf(receiverNode));
    StreamType *stream = receiverType != nullptr && receiverType->code() == TypeCode::Stream
                             ? tt::as_ptr<StreamType>(receiverType)
                             : nullptr;
    const bool arraySource =
        stream == nullptr && receiverType != nullptr && receiverType->code() == TypeCode::Array;
    if (stream == nullptr && !arraySource) {
        reject("the receiver of followed_by must be a stream or an array");
    }
    // An annotation or a call declaration that wrote `T..` erased the terminal from the way the
    // value is read without changing the value; a read of the terminal through that boundary is
    // refused, even though the node still carries the terminal for the step after it.
    const bool sealedReceiver =
        terminalSealedValues_.contains(receiverNode) ||
        (receiver->type() == GCT::NodeKind::DREF && isTerminalSealedName(receiver->name()));
    // An array in a stream position is a stream of its elements with the empty terminal: the
    // first segment is the array itself, which the join spreads and ends, handing `()` on.
    Type *terminal = arraySource ? TupleType::create() : stream->terminalType();
    if (sealedReceiver || terminal == nullptr) {
        reject(
            "the terminal type cannot pass this annotation: a stream whose type is written 'T..' "
            "or comes from another function has no terminal value here; read it at the later step");
    }
    const size_t afterReceiver = currGraph_->transaction().edit().nodeSlotCount();
    FunctionTypeFactory parameters;
    parameters.addNormArg("st", terminal, false);
    Type *fExpected = parameters.buildOpen();
    node_handle_t fNode;
    {
        ExpectedValueScope scope(fExpected, nullptr);
        fNode = valueNodeOf(visit(fExpr));
    }
    if (fNode == nullptr) {
        reject("followed_by needs a function value");
    }
    FunctionType *fType = asFunctionType(valueTypeOf(nodeTypeOf(fNode)));
    if (fType == nullptr) {
        reject("the value given to followed_by is not a function");
    }
    if (fType->withTypesCount() != 0) {
        reject("the function given to followed_by has unresolved generic parameters");
    }
    if (fType->normTypesCount() != 1 || fType->normIsVarAt(0)) {
        diags_->of(SemanticDiag::ArgumentsMismatch)
            .atOrigin(gct->origin())
            .commit(fType->toString(), "(" + terminal->toString() + ")");
        throw BuildAbortException();
    }
    Type *parameter = fType->normTypeAt(0);
    if (parameter == nullptr || !parameter->equals(terminal)) {
        reject(
            "the function's only parameter must have the terminal type of the stream; the "
            "terminal cannot be converted to another type here");
    }
    Type *answer = fType->hasExitType() ? fType->exitType() : nullptr;
    if (answer == nullptr || answer->code() == TypeCode::Void || containsTypeVar(answer)) {
        reject("the function given to followed_by must answer a known value type");
    }
    bool spread          = false;
    Type *element        = nullptr;
    Type *resultTerminal = TupleType::create();
    if (answer->code() == TypeCode::Stream) {
        auto *answerStream = tt::as_ptr<StreamType>(answer);
        element            = answerStream->elemType();
        resultTerminal     = answerStream->terminalType();
        spread             = true;
    } else if (answer->code() == TypeCode::Array) {
        auto *answerArray = tt::as_ptr<ArrayType>(answer);
        element           = answerArray->elemType();
        spread            = true;
    } else {
        element = answer;
    }
    if (element == nullptr) {
        reject("the function given to followed_by must answer a value");
    }
    // A joined stream has one element type: every segment's elements are delivered as it. A
    // repetition's positions are only the states its head declares, so the receiver's elements can
    // differ from what the second segment answers; reject that here instead of delivering one
    // element type at run time where the joined stream declared another.
    Type *firstElement =
        arraySource ? tt::as_ptr<ArrayType>(receiverType)->elemType() : stream->elemType();
    if (firstElement == nullptr || !element->assignableFrom(firstElement)) {
        reject(
            "the elements the first segment delivers (" +
            (firstElement != nullptr ? firstElement->toString() : std::string("<none>")) +
            ") cannot be assigned to the joined stream's element type (" + element->toString() +
            "); the second segment's answer gives the joined stream its element type, and both "
            "segments deliver into that one stream");
    }
    Type *resultType = StreamType::create(
        element,
        arraySource ? camel::core::sem::ResourceSignature{} : stream->resources(),
        resultTerminal);
    node_handle_t joinNode = currGraph_->addRegionJoinNode(resultType);
    registerNodeOrigin(context_, joinNode, gct, "gir.join");
    stampPermissions(joinNode);
    auto &draft          = currGraph_->transaction().edit();
    const uint32_t outer = draft.insertRegion();
    const uint32_t seg1 =
        draft.addRegion(runtime::GCRegionKind::JoinSegment, outer, nodeIdOf(joinNode), 0);
    const uint32_t seg2 =
        draft.addRegion(runtime::GCRegionKind::JoinSegment, outer, nodeIdOf(joinNode), 1);
    // The first segment is the stream the receiver wrote: whatever the receiver built now
    // stands in the segment, and a control construct of its own takes its regions with it.
    for (size_t id = first; id < afterReceiver; ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        uint32_t top = 0;
        for (uint32_t at = draft.nodeRegion(id); at != 0 && at != outer && at != seg1;
             at          = draft.region(at).parent) {
            if (runtime::isControlRegionKind(draft.region(at).kind)) {
                top = at;
            }
        }
        if (top != 0) {
            const runtime::gc_node_ref_t owner = draft.region(top).owner;
            if (owner != runtime::kInvalidNodeRef && static_cast<size_t>(owner) >= first &&
                static_cast<size_t>(owner) < afterReceiver) {
                draft.setRegionParent(top, seg1);
            }
            continue;
        }
        draft.setNodeRegion(id, seg1);
    }
    // A receiver that was already a value (`let s = ...; s->followed_by<f>`) stands outside the
    // segment. A gate in the segment forwards it: the plan captures the outer value and the gate
    // is the segment's result, so the segment still owns the node it hands out.
    if (!draft.regionWithin(draft.nodeRegion(nodeIdOf(receiverNode)), seg1)) {
        draft.setInsertRegion(seg1);
        node_handle_t gate = currGraph_->addGateNode(nodeTypeOf(receiverNode));
        registerNodeOrigin(context_, gate, receiver, "gir.followed_by.receiver");
        stampPermissions(gate);
        linkNodes(LinkType::Norm, receiverNode, gate);
        receiverNode = gate;
    }
    draft.setRegionResult(seg1, nodeIdOf(receiverNode));
    draft.setRegionExit(seg1, runtime::GCRegionExit::Spread);
    // The JOIN hands out the terminal of the first segment through a port gate of its own: a gate
    // with no data input that the join fills when the segment ends (exec_plan `joinTerminals`).
    // The port stands in the first segment; the second reads it over an ordinary data edge.
    draft.setInsertRegion(seg1);
    node_handle_t terminalPort = currGraph_->addGateNode(terminal);
    registerNodeOrigin(context_, terminalPort, gct, "gir.followed_by.terminal");
    stampPermissions(terminalPort);
    // The port is part of the first segment, after the stream it ends: the sync edge puts it in
    // that segment's execution range, where the join fills it before the second segment runs.
    linkNodes(LinkType::Sync, receiverNode, terminalPort);
    // The second segment reads the terminal from that port and calls `f` with it.
    draft.setInsertRegion(seg2);
    node_handle_t callNode = addCallSite(currGraph_, fType->loweredExitType());
    registerNodeOrigin(context_, callNode, fExpr, "gir.followed_by");
    stampPermissions(callNode);
    linkNodes(LinkType::With, fNode, callNode);
    linkNodes(LinkType::Norm, terminalPort, callNode);
    draft.setRegionResult(seg2, nodeIdOf(callNode));
    draft.setRegionExit(
        seg2,
        spread ? runtime::GCRegionExit::Spread : runtime::GCRegionExit::Value);
    draft.setInsertRegion(outer);
    writeRepetitionResultType(joinNode, resultType);
    return joinNode;
}

std::optional<node_handle_t> Builder::foldStaticLoopLastOr(const GCT::node_ptr_t &gct) {
    // `(static loop …)->last_or<init>` on a rule's right side: the fold expands where it stands
    // and the last round's state is the value. The graph of a rule side is read as a pattern of
    // the rewrite, and the reader of the pattern holds no call of a named function: a call of
    // `last_or` (a function of the prelude, not an operator) is a term the pattern reader does
    // not read (`RuleInvalid`, the side `has a term that is not an operator, a constant or a
    // parameter`). The right side of a rule gets no optimizer run over it, so the state the
    // reader asks for is taken here, where the side is built: no sequence is built and the call
    // runs nowhere (design principles 4.3; the reference, types 8.2: the states no one takes stay
    // off the graph). A graph of a program builds its sequence and the optimizer answers the
    // reader (`std::opt` folds the fill's last item), so this pattern is the rule side's alone.
    // Only the prelude's own `last_or` -- the selected template's declaration in the prelude
    // module -- with one `with` argument and the static fold as its one ordinary argument is this
    // pattern; any other call is built as written.
    if (!buildingRuleRightSide()) {
        return std::nullopt;
    }
    if (gct == nullptr || gct->size() != 2 || gct->at(1) == nullptr ||
        gct->at(1)->type() != GCT::NodeKind::SLOOP) {
        return std::nullopt;
    }
    std::vector<GCT::node_ptr_t> withArgs;
    GCT::node_ptr_t callee = gct->at(0);
    while (callee != nullptr && callee->type() == GCT::NodeKind::WITH) {
        for (size_t i = 1; i < callee->size(); ++i) {
            withArgs.push_back(callee->at(i));
        }
        callee = callee->at(0);
    }
    if (callee != nullptr && callee->type() == GCT::NodeKind::TAPP && callee->size() > 0) {
        callee = callee->at(0);
    }
    if (callee == nullptr || callee->type() != GCT::NodeKind::DREF || callee->name() != "last_or") {
        return std::nullopt;
    }
    // A refusal here leaves the call on the side, which the pattern reader then refuses as a term
    // it does not read; the reason the fold did not take is counted where the call was built, and
    // a `--time-phases` report shows it beside the failure.
    const auto refuse = [](const char *reason) {
        camel::utils::phase::count(std::string("gir.fold.last_or.") + reason, 1);
        return std::optional<node_handle_t>{};
    };
    const GCT::TypedTree::TypedNode *typed = typedRecordOf(gct);
    const GCT::TypedTree::ResolutionRecord *resolution =
        typed != nullptr ? typed->resolution.get() : nullptr;
    if (typed == nullptr || resolution == nullptr ||
        resolution->status != GCT::TypedTree::ResolutionRecord::Status::Selected) {
        return refuse("resolution");
    }
    if (context_ == nullptr || context_->preludeModule() == nullptr) {
        return refuse("context");
    }
    // The selected declaration is the prelude's `last_or` template. Its identity is the module the
    // name table holds the declaration in, or -- when the table holds no record of it -- the tree
    // the declaration node belongs to; a declaration node the two do not agree on is not the
    // call's. The node's own name is the declaration's, which says `last_or` where the module does
    // not.
    const auto *selectedNode = static_cast<const GCT::Node *>(resolution->selectedNode);
    bool fromPrelude         = resolution->selectedModule == context_->preludeModule().get();
    if (!fromPrelude && selectedNode != nullptr && program_ != nullptr) {
        const auto unit = program_->units_.find(context_->preludeModule().get());
        fromPrelude     = unit != program_->units_.end() && unit->second != nullptr &&
                          unit->second->tree != nullptr &&
                          GCT::Tree::of(selectedNode) == unit->second->tree;
    }
    if (!fromPrelude || selectedNode == nullptr || selectedNode->name() != "last_or" ||
        typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Template) {
        return refuse("declaration");
    }
    const FunctionType *signature = typed->selected.signature;
    if (signature == nullptr || signature->withTypesCount() != 1 ||
        signature->normTypesCount() != 1 || withArgs.size() != 1 || withArgs.front() == nullptr) {
        return refuse("signature");
    }
    Type *resultType = typed->type;
    if (resultType == nullptr) {
        return refuse("result");
    }
    const GCT::node_ptr_t &initExpr = withArgs.front();
    const StaticLoopLastOnly saved  = staticLoopLastOnly_;
    staticLoopLastOnly_.loop        = gct->at(1);
    staticLoopLastOnly_.init        = &initExpr;
    staticLoopLastOnly_.type        = resultType;
    node_handle_t value             = nullptr;
    try {
        value = valueNodeOf(visit(gct->at(1)));
    } catch (...) {
        staticLoopLastOnly_ = saved;
        throw;
    }
    staticLoopLastOnly_ = saved;
    if (value == nullptr) {
        return std::nullopt;
    }
    Type *valueType = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (valueType != nullptr && valueType->code() == TypeCode::Never) {
        // A rule's right side whose fold could not be done: the refusal node faults where the
        // rule is applied, as it does for the fold without the call around it.
        return value;
    }
    if (valueType != nullptr && !valueType->equals(resultType)) {
        if (node_handle_t coerced = checkValue(value, resultType, gct); coerced != nullptr) {
            return coerced;
        }
    }
    return value;
}

node_handle_t
Builder::visitLinkNode(const GCT::node_ptr_t &gct, std::optional<GCT::AssignmentForm> store) {
    // A call. `store` says this call is the store a write makes: the two arguments are the cell
    // and the value, and the result is the cell's new state. Whether a value of this call may be
    // dropped, and which type an argument is expected to have, is asked of that.
    const bool isAssignment = store == GCT::AssignmentForm::Plain;
    const bool isWritten    = store.has_value() && *store != GCT::AssignmentForm::Rebuilt;
    // Only the immediate callee of a call, or the target of a `with` binding, reads an explicit
    // type application (`typeApplicationCall_` / `typeApplicationWith_`); an enclosing
    // application's context does not reach the arguments of a call or any other node built under
    // it.
    typeApplicationCall_ = nullptr;
    typeApplicationWith_ = nullptr;
    // A call written in an extent of a signature is run by this build (foldExtentCall).
    struct ExtentCallScope {
        camel::core::type::ExtentCallEvaluator previous;
        explicit ExtentCallScope(Builder &self)
            : previous(camel::core::type::extentCallEvaluator()) {
            camel::core::type::extentCallEvaluator() =
                [&self](
                    const std::shared_ptr<const void> &call,
                    const camel::core::type::ExtentValues &values) {
                    return self.foldExtentCall(
                        const_cast<GCT::Node *>(static_cast<const GCT::Node *>(call.get())),
                        values);
                };
        }
        ~ExtentCallScope() { camel::core::type::extentCallEvaluator() = std::move(previous); }
    } extentCallScope(*this);
    if (GCT::Tree::of(gct)->isPipe(gct) && (pipe_ == nullptr || pipe_->call != gct)) {
        return visitPipeLink(gct, nullptr);
    }
    ENTER("LINK");
    // `s->followed_by<f>`: the terminal `s` ends with is the argument of `f`, and the result is the
    // stream `f`'s answer is spread from. The terminal is not a value the builder can write after
    // the fact: it is the JOIN's second segment reading a gate the JOIN's runtime fills with the
    // first segment's ending, so the two segments stay a JOIN on the graph and `f` runs only when
    // `s` ends.
    if (gct->size() == 2 && gct->at(0)->type() == GCT::NodeKind::WITH && gct->at(0)->size() == 2 &&
        gct->at(0)->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->at(0)->name() == "followed_by") {
        node_handle_t result = visitFollowedBy(gct, gct->at(0));
        LEAVE("LINK");
        return result;
    }
    // `(static loop …)->last_or<init>` on a rule's right side: the fold hands out the state after
    // its last round where the call stands, without the sequence in between (a rule side's graph
    // is a pattern, and the pattern reader holds no call of a named function; a program's graph
    // keeps the sequence and the optimizer answers the reader).
    if (const std::optional<node_handle_t> folded = foldStaticLoopLastOr(gct); folded.has_value()) {
        LEAVE("LINK");
        return *folded;
    }
    // A range with an end left out names no integers, and the prelude's two readers of a range's
    // ends are `to_array` and `len`: each of them is written over the value it reads, so the
    // mistake is named at the call that reads one (design principles 6.2). The value itself is not
    // refused: a subscript fills the missing end in from the array it slices, and counting until a
    // condition holds is a counting `while` loop.
    if (gct->size() == 2 && isOpenIntervalExpr(gct->at(1))) {
        std::string callee =
            gct->at(0)->type() == GCT::NodeKind::DREF ? gct->at(0)->name() : std::string();
        if (callee == "to_array" || callee == "len") {
            diags_->of(SyntaxDiag::OpenIntervalHasNoFinishedEnd)
                .atOrigin(gct->origin())
                .commit(callee);
            throw BuildAbortException();
        }
    }
    // `passes[1]`: an element of a container of generic function values, taken where the index
    // fixes the template. The read is not a call of the subscript operator: what it yields is the
    // template's value, applied like any generic value (design principles 7.5; generics 5.4).
    if (node_handle_t element = genericFunctionFromContainer(gct); element != nullptr) {
        LEAVE("LINK");
        return element;
    }
    Type *expectedResult = expectedValueType_;
    ExpectedValueScope callScope(expectedValueType_, nullptr);
    // Whether this call is a statement whose value nothing takes; the calls inside it are not.
    const bool unusedStatement = gct == unusedStatement_;
    // The mark says which *statement* the block is building, and it belongs to that statement, not
    // to this call: it is cleared for the calls inside and put back on the way out. Clearing it for
    // good lost the mark of a statement whose own condition or scrutinee holds an operator or a
    // call -- `if f(x) > 0 then ... else ...` as a statement was built as a branch whose value is
    // joined, which is what tells a branch written as a statement from a branch whose value is
    // taken (Builder::branchTakesNoValue), and on that reading the walks that ask what a region
    // runs decide whether the branch runs at all.
    const UnusedStatementScope unusedScope(unusedStatement_, nullptr);
    if (gct->at(0)->type() == GCT::NodeKind::FUNC && gct->at(0)->decoratedBlock()) {
        node_handle_t result = visitDecoratedBlock(gct, unusedStatement);
        LEAVE("LINK");
        return result;
    }
    if (gct->size() >= 1 && gct->at(0)->type() == GCT::NodeKind::EVAR) {
        // `E::[key](p)`: a variant named by a compile-time key, built from its whole payload.
        node_handle_t built = visitEnumVariantValue(gct);
        LEAVE("LINK");
        return built;
    }
    if (gct->size() >= 1 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name().find("::") != std::string::npos) {
        // `Shape::Circle(1.0)`: the variant is built from its fields, not called (design
        // principles 7.3). A qualified name that is no variant is resolved as it was.
        EnumType *enumType = nullptr;
        size_t tag         = 0;
        if (enumVariantOfName(gct->at(0)->name(), gct->at(0), enumType, tag)) {
            node_handle_t built = visitEnumConstruction(gct, enumType, tag);
            LEAVE("LINK");
            return built;
        }
    }
    // `a..b` (gct.comp): the interval of two integers and no other construct (design principles
    // 6.2). The type this position expects says nothing about its operands.
    if (gct->size() == 3 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name() == camel::core::kCompositionCall) {
        node_handle_t composed = buildComposition(gct, expectedResult, true);
        LEAVE("LINK");
        return composed;
    }
    // `f <> g` (gct.compose): the composition and nothing else, so the interval reading is not
    // offered here (design principles 6.2).
    if (gct->size() == 3 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name() == camel::core::kComposeCall) {
        node_handle_t composed = buildComposition(gct, expectedResult, false);
        LEAVE("LINK");
        return composed;
    }
    // An expression of literals only is computed now, exactly (design principles 7.1):
    // `1 + 2`, `2 ^ 10`, `0.1 + 0.2 == 0.3`. Its value takes the type this position expects,
    // and the default type of its kind when nothing does.
    if (node_handle_t folded = foldLiteralCall(gct, expectedResult)) {
        LEAVE("LINK");
        return folded;
    }
    // A call marked `static` is settled while the graph is built (design principles 9.7): the
    // input-known computation is done here and leaves a constant node, and a marked step that
    // cannot be done is reported here. What the build does not know stays code below, as does
    // an effect the call keeps.
    if (GCT::Tree::of(gct)->isStaticCall(gct)) {
        if (node_handle_t folded = foldStaticCall(gct)) {
            LEAVE("LINK");
            return folded;
        }
    }
    // The body of a `static` call is built where the marked call stands (design principles 9.7):
    // a computation in it whose inputs the build knows is computed there too, and the rest stays
    // the code it was written as. Outside such a body the ordinary build is unchanged.
    if (staticExpansionCall() != nullptr && !GCT::Tree::of(gct)->isStaticCall(gct)) {
        if (node_handle_t folded = foldKnownCallInStaticExpansion(gct, expectedResult)) {
            LEAVE("LINK");
            return folded;
        }
    }
    genericCalleeAllowed_          = gct->at(0)->type() == GCT::NodeKind::DREF ||
                                     gct->at(0)->type() == GCT::NodeKind::WITH ||
                                     gct->at(0)->type() == GCT::NodeKind::TAPP;
    const bool outerWithArgsOfCall = withArgsOfCall_;
    withArgsOfCall_                = gct->at(0)->type() == GCT::NodeKind::WITH;
    // The callee of a call is a name: a rule's binding function called here is called, not made
    // the `Rule` its name gives (visitDRefNode).
    // A lambda written after `->` that leaves a parameter's type out (`v -> (x) => x + 1`) takes
    // the type from the receiver: the position of its parameter is that value (design
    // principles 7.1, 7.9). A lambda called with parentheses, `((x) => x + 1)(2)`, is not in such a
    // position. It is built after the arguments, which are typed without it.
    const bool lambdaCalleeAfterArguments =
        gct->at(0)->type() == GCT::NodeKind::FUNC && !gct->at(0)->decoratedBlock() &&
        gct->at(0)->name().empty() && GCT::Tree::of(gct)->isPipe(gct) && [&] {
            const auto *unwritten = GCT::Tree::of(gct->at(0))->unwrittenParamsOf(gct->at(0));
            return unwritten != nullptr && !unwritten->empty();
        }();
    const bool outerRuleBindingCallee = std::exchange(ruleBindingCallee_, true);
    // A callee that writes explicit type arguments (`f::<T>(...)`, `f::<T><w>(...)`) takes the
    // declaration from this call's record and leaves the instance to this call: the application
    // hands it its types and the call binds the one instance the arguments and those types name.
    if (!lambdaCalleeAfterArguments && writesExplicitTypeArguments(gct->at(0))) {
        typeApplicationCall_ = typedRecordOf(gct);
    }
    any targetNodeRes;
    if (!lambdaCalleeAfterArguments) {
        targetNodeRes = visit(gct->at(0));
    }
    typeApplicationCall_  = nullptr;
    typeApplicationWith_  = nullptr;
    ruleBindingCallee_    = outerRuleBindingCallee;
    withArgsOfCall_       = outerWithArgsOfCall;
    genericCalleeAllowed_ = false;
    // The callee may be a lambda written in place (`((x: int): int => x + 1)(3)`,
    // `v -> (x: int): int => x * 2`): visiting it gives its graph, and what is called is the
    // function value of that graph. (The graph was cast to a node: `bad any_cast`, bare.)
    node_handle_t targetNode = lambdaCalleeAfterArguments ? nullptr : valueNodeOf(targetNodeRes);
    // The group the program wrote. An operator's callee is a DREF naming its group, and `!=` is
    // resolved through `==`'s group (operatorDrefOf), so the name read here is the one the
    // program wrote -- `__neq__` -- and not the group the call is resolved in. The negation,
    // the null test, the declaring module's overloads and the reports all ask this; a named
    // call (`f(x)`, `add(a, b)`) says no.
    const std::string writtenGroup =
        gct->at(0)->type() == GCT::NodeKind::DREF ? gct->at(0)->name() : std::string();

    compile_graph_ptr_t targetGraph = nullptr;
    oper_idx_ptr_t targetOperator   = nullptr;
    FunctionType *targetFuncType    = nullptr;
    // The function value a call through a value stands on, before the call node is made: a
    // `static` call specializes its body (design principles 9.7).
    node_handle_t functionValueCallee = nullptr;
    std::vector<Argument> withInputs, normInputs;
    type_vec_t withInputTypes, normInputTypes;

    if (auto bound = boundWithArgs_.find(targetNode); bound != boundWithArgs_.end()) {
        if (genericDrefs_.contains(targetNode)) {
            // The `with` arguments belong to a generic function value (`let p = f<w>`); every
            // use of that value applies the same template to them, so they stay on the marker.
            withInputs = bound->second;
        } else {
            // Consumed by this call: a callee that is a value (`g<2>(x)` with `g` a variable) is
            // the same node at its next use, which must not find these arguments again.
            withInputs = std::move(bound->second);
            boundWithArgs_.erase(bound);
            boundWithCallee_.erase(targetNode);
        }
    }
    // Call results take the callee's current exit type (a recursive callee's
    // exit type is only final after its body is built), unless the node was
    // deliberately widened as a `var` binding (see visitVariNode).
    auto callResultType = [&](node_handle_t inputNode, Type *exitType) -> Type * {
        Type *recorded = nodeTypeOf(inputNode);
        if (exitType != nullptr && recorded != exitType && recorded == exitType->widened()) {
            return recorded;
        }
        return exitType;
    };
    auto callableValueType = [&](node_handle_t inputNode) -> Type * {
        if (nodeIsKind(inputNode, runtime::GCNodeKind::Func)) {
            auto callee = nodeGraphOf(inputNode)->funcTarget(inputNode);
            GUARD(callee != nullptr, "Compile FUNC node target is null.");
            return callResultType(inputNode, callee->funcType()->exitType());
        }
        if (nodeIsKind(inputNode, runtime::GCNodeKind::Oper)) {
            // An operator value's exit type is the one its resolved signature gives. A call a pass
            // wrote by URI alone records no signature here, and its value is the node's own type --
            // the answer every other non-call value gets below.
            const oper_idx_ptr_t *op = nodeGraphOf(inputNode)->operTarget(inputNode);
            if (op != nullptr) {
                return callResultType(inputNode, (*op)->funcType()->exitType());
            }
        }
        return nodeTypeOf(inputNode);
    };

    // A parameter that hands back nothing (`with <f: (item: int) => void>`) drops what the body of
    // the function standing at it gives: that body's last statement is a value nothing takes
    // (design principles 14.5). What says so is the parameter's type, not the place the argument
    // was written in: the element function of `foreach` reaches the operator that calls it through
    // the library's wrapper, where it is the wrapper's name and no longer the literal the program
    // wrote beside the wrapper's call, so the call of the wrapper is asked too. A body whose last
    // statement is an effect (a `println`, a write) gives no value and is left alone, as is the
    // graph of a value that is not a function.
    const auto rejectValueDroppedByParameter =
        [this](FunctionType *signature, const std::vector<Argument> &arguments) -> void {
        if (signature == nullptr) {
            return;
        }
        for (size_t i = 0; i < arguments.size() && i < signature->withTypesCount(); ++i) {
            Type *parameter = signature->withTypeAt(i);
            if (parameter == nullptr || parameter->code() != TypeCode::Function ||
                arguments[i].node == nullptr) {
                continue;
            }
            if (!isVoidGraphExitType(tt::as_ptr<FunctionType>(parameter)->exitType())) {
                continue;
            }
            if (const compile_graph_ptr_t body = functionValueGraphOf(arguments[i].node)) {
                rejectDiscardedValue(bodyKeyOf(body.get()));
            }
        }
    };

    FunctionType *argumentSignature =
        lambdaCalleeAfterArguments
            ? nullptr
            : signatureForArgumentContext(
                  targetNode,
                  gct->at(0)->type() == GCT::NodeKind::WITH ? gct->at(0)->size() - 1 : 0);
    // The type of the position the call stands in, aligned with the callee's result type, solves
    // the type variables that result mentions (design principles 7.1, 7.5).
    // Every variable the result
    // mentions — not only one that appears in the result alone — is solved here, and a parameter
    // that mentions one of them is a position with an expected type like any other: the
    // arguments are built with the substituted parameter, so `keep([1.0, 2.0], 2)` in an `f32[]`
    // position builds the array as an `f32[]` and a literal takes the type of that position
    // while it is made, as it does in a declaration, a return or a field. The variables the
    // arguments themselves determine are solved after they are built, as they were; a parameter
    // this leaves open gives its argument no expected type.
    //
    // A `void` position is not a requirement but the absence of one: a value written where nothing
    // is wanted is discarded (`let x = <call>` binds the value to a name and checks it against
    // nothing), so it solves no variable — `sum([1, 2, 3])` there is a `sum` of an `int[]`, not of
    // a `void[]`. A result-only variable solved from a discarded position would otherwise take
    // `void` as its type.
    type_bindings_t positionBindings;
    if (argumentSignature != nullptr && expectedResult != nullptr &&
        expectedResult->code() != TypeCode::Void && argumentSignature->hasExitType() &&
        containsTypeVar(argumentSignature)) {
        unifyTypeVars(argumentSignature->exitType(), expectedResult, positionBindings);
    }
    const auto parameterInPosition = [&](Type *parameter) -> Type * {
        if (parameter == nullptr || positionBindings.empty()) {
            return parameter;
        }
        Type *solved = substituteTypeVars(parameter, positionBindings);
        return containsTypeVar(solved) ? nullptr : solved;
    };
    // `v = e`: the value takes the type of the place it is written to, as inPlaceRebindingOf
    // already does for the forms it rewrites. The assignment's own signature follows the
    // place's type, so the call gives the value no expected type of its own; here only a
    // function type is handed on, for a lambda's unwritten parameter types (design principles
    // 7.9). Any other type leaves the value as it was.
    Type *assignedType = nullptr;
    // The declaration of a rest function, when this call names one: its arguments are expanded
    // into a body in place of the call, and no instance is made (inlineRestCall). A pack among the
    // `with` parameters is a pack like any other -- it stands for the `with` arguments given past
    // the fixed ones -- so a function that writes one is expanded the same way, and the body reads
    // the pack's own arguments as a compile-time tuple ( design
    // principles 6.4, 7.6).
    generic_template_ptr_t restTemplate;
    if (auto generic = genericDrefs_.find(targetNode);
        generic != genericDrefs_.end() && generic->second.one() != nullptr &&
        (generic->second.one()->funcType->hasRest() ||
         generic->second.one()->funcType->hasWithRest())) {
        restTemplate = generic->second.one();
    }
    const size_t restFixedCount = restTemplate != nullptr
                                      ? restTemplate->funcType->normTypesCount() -
                                            (restTemplate->funcType->hasRest() ? 1 : 0) -
                                            restTemplate->funcType->normConstasCount()
                                      : 0;
    const size_t restDeclaredCount =
        restTemplate != nullptr ? restTemplate->funcType->normTypesCount() : 0;
    // An ordinary argument may be written by name (`f(1, by: 2)`), and an ordinary parameter
    // may have a default (design principles 6.4). The name selects the parameter the value is
    // given to, so the expected type is that parameter's, not the position's: the written
    // order is only the order the call was written in.
    const auto *argumentNames = GCT::Tree::of(gct)->argumentNamesOf(gct);
    const auto normSlotOf     = [&](size_t written) -> size_t {
        if (argumentNames == nullptr || written >= argumentNames->size() ||
            !(*argumentNames)[written]) {
            return written;
        }
        if (argumentSignature != nullptr && argumentSignature->hasArgNames()) {
            const std::string &name = *(*argumentNames)[written];
            for (size_t i = 0; i < argumentSignature->normTypesCount(); ++i) {
                if (name == argumentSignature->argNameAt(argumentSignature->withTypesCount() + i)) {
                    return i;
                }
            }
        }
        return written;
    };
    for (size_t i = 1; i < gct->size(); i++) {
        const size_t slot = normSlotOf(i - 1);
        Type *wanted      = argumentSignature && slot < argumentSignature->normTypesCount()
                                ? argumentSignature->normTypeAt(slot)
                                : nullptr;
        if (restTemplate != nullptr) {
            // The declaration's own parameter, `constas` values included: a `constas` value is
            // written at its parameter's position like any other argument. The rest parameter
            // takes every argument after the fixed ones and gives them no expected type.
            const size_t at = i - 1;
            wanted = at < restDeclaredCount &&
                             (restTemplate->funcType->normIsConstasAt(at) || at < restFixedCount)
                         ? restTemplate->funcType->normTypeAt(at)
                         : nullptr;
        }
        if (isAssignment && i == 2 && assignedType != nullptr) {
            wanted = assignedType;
        }
        // The type variables the position solved are in the parameter now (design principles
        // 7.1, 7.5): a parameter that still mentions one gives its argument no expected type,
        // as it did.
        wanted = parameterInPosition(wanted);
        ExpectedValueScope argumentScope(
            expectedValueType_,
            wanted && !containsTypeVar(wanted) ? wanted : nullptr);
        if (gct->at(i)->type() == GCT::NodeKind::SPRD) {
            // `..e`: the elements are arguments of their own. The marker is last, so nothing
            // follows that could be mistaken for an element.
            if (i + 1 != gct->size()) {
                const GCT::node_ptr_t operand = gct->at(i)->at(0);
                diags_->of(SemanticDiag::RestArgumentNotLast)
                    .atOrigin(operand->origin() != 0 ? operand->origin() : gct->origin())
                    .commit(
                        operand->type() == GCT::NodeKind::DREF ? operand->name()
                                                               : std::string("expression"));
                throw BuildAbortException();
            }
            const GCT::node_ptr_t operand       = gct->at(i)->at(0);
            std::vector<node_handle_t> elements = expandRestArgument(
                operand,
                operand->type() == GCT::NodeKind::DREF ? operand->name()
                                                       : std::string("expression"),
                gct);
            for (const node_handle_t &element : elements) {
                normInputs.push_back({element, operand, std::nullopt});
            }
            continue;
        }
        // The receiver of a pipe whose value was taken apart is the value taken out.
        const bool pipeReceiver = i == 1 && pipe_ != nullptr && pipe_->call == gct;
        // A path handed where the parameter may be a `var` names its place here, once
        // (argumentPlaceOf): the value read now and the write-back after the call address the
        // same element. A pipe's receiver is built once for every overload it is tried with: its
        // place is made with it, and every later build takes the place it handed on.
        GCT::node_ptr_t argumentExpr = nullptr;
        if (!pipeReceiver) {
            argumentExpr = argumentPlaceOf(gct->at(i), gct, i);
        } else if (pipe_->replacement != nullptr) {
            argumentExpr = pipe_->replacement;
        } else {
            if (pipe_->receiver == nullptr) {
                pipe_->place = argumentPlaceOf(gct->at(i), gct, i);
            }
            argumentExpr = pipe_->place != nullptr ? pipe_->place : gct->at(i);
        }
        node_handle_t inputNode = nullptr;
        if (pipeReceiver && pipe_->receiver != nullptr) {
            inputNode = pipe_->receiver; // built once, before the overloads were asked
        } else {
            inputNode = visitOperand(argumentExpr, gct);
        }
        if (pipeReceiver && pipe_->receiver == nullptr) {
            pipe_->receiver = inputNode;
            if (asTagged(valueTypeOf(nodeTypeOf(inputNode))) != nullptr) {
                throw PipeTagged();
            }
        }
        const std::optional<std::string> name =
            argumentNames != nullptr && i - 1 < argumentNames->size() ? (*argumentNames)[i - 1]
                                                                      : std::nullopt;
        normInputs.push_back({inputNode, argumentExpr, name});
        if (isAssignment && i == 1) {
            Type *place = valueTypeOf(nodeTypeOf(inputNode));
            if (place != nullptr && place->code() == TypeCode::Function) {
                assignedType = place;
            }
        }
    }
    if (lambdaCalleeAfterArguments) {
        // A lambda that writes no parameter type takes the value of a tagged receiver out: it is
        // never the overload that takes the tagged value as it is.
        yieldToPipe(gct);
        FunctionTypeFactory parameters;
        for (const Argument &input : normInputs) {
            parameters.addNormArg("", valueTypeOf(nodeTypeOf(input.node)), false);
        }
        ExpectedValueScope calleeScope(expectedValueType_, parameters.buildOpen());
        any lambdaRes = visit(gct->at(0));
        targetNode    = valueNodeOf(lambdaRes);
    }
    // An ordinary argument may be written by name, and an ordinary parameter may have a
    // default (design principles 6.4): the same binding as the `with` arguments,
    // on the other parameter list. From here on an index into `normInputs` is an ordinary
    // parameter's index — the declaration's order, the one order everything below reads. A rest
    // call is expanded instead of bound: its parameters are read by position.
    if (restTemplate == nullptr) {
        bindArguments(normInputs, targetNode, gct, argumentSignature, false);
    } else if (argumentNames != nullptr) {
        const auto first =
            std::find_if(normInputs.begin(), normInputs.end(), [](const Argument &input) {
                return input.name.has_value();
            });
        if (first != normInputs.end()) {
            diags_->of(SemanticDiag::ParamArgumentCallee)
                .atOrigin(first->expr->origin())
                .commit(*first->name, gct->at(0)->toString());
            throw BuildAbortException();
        }
    }
    if (isDrefNode(targetNode)) {
        // An operator that declares it takes the position of its call at this many arguments
        // (CallSpec::callSiteAtArity; `error(kind, message)`: an error value records where it
        // was made, design principles 3.6) gets that position as one more, constant argument.
        const auto &drefTarget   = nodeGraphOf(targetNode)->drefTarget(targetNode);
        const auto takesCallSite = [&] {
            if (!std::holds_alternative<oper_group_ptr_t>(drefTarget)) {
                return false;
            }
            for (const auto &[uri, resolver] :
                 std::get<oper_group_ptr_t>(drefTarget)->resolvers()) {
                const auto *spec = camel::core::OperatorTable::instance().callSpec(uri);
                if (spec == nullptr || spec->callSiteAtArity < 0) {
                    continue;
                }
                // The node holds the callee and its ordinary arguments, so the arity is one less.
                const int arity = static_cast<int>(gct->size()) - 1;
                const int from  = spec->callSiteAtArityFrom >= 0 ? spec->callSiteAtArityFrom
                                                                 : spec->callSiteAtArity;
                if (arity >= from && arity <= spec->callSiteAtArity) {
                    return true;
                }
            }
            return false;
        };
        if (takesCallSite()) {
            // The position the value records is the whole call expression: `error(k, m)`, and
            // `x->error(m)` written as a pipeline, which is the same call (design principles
            // 6.4, 3.6). The call node's own span is its argument list, so the callee and the
            // arguments together are the expression.
            const camel::source::origin_id_t where = expressionPositionOf(gct);
            node_handle_t location                 = currGraph_->addStaticDataNode(
                tt::as_shared<Data>(std::make_shared<StringData>(sourceLocationOf(where))));
            registerNodeOrigin(context_, location, gct, "gir.data");
            // A declaration states the position as a parameter default (`place: string = ''`,
            // `message: string = ''`), so the binding above may already have put the
            // declaration's default where the call wrote no argument. The position the call
            // records is that slot's value when the call wrote less than the declaration takes:
            // it replaces the default, and is one more argument only when no default filled it.
            const size_t written = gct->size() - 1;
            if (normInputs.size() > written) {
                normInputs[written] = {location, gct, std::nullopt};
            } else {
                normInputs.push_back({location, gct, std::nullopt});
            }
        }
    }
    // The with-form of a slice operator (design principles 7.4): `xs->slice<axis, start, end>` and
    // `<axis, start, end, step>` are the slice node the subscript and the function form build,
    // whose words after the value are the axis, the two bounds and the step. The with-arguments
    // become those ordinary words with the declaration's defaults filled at the positions the call
    // left out (`start`/`end` null, `step` 1), so there is one node and one rule for every consumer
    // of it (its derivative, its checks, its lowering), and a call that writes fewer words meets
    // the same five-word node as the one that writes them all. The call is a slice because an
    // operator it resolves to states that subscript form, not because its group is named.
    if (isDrefNode(targetNode)) {
        const auto &sliceTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
        if (std::holds_alternative<oper_group_ptr_t>(sliceTarget) &&
            groupHasSubscriptForm(
                std::get<oper_group_ptr_t>(sliceTarget),
                camel::ops::SubscriptForm::Slice) &&
            normInputs.size() == 1 && !withInputs.empty() && withInputs.size() <= 4) {
            const auto &sliceRules = std::get<oper_group_ptr_t>(sliceTarget)->resolvers();
            // The declaration the slice rule implements states the `with` defaults
            // (`stdlib/prelude.cml` writes `start`/`end` null and `step` 1), and the rule carries
            // that declaration's written signature, the one its defaults are registered under. The
            // selection names the declaration when it selected one; a group whose rules carry no
            // declaration (`__slice__`'s own rules) has no defaults to fill here.
            FunctionType *sliceDeclaration = nullptr;
            const auto carriedByRule       = [&](const FunctionType *candidate) {
                return candidate != nullptr &&
                       std::any_of(sliceRules.begin(), sliceRules.end(), [&](const auto &entry) {
                           return entry.second != nullptr &&
                                  entry.second->graftedSignature() == candidate;
                       });
            };
            bool carriedByRecord = false;
            if (const GCT::TypedTree::TypedNode *record = typedRecordOf(gct);
                record != nullptr && record->resolution != nullptr &&
                carriedByRule(record->resolution->selectedSourceSignature)) {
                carriedByRecord = true;
                sliceDeclaration =
                    const_cast<FunctionType *>(record->resolution->selectedSourceSignature);
            }
            if (sliceDeclaration == nullptr) {
                for (const auto &[uri, resolver] : sliceRules) {
                    (void)uri;
                    FunctionType *grafted =
                        resolver != nullptr ? resolver->graftedSignature() : nullptr;
                    if (grafted != nullptr && defaults_.find(grafted) != defaults_.end()) {
                        sliceDeclaration = grafted;
                        break;
                    }
                }
            }
            // A named `with` argument stands at a parameter the declaration's own signature would
            // name; the group's signature names none, so a named argument is not put in the
            // declaration's order and the call stays as written.
            const bool positional =
                std::none_of(withInputs.begin(), withInputs.end(), [](const Argument &word) {
                    return word.name.has_value();
                });
            if (sliceDeclaration != nullptr && positional &&
                completeWithFor(sliceDeclaration, sliceDeclaration, withInputs, withInputTypes)) {
                for (const Argument &word : withInputs) {
                    normInputs.push_back({word.node, word.expr, std::nullopt});
                }
                withInputs.clear();
                withInputTypes.clear();
            }
        }
    }
    // The one place the ordinary argument types are built: from the bound nodes, in the
    // declaration's order. A binding that fills a default puts the declaration's own static
    // node there, so the type is the parameter's, and nothing here reads the written order.
    {
        normInputTypes.clear();
        normInputTypes.reserve(normInputs.size());
        for (const Argument &input : normInputs) {
            normInputTypes.push_back(valueTypeOf(callableValueType(input.node)));
        }
    }
    // `v = e` where `v` is a `T?` or a `T!`: the value enters the place's type as it enters a
    // declaration's and a parameter's (design principles 3.7, one relation: entersImplicitly).
    if (isAssignment && normInputs.size() == 2 && normInputTypes.size() == 2) {
        Type *place = normInputTypes[0];
        if (asTagged(place) != nullptr && !place->equals(normInputTypes[1]) &&
            entersImplicitly(place, normInputTypes[1])) {
            if (node_handle_t entered = checkValue(normInputs[1].node, place, normInputs[1].expr)) {
                normInputs[1].node = entered;
                normInputTypes[1]  = place;
            }
        }
    }
    // A variable passed to a `var` parameter is the variable's cell, and the callee's port holds
    // `cell` of what the parameter declares. The cell is written through every reference to it
    // (TupleType::assignableFrom), so its content type must be the parameter's: the argument is
    // accepted only when each content type accepts the other's values, and a pair that is not
    // one type is handed over as the parameter's cell (passArgument), which is the same box
    // (TupleType::castSafetyFrom). The parameter's type is a type of its own (an array with its
    // element type written, `T[..]` for a generic head), so there is no wider spelling of the
    // same value to hand the cell here.

    // A `with` argument may be written by name, and a `with` parameter may have a default
    // (design principles 6.4). The binding puts the arguments in the declaration's order and
    // fills the parameters the call leaves out, so that from here on an index into
    // `withInputs` is a `with` parameter's index. That is the one order everything below
    // reads: `parameterOf(i)` is the i-th `with` parameter, the deferred argument at `i` is
    // typed by that parameter, and `withInputTypes` is built from the same list once, at its
    // own place, after the deferred arguments have their nodes (the typing defers to the
    // call). A default is a static node the declaration already computed: it is in place
    // here and is never deferred.
    bindArguments(withInputs, targetNode, gct, argumentSignature, true);

    // A with-argument whose parameter still had type variables when the callee was visited was
    // left for this point (visitWithNode): the ordinary arguments are typed now, so the
    // signature's variables have their types. `fold<(a, b) => a + b, 0>`: the element type
    // comes from the array and the accumulator type from the position the call stands at. A
    // variable that nothing binds stays open, and the argument is built without an expected
    // type, as it was before.

    // A function type is a usable expected type for a lambda when its parameters are
    // concrete; a type variable in its result says nothing and the body decides (the
    // completion the type-checking stage records). Any other type must be concrete.
    const auto usableExpected = [](Type *wanted) {
        if (wanted == nullptr) {
            return false;
        }
        if (wanted->code() != TypeCode::Function) {
            return !containsTypeVar(wanted);
        }
        const auto *funcType = tt::as_ptr<FunctionType>(wanted);
        for (size_t p = 0; p < funcType->withTypesCount(); ++p) {
            if (containsTypeVar(funcType->withTypeAt(p))) {
                return false;
            }
        }
        for (size_t p = 0; p < funcType->normTypesCount(); ++p) {
            if (containsTypeVar(funcType->normTypeAt(p))) {
                return false;
            }
        }
        return true;
    };
    // A `with` parameter of a generic call is read from the signature the checker selected for
    // the call's record, not fitted here a second time. The record's signature is already
    // substituted with the bindings the arguments, the `with` values and the position gave.
    const auto genericWithParameterAt = [&](size_t index, bool requireUsable = true) -> Type * {
        const GCT::TypedTree::TypedNode *record = typedRecordOf(gct);
        const FunctionType *selected = record != nullptr ? record->selected.signature : nullptr;
        if (selected == nullptr || index >= selected->withTypesCount()) {
            return nullptr;
        }
        // The record is the declaration's selection: its signature still names the type variables
        // of the generic body this call stands in. The instance being built binds them, and a
        // parameter written with a type function (`fold`'s `FoldItem<T>`) is the type they make.
        Type *candidate = boundType(selected->withTypeAt(index));
        candidate       = camel::core::type::expandTypePacks(candidate);
        return !requireUsable || usableExpected(candidate) ? candidate : nullptr;
    };

    bool hasDeferredWith = false;
    for (const Argument &input : withInputs) {
        hasDeferredWith = hasDeferredWith || input.node == nullptr;
    }
    if (hasDeferredWith) {
        type_bindings_t bindings;
        if (argumentSignature != nullptr) {
            for (size_t i = 0; i < normInputTypes.size() && i < argumentSignature->normTypesCount();
                 ++i) {
                unifyTypeVars(argumentSignature->normTypeAt(i), normInputTypes[i], bindings);
            }
            // The type of the position the call stands at is one more source for a variable the
            // arguments left open, but a position that takes the value by putting it into the
            // form does not say which of the two forms the value has (design principles 3.7,
            // 7.2, `determinedByPosition`). `let v: int? = [1, 2]->fold<(a: int, b: int):
            // int => a + b, 0>` stands in an `int?` position and the reduction is an `int`, put
            // into the form there; reading the position as the result type made the deferred
            // initial value an `int?` too (`(a: int, b: int) => int, int?`), and the call was
            // refused as a whole with `SemanticDiag::NoMatchingFunction` even though every
            // argument the program wrote is an `int`. A signature whose own exit type is
            // already `T?` keeps the whole position: the form is the call's, not the position's.
            if (expectedResult != nullptr && argumentSignature->hasExitType() &&
                asTagged(argumentSignature->exitType()) == nullptr) {
                unifyTypeVars(
                    argumentSignature->exitType(),
                    determinedByPosition(expectedResult),
                    bindings);
            }
        }
        // `i` is a `with` parameter's index: the binding above put `withInputs` in the
        // declaration's order, so the argument at `i` is the value for parameter `i`.
        const auto parameterOf = [&](size_t i) -> Type * {
            return argumentSignature != nullptr && i < argumentSignature->withTypesCount()
                       ? argumentSignature->withTypeAt(i)
                       : nullptr;
        };
        // The entry the call reaches decides this position's `with` parameter. The checker
        // resolved the call and left the selected signature on the node's record; read the
        // parameter from that signature and never fit entries here.
        const auto withParameterFromRecord = [&](size_t index,
                                                 bool requireUsable = true) -> Type * {
            if (genericDrefs_.contains(targetNode)) {
                return genericWithParameterAt(index, requireUsable);
            }
            const GCT::TypedTree::TypedNode *record = typedRecordOf(gct);
            const FunctionType *selected = record != nullptr ? record->selected.signature : nullptr;
            if (selected == nullptr || index >= selected->withTypesCount()) {
                return nullptr;
            }
            Type *candidate = selected->withTypeAt(index);
            candidate       = camel::core::type::expandTypePacks(candidate);
            return !requireUsable || usableExpected(candidate) ? candidate : nullptr;
        };
        // A `with` value the call had already built before this point (the initial value of
        // `fold<T(0)>`, a value typed while binding the arguments) binds a variable the record's
        // own signature still leaves open. Its type is the value's; read the pattern from the
        // selected signature and unify, as the deferred values do below.
        for (size_t i = 0; i < withInputs.size(); ++i) {
            if (withInputs[i].node == nullptr) {
                continue;
            }
            Type *valueType = nodeTypeOf(withInputs[i].node);
            if (valueType == nullptr) {
                continue;
            }
            if (Type *pattern = withParameterFromRecord(i, false); pattern != nullptr) {
                unifyTypeVars(pattern, valueType, bindings);
            }
        }
        // A value that is not a function (the initial value of a reduction, a shape literal)
        // can be built before the function is: its own type binds the variables the signature
        // still leaves open (`fold<(a, b) => a + b, 0>` with nothing else fixing the
        // accumulator type takes it from the `0`). Then the functions follow, with their
        // parameter types known.
        for (const bool functionsPass : {false, true}) {
            for (size_t i = 0; i < withInputs.size(); ++i) {
                if (withInputs[i].node != nullptr) {
                    continue;
                }
                Type *pattern = parameterOf(i);
                Type *wanted = pattern != nullptr ? substituteTypeVars(pattern, bindings) : nullptr;
                wanted        = camel::core::type::expandTypePacks(wanted);
                if (!usableExpected(wanted)) {
                    // The signature's own answer names a variable nothing here binds: the entry
                    // the checker selected may still declare this parameter concretely, or leave
                    // it open for the value being built to bind (`fold`'s accumulator from its
                    // initial value). Keep the pattern either way so the unification below can
                    // fill what the position still lacks.
                    if (Type *selected = withParameterFromRecord(i, false); selected != nullptr) {
                        pattern = selected;
                        wanted  = camel::core::type::expandTypePacks(
                            substituteTypeVars(selected, bindings));
                    }
                }
                const bool isFunction = wanted != nullptr && wanted->code() == TypeCode::Function;
                if (isFunction != functionsPass) {
                    continue;
                }
                const bool usable        = usableExpected(wanted);
                const size_t diagsBefore = diags_->count();
                try {
                    withInputs[i].node =
                        visitInPosition(withInputs[i].expr, usable ? wanted : nullptr);
                } catch (const BuildAbortException &) {
                    throw;
                }
                if (!usable && pattern != nullptr) {
                    // The value's own type is what this position gives the variables: an `int`
                    // literal makes the accumulator an `int`, and the lambda takes that type.
                    unifyTypeVars(pattern, valueTypeOf(nodeTypeOf(withInputs[i].node)), bindings);
                }
            }
        }
    }
    // The one place the call's `with` types are built: from the nodes, in the declaration's
    // order the binding put them in, after the deferred arguments above have theirs.
    for (const Argument &input : withInputs) {
        withInputTypes.push_back(valueTypeOf(nodeTypeOf(input.node)));
    }
    // A `with` parameter declared `var` takes the caller's variable too (design principles 6.4,
    // 3.5), and the reading above applies here as well: the cell is written through every
    // reference to it, and the declared parameter type is the type of what the callee may store.
    // A cell whose content the parameter cannot take is left alone: the ordinary report refuses
    // the call.

    // An argument that is still a name without a single function value (several overloads, or
    // an operator whose signature is not one function type). Where the callee has one known
    // signature and its parameter there is a function type, the overload with exactly that
    // type is the argument. Anywhere else the name has no value: passing it on as
    // a value of type void would end in "No matching function ... <void>" or, when the
    // callee takes anything (`println(println)`), in an internal error about a live DREF.
    {
        FunctionType *knownCalleeType = nullptr;
        // A resource-generic template has no type variables of its own: its declared signature is
        // the concrete function it expects at each position, so it can settle an overloaded or
        // generic argument by that signature exactly as an ordinary callee does. The per-resource
        // instance is still built at the call; only the argument positions are read here.
        bool resourceCallee = false;
        if (const auto genericCallee = genericDrefs_.find(targetNode);
            genericCallee != genericDrefs_.end()) {
            const auto &group = genericCallee->second;
            if (group.group() != nullptr && group.group()->size() == 1) {
                const generic_template_ptr_t &tmpl = group.one();
                if (tmpl != nullptr && tmpl->decl != nullptr &&
                    camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
                    knownCalleeType = tmpl->funcType;
                    resourceCallee  = true;
                }
            }
        }
        if (knownCalleeType == nullptr && !genericDrefs_.contains(targetNode)) {
            if (isDrefNode(targetNode)) {
                const auto &drefTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
                if (std::holds_alternative<graph_vec_ptr_t>(drefTarget)) {
                    auto graphs = asCompileGraphVec(drefTarget);
                    if (graphs && graphs->size() == 1 &&
                        !decoratedOf_.contains(graphs->front().get())) {
                        knownCalleeType = graphs->front()->funcType();
                    }
                }
            } else if (
                Type *type = nodeTypeOf(targetNode);
                type != nullptr && type->code() == TypeCode::Function) {
                knownCalleeType = tt::as_ptr<FunctionType>(type);
            }
        }
        const auto nameOf = [](const GCT::node_ptr_t &expr) -> std::string {
            GCT::node_ptr_t at = expr;
            while (at && at->type() == GCT::NodeKind::WITH && at->size() > 0) {
                at = at->at(0);
            }
            return at && at->type() == GCT::NodeKind::DREF ? at->name() : std::string("the name");
        };
        // A with-argument of a rest call that names a generic function or a set of overloads
        // has no single function value: the expansion resolves it per call in the body
        // (inlineRestCall; `tree_map<twice>`, `tree_map<bump>`). Let it stay a name.
        const auto callableName = [&](node_handle_t node) {
            if (boundWithArgs_.contains(node)) {
                return false;
            }
            if (!isDrefNode(node)) {
                return false;
            }
            if (genericDrefs_.contains(node)) {
                return true;
            }
            const auto &target = nodeGraphOf(node)->drefTarget(node);
            if (std::holds_alternative<graph_vec_ptr_t>(target)) {
                auto graphs = asCompileGraphVec(target);
                return graphs && graphs->size() != 1;
            }
            if (std::holds_alternative<oper_group_ptr_t>(target)) {
                const auto &ops = std::get<oper_group_ptr_t>(target);
                return ops->resolvers().size() != 1 ||
                       ops->resolvers().front().second->fixedSignature() == nullptr;
            }
            return false;
        };
        const auto settle = [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
            for (size_t i = 0; i < inputs.size(); ++i) {
                node_handle_t node = inputs[i].node;
                if (node == nullptr) {
                    continue;
                }
                if (!isDrefNode(node)) {
                    // The argument already is the function value of a declaration (`apply(scale,
                    // 5)`): named at a function-typed position, the declaration's value is the one
                    // of the position's type, its leftover parameters filled from the
                    // declaration's written defaults (expressions 6.1).
                    Type *position = nullptr;
                    if (knownCalleeType != nullptr) {
                        const size_t count = with ? knownCalleeType->withTypesCount()
                                                  : knownCalleeType->normTypesCount();
                        if (i < count) {
                            position = with ? knownCalleeType->withTypeAt(i)
                                            : knownCalleeType->normTypeAt(i);
                        }
                    }
                    if (position == nullptr && with && genericDrefs_.contains(targetNode)) {
                        position = genericWithParameterAt(i);
                    }
                    if (position != nullptr && position->code() == TypeCode::Function) {
                        if (node_handle_t filled = fillValueFromRecord(node, inputs[i].expr)) {
                            inputs[i].node = filled;
                            types[i]       = valueTypeOf(nodeTypeOf(filled));
                        } else {
                            rejectFillWithoutDefault(inputs[i].expr);
                        }
                    }
                    continue;
                }
                if (with && restTemplate != nullptr && callableName(node)) {
                    continue;
                }
                if (genericDrefs_.contains(node)) {
                    // The name of a generic function (design principles 7.5). A callee
                    // with one known signature says which function it expects; a generic
                    // callee solves for it with its other arguments (resolveGenericCall);
                    // an operator tries the instances its other arguments suggest
                    // (settleGenericOperatorArguments). Any other callee says nothing.
                    const bool later = (genericDrefs_.contains(targetNode) && !resourceCallee) ||
                                       (isDrefNode(targetNode) &&
                                        std::holds_alternative<oper_group_ptr_t>(
                                            nodeGraphOf(targetNode)->drefTarget(targetNode)));
                    if (later) {
                        continue;
                    }
                    Type *wanted = nullptr;
                    if (knownCalleeType != nullptr) {
                        const size_t count = with ? knownCalleeType->withTypesCount()
                                                  : knownCalleeType->normTypesCount();
                        if (i < count) {
                            wanted = with ? knownCalleeType->withTypeAt(i)
                                          : knownCalleeType->normTypeAt(i);
                        }
                    }
                    inputs[i].node = genericValueFor(node, wanted, inputs[i].expr);
                    types[i]       = valueTypeOf(nodeTypeOf(inputs[i].node));
                    continue;
                }
                Type *expected = nullptr;
                if (knownCalleeType != nullptr) {
                    const size_t count = with ? knownCalleeType->withTypesCount()
                                              : knownCalleeType->normTypesCount();
                    if (i < count) {
                        expected =
                            with ? knownCalleeType->withTypeAt(i) : knownCalleeType->normTypeAt(i);
                    }
                }
                // A callee that is several generic functions expects the function type the template
                // the ordinary arguments select gives the position: the same reading a lambda
                // there takes its parameter types from.
                if (expected == nullptr && with && genericDrefs_.contains(targetNode)) {
                    expected = genericWithParameterAt(i);
                }
                node_handle_t chosen{};
                if (boundWithArgs_.contains(node)) {
                    // `apply(scale<2>, x)`: the partial application the parameter asks for.
                    chosen = partialApplicationOf(node, inputs[i].expr);
                }
                if (chosen == nullptr && expected != nullptr &&
                    expected->code() == TypeCode::Function) {
                    chosen =
                        overloadValueFor(node, tt::as_ptr<FunctionType>(expected), inputs[i].expr);
                    if (chosen == nullptr) {
                        // The position's type leaves out trailing parameters the declaration does
                        // not default: the record names the parameter it cannot fill.
                        rejectFillWithoutDefault(inputs[i].expr);
                    }
                }
                if (chosen == nullptr && !boundWithArgs_.contains(node) && isDrefNode(targetNode) &&
                    !genericDrefs_.contains(targetNode) &&
                    std::holds_alternative<oper_group_ptr_t>(
                        nodeGraphOf(targetNode)->drefTarget(targetNode))) {
                    // A built-in operator cannot say which function it expects: it is asked
                    // about each function the name stands for
                    // (settleGenericOperatorArguments).
                    continue;
                }
                if (chosen == nullptr) {
                    rejectNameWithoutValue(node, nameOf(inputs[i].expr), inputs[i].expr);
                }
                inputs[i].node = chosen;
                types[i]       = valueTypeOf(nodeTypeOf(chosen));
            }
        };
        settle(withInputs, withInputTypes, true);
        settle(normInputs, normInputTypes, false);
    }

    // Design principles 3.7: an argument enters a `T?` / `T!` parameter by itself, `null`
    // too, and `[]` takes the element type of its parameter. A callee is first tried with the
    // argument types as they are, so that among overloads an exact match wins (`f(5)` with
    // `f(x: int)` and `f(x: int?)`); then with every argument that enters its parameter
    // counted as having the parameter's type. The CASTs are added once the callee is known
    // (enterParameters below).
    // A third pass knows one entrance that is not in the type relation: an array in a stream
    // position is the stream it is read as (design principles 5.4; docs/reference/streams.cn.md 2).
    // It runs only when the first two passes find no candidate, so an array value still chooses an
    // array overload before its stream reading is considered.
    // DESIGN-QUESTION(entering-operator-args): operators are not tried this way. Their
    // parameter types are computed from the arguments by C++ resolvers, so there is no
    // target type before a resolver has accepted the arguments (`append(xs, 5)` with
    // `xs: (int?)[]` still needs `5 as int?`, and `len([])` keeps `[]` without an element
    // type). The alternative is to let a resolver name the type it would accept.
    const auto enteringTypes = [&](FunctionType *funcType,
                                   const std::vector<Argument> &inputs,
                                   const type_vec_t &types,
                                   bool with,
                                   bool streamsEnter) {
        type_vec_t entered = types;
        const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
        for (size_t i = 0; i < entered.size() && i < count; ++i) {
            Type *param      = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
            const bool isVar = with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
            const bool hasInput = i < inputs.size();
            // The entering order and the type rules are shared with the checking stage; the
            // readings that still need the graph node go through these callbacks.
            GCT::EnteringEvidence evidence;
            if (hasInput) {
                evidence.literalValue    = [&]() { return literalValueOfExpr(inputs[i].expr); };
                evidence.compositeEnters = [&](Type *wanted, Type *) {
                    return compositeLiteralEntersIn(inputs[i].node, wanted, inputs[i].expr);
                };
            }
            evidence.rangeEnters = [&](Type *wanted, Type *current) {
                return rangeEntersArray(wanted, current);
            };
            evidence.rangeArrayType = [&]() { return rangeArrayType(); };
            if (hasInput) {
                evidence.streamElementEnters = [&](Type *element) {
                    return compositeLiteralEntersIn(
                        inputs[i].node,
                        ArrayType::create(element),
                        inputs[i].expr);
                };
            }
            entered[i] =
                GCT::enteringArgumentType(param, entered[i], isVar, with, streamsEnter, evidence);
        }
        return entered;
    };
    // The argument types a candidate is read against: a headed block's own value states the type
    // its position writes (design `docs/design/graph-editing/edit.cn.md` 1), so this
    // argument is read as its parameter's own type -- a declaration, not a value entering the
    // type. Only the block's mark says so: every other argument is the type it was written
    // with, compared exactly as before, and the value is not converted (the call builder states
    // the type on the node once a candidate is chosen).
    const auto declaredArgumentTypes =
        [&](FunctionType *funcType, std::vector<Argument> &inputs, type_vec_t types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < types.size() && i < count && i < inputs.size(); ++i) {
                Type *param = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                types[i]    = GCT::declaredArgumentType(param, types[i], inputs[i].expr);
            }
            return types;
        };
    const auto accepts = [&](FunctionType *funcType, bool entering, bool streamsEnter) {
        StaticFuncTypeResolver resolver(funcType);
        // The untyped null a declaration keeps for a dependent default is taken by the nullable
        // parameter the call leaves out, even when that parameter's payload is a deferred type
        // (`Match<rules>`): the entrance is checked here against the optional form itself and
        // does not read the payload the null is no value of.
        type_vec_t withForMatch = withInputTypes;
        if (entering) {
            for (size_t i = 0; i < withForMatch.size() && i < funcType->withTypesCount(); ++i) {
                // The declaration's omitted default is a static `null`: its node keeps the type
                // `void` until a candidate says which optional form takes it.
                const bool nullDefault =
                    i < withInputs.size() && withInputs[i].expr != nullptr &&
                    withInputs[i].expr->type() == GCT::NodeKind::DATA &&
                    withInputs[i].expr->data() != nullptr &&
                    withInputs[i].expr->data()->type() != nullptr &&
                    withInputs[i].expr->data()->type()->code() == TypeCode::Void;
                if ((withForMatch[i] == nullptr || withForMatch[i]->code() == TypeCode::Void ||
                     nullDefault) &&
                    asNullable(funcType->withTypeAt(i)) != nullptr) {
                    withForMatch[i] = funcType->withTypeAt(i);
                }
            }
        }
        if (!entering) {
            return resolver
                .resolve(
                    declaredArgumentTypes(funcType, withInputs, withForMatch, true),
                    declaredArgumentTypes(funcType, normInputs, normInputTypes, false))
                .has_value();
        }
        return resolver
            .resolve(
                declaredArgumentTypes(
                    funcType,
                    withInputs,
                    enteringTypes(funcType, withInputs, withForMatch, true, streamsEnter),
                    true),
                declaredArgumentTypes(
                    funcType,
                    normInputs,
                    enteringTypes(funcType, normInputs, normInputTypes, false, streamsEnter),
                    false))
            .has_value();
    };
    // The node a call links for one argument. A conversion that puts the value into its
    // parameter's form belongs on this node.
    const auto linkedNode = [](Argument &input) -> node_handle_t & { return input.node; };
    // The dimension names a call binds (design principles 7.4), remembered for the shape check of
    // the returned value below.
    ExtentValues dimValues;
    ExtentPacks dimPacks;
    const auto enterParameters = [&](FunctionType *funcType) {
        // The parameter types may write their extents over names the signature binds, e.g.
        // `func f(x: f32[n], y: f32[n])`. Bind each name
        // from every argument whose extent is statically known; what the arguments leave open is
        // checked when the call runs, by passing the argument through the language's shape check
        // (`:op/refine_extent`, `refineExtentNodeOf`) to the refined parameter type. Nothing here
        // depends on the values at runtime, and no second instance of the function is built.
        struct NamedExtentArg {
            Argument *input;
            type_vec_t *types;
            size_t index;
            Type *param;
            Type *actual;
        };
        std::vector<NamedExtentArg> namedArgs;
        const auto bindNamedExtents =
            [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
                const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
                for (size_t i = 0; i < inputs.size() && i < count; ++i) {
                    const bool isVar = with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
                    Type *param      = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                    if (isVar || param == nullptr || types[i] == nullptr) {
                        continue;
                    }
                    // Whether the parameter states dimension names (or a pack name) is the
                    // type's answer, not a module type's: the core array type and a module
                    // type are both bound the same way here.
                    std::vector<ExtentForm> forms;
                    if (!param->extentForms(forms)) {
                        continue;
                    }
                    bool hasNames = !param->packName().empty();
                    for (const ExtentForm &form : forms) {
                        hasNames |= form.hasNames();
                    }
                    if (!hasNames) {
                        continue;
                    }
                    const size_t nameIndex  = (with ? 0 : funcType->withTypesCount()) + i;
                    const std::string label = nameIndex < funcType->argNamesCount()
                                                  ? std::string(funcType->argNameAt(nameIndex))
                                                  : std::to_string(i + 1);
                    std::string mismatch;
                    const ExtentBinding binding =
                        bindExtents(param, types[i], dimValues, dimPacks, mismatch);
                    if (binding == ExtentBinding::NotDimensioned) {
                        continue;
                    }
                    if (binding == ExtentBinding::Mismatch) {
                        diags_->of(SemanticDiag::DimensionMismatch)
                            .atOrigin(inputs[i].expr->origin())
                            .commit(
                                "Argument " + label,
                                mismatch,
                                "the dimensions the earlier arguments bound do not allow it");
                        throw BuildAbortException();
                    }
                    namedArgs.push_back({&inputs[i], &types, i, param, types[i]});
                }
            };
        bindNamedExtents(withInputs, withInputTypes, true);
        bindNamedExtents(normInputs, normInputTypes, false);
        for (const NamedExtentArg &arg : namedArgs) {
            Type *refined = const_cast<Type *>(arg.param->withExtentValues(dimValues, dimPacks));
            if (refined == nullptr || refined == arg.param || refined->equals(arg.param)) {
                continue;
            }
            if (refined->assignableFrom(arg.actual)) {
                (*arg.types)[arg.index] = refined;
                continue;
            }
            if (refined->castSafetyFrom(arg.actual) == CastSafety::Forbidden) {
                continue;
            }
            // The two static types do not contradict each other and are not the same type: what is
            // left is the shape of the value, which only the value answers. The argument goes
            // through the language's shape check -- the check `as` makes, as its own operator and
            // not as a conversion the program wrote (design principles 7.4,
            // `Builder::refineExtentNodeOf`). This check is not a conversion either: it is its own
            // shape check, an operator that may fault, which is why a program
            // that declares `f32[n - w + 1]` and is called with `f32[6]` compiles and fails at the
            // call when the value does not have that shape.
            node_handle_t &refinedArg = linkedNode(*arg.input);
            refinedArg                = refineExtentNodeOf(refinedArg, refined, arg.input->expr);
            (*arg.types)[arg.index] = refined;
        }
        const auto enter = [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < inputs.size() && i < count; ++i) {
                Type *param      = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                const bool isVar = with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
                // A headed block's own value states the type its position writes (design
                // `docs/design/graph-editing/edit.cn.md` 1): the block is where the
                // declaration is written, and the commit is what keeps it. So the type is declared
                // on that node and this one conversion is skipped -- the value is not converted
                // into the type, and no other argument is matched any differently. The only thing
                // this branch reads is the block's own mark: a value that is not a headed block's
                // value never takes it, whatever its type.
                if (param != nullptr && param != types[i] &&
                    GCT::Tree::of(inputs[i].expr)->isBlockValue(inputs[i].expr)) {
                    node_handle_t &declared = linkedNode(inputs[i]);
                    setNodeType(declared, param);
                    types[i] = param;
                    continue;
                }
                if (isVar || param == nullptr || containsTypeVar(param) ||
                    (param->assignableFrom(types[i]) && !isRankZeroEdge(param, types[i]))) {
                    continue;
                }
                // A default `null` for a dependent parameter stays the untyped null it is: the
                // call did not settle the rule set, so the parameter's `Match<rules>` is still a
                // deferred type and must not become the type of a runtime slot. The nullable
                // form takes the untyped null as it stands.
                if (types[i] != nullptr && types[i]->code() == TypeCode::Void &&
                    asNullable(param) != nullptr && containsDeferredMatch(param)) {
                    continue;
                }
                node_handle_t &linked = linkedNode(inputs[i]);
                if (node_handle_t entered = checkValue(linked, param, inputs[i].expr)) {
                    linked   = entered;
                    types[i] = param;
                }
            }
        };
        enter(withInputs, withInputTypes, true);
        enter(normInputs, normInputTypes, false);
    };

    // A call of a decorated function calls the function its decorators returned, so the
    // arguments are checked against that function's parameters (they were not checked at
    // all: a float passed where the decorated function takes an int was read as an int).
    const auto callDecorated = [&](const compile_graph_ptr_t &decoratedGraph) {
        node_handle_t decoratorInvoke = lowerDecoratedGraphValue(decoratedGraph, gct);
        // The node `lowerDecoratedGraphValue` returns is a call of the decorated graph, stamped
        // with that graph's exit type, and that function refuses the graph whose exit type is not
        // a function before it creates the node
        // (`builder_annotated_blocks.cpp#Builder::lowerDecoratedGraphValue`). So the type here is a
        // function by that refusal, and the check states it where the cast spends it: a decorator
        // that answers something else is a program the builder has already reported, never a
        // value that reaches this line.
        Type *decoratorValueType = nodeTypeOf(decoratorInvoke);
        GUARD(
            decoratorValueType != nullptr && decoratorValueType->code() == TypeCode::Function,
            "The value a decorator's invocation answers must be a function.");
        FunctionType *factoryType = tt::as_ptr<FunctionType>(decoratorValueType);
        if (!accepts(factoryType, false, false) && !accepts(factoryType, true, false)) {
            yieldToPipe(gct);
            reportConversionGaps(
                {{std::string(), factoryType}},
                withInputs,
                normInputs,
                withInputTypes,
                normInputTypes,
                gct);
            diags_->of(SemanticDiag::ArgumentsMismatch)
                .atOrigin(gct->origin())
                .commit(
                    factoryType->toString(),
                    std::format(
                        "<{}> ({})",
                        strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                        strutil::join(normInputTypes, ", ", [](Type *t) {
                            return t->toString();
                        })));
            throw BuildAbortException();
        }
        targetNode = addCallSite(currGraph_, factoryType->loweredExitType());
        linkNodes(LinkType::With, decoratorInvoke, targetNode);
        // The call is written in the program: it is located where it is written, not where
        // the function's decorators left it.
        registerCallExpressionOrigin(context_, targetNode, gct, "gir.link.call");
        targetFuncType = factoryType;
    };

    // Design principles 7.7: an instance also uses the operators of the module that declares
    // the operand's type, so a module can offer its type and its operators together. The types
    // of the instance are concrete now, and the set is built from them, so an overload found
    // both there and through an import of this module stays one candidate.
    oper_group_ptr_t calleeGroup;
    if (isDrefNode(targetNode)) {
        const auto &drefTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
        if (std::holds_alternative<oper_group_ptr_t>(drefTarget)) {
            const auto &ops = std::get<oper_group_ptr_t>(drefTarget);
            // The rules of that group are half of the name's overload set below (design
            // principles 9.4), so the set is asked with them: the same question the group's own
            // path asks, asked once, and a name gathered as a set beside a group is never judged
            // by its bodies alone.
            calleeGroup = ops;
            addDeclaringModuleOverloads(
                targetNode,
                ops->name(),
                withInputTypes,
                normInputTypes,
                writtenGroup);
        }
    }

    // A call with an argument of type `never` never runs (design principles 3.6):
    // an argument is evaluated before the call
    // it is written in, and this one never gives a value, so the call itself is typed `never` and
    // no overload is chosen for it. The reading stands before the resolution -- a set of
    // overloads that fits is not the question for a call that never runs, and a call that never
    // runs says nothing about a signature either. A `with` argument is evaluated before the call
    // like an ordinary one, so this is one reading over every argument the call is written with:
    // the two lists are walked here, `with` arguments first, and not in two places. The call is
    // not built: what the expression gives is the argument's own node, which is the value that
    // ends the program. One warning per call, naming the argument that causes it.
    for (const bool inWith : {true, false}) {
        const std::vector<Argument> &inputs = inWith ? withInputs : normInputs;
        const type_vec_t &types             = inWith ? withInputTypes : normInputTypes;
        for (size_t i = 0; i < inputs.size() && i < types.size(); ++i) {
            if (types[i] == nullptr || inputs[i].node == nullptr ||
                valueTypeOf(types[i])->code() != TypeCode::Never) {
                continue;
            }
            // Which argument the program wrote: the name it gave the argument, or its position
            // among the arguments as written. An ordinary argument's position is looked up in the
            // call itself, because the binding put the arguments in the declaration's order; a
            // `with` argument is written in the callee's angle brackets, which the call node does
            // not carry, so it is named by its place among the `with` arguments.
            std::string written;
            if (inputs[i].name.has_value()) {
                written = std::format("the argument '{}'", *inputs[i].name);
            } else if (inWith) {
                written = std::format("the `with` argument {}", i + 1);
            } else {
                size_t position = i + 1;
                for (size_t j = 1; j < gct->size(); ++j) {
                    if (inputs[i].expr != nullptr && gct->at(j) == inputs[i].expr) {
                        position = j;
                        break;
                    }
                }
                written = std::format("argument {}", position);
            }
            diags_->of(SemanticDiag::NeverArgumentCall)
                .atOrigin(inputs[i].expr != nullptr ? inputs[i].expr->origin() : gct->origin())
                .commit(written);
            node_handle_t given = inputs[i].node;
            LEAVE("LINK");
            return given;
        }
    }

    // A subscript names one dimension of the value it reads, and that name is a constant the
    // subscript itself wrote, so the axis and the value's rank can be compared: the rank is what
    // the type of the value says, the axis is the node the subscript wrote. Two things are let
    // past on purpose -- an axis that is not a constant, and a value whose rank the type does not
    // state. Writing a dimension whole (`t[.., 0]`) keeps that dimension and writes the axis of
    // the one after it, and `t[i]` writes no axis at all, so counting the dimensions a subscript
    // wrote instead of reading the axis it wrote would refuse both.
    bool indexAxisChecked     = false;
    const auto checkIndexAxis = [&] {
        if (indexAxisChecked || normInputs.size() < 3 || normInputTypes.size() < 3 ||
            !isSubscriptOperatorNode(gct->at(0))) {
            return;
        }
        const StaticArg axisArg = staticArgOf(normInputs[2].node);
        if (!axisArg.value.has_value()) {
            return;
        }
        Type *baseType = normInputTypes[0];
        if (baseType == nullptr || baseType->code() != TypeCode::Array) {
            return;
        }
        const auto *array = tt::as_ptr<ArrayType>(baseType);
        if (array == nullptr || array->anyRank()) {
            return;
        }
        indexAxisChecked = true;
        const auto axis  = static_cast<size_t>(*axisArg.value);
        if (axis < array->rank()) {
            return;
        }
        diags_->of(SemanticDiag::IndexAxisOutOfRange)
            .atOrigin(gct->origin())
            .commit(std::to_string(axis), std::to_string(array->rank()));
    };

    // A `:=` write's root is refused before its edit block's `operator edit` is resolved: a plain
    // name has no reference box, and the reason has to be that, not that no edit overload applies.
    checkReferenceWriteSource(targetNode, normInputs);
    // An operator with overloads of the program: one of them, or the built-in group below.
    // `a != b` by an overload of `==` is the negation of that call (`negateResult`).
    compile_graph_ptr_t operatorOverload = nullptr;
    bool negateResult                    = false;
    if (auto overloads = operatorOverloads_.find(targetNode);
        overloads != operatorOverloads_.end()) {
        // The built-in layer's rules live in the built-in module's group and, for a native `from`
        // declaration, the prelude's own group. A name whose set was assembled by its lexical
        // layers alone can carry the program bodies without the group's rules (a plain call of
        // `fill` or of a constructed operator): read those rules here, the same layer the
        // checker's candidate source and the group path read.
        if ((overloads->second.ops == nullptr || overloads->second.ops->resolvers().empty()) &&
            context_ != nullptr) {
            if (const auto builtins = context_->importModule(""); builtins != nullptr) {
                if (const auto entity =
                        builtins->getNativeEntity(Reference(overloads->second.name));
                    entity.has_value()) {
                    gatherOverloads(*entity, overloads->second, false);
                }
            }
            if (overloads->second.ops == nullptr || overloads->second.ops->resolvers().empty()) {
                if (const auto entity = preludeEntity(overloads->second.name); entity.has_value()) {
                    gatherOverloads(*entity, overloads->second, false);
                }
            }
        }
        // An argument that is still a name gets its function value before the set is asked,
        // exactly as it does on the operator group's own path: a `with` argument of function
        // type that is a generic name has no type until a candidate settles it, and asking the
        // set first would judge the call on a type that does not exist yet. An argument that
        // was settled already is not waiting, so this settles each one once.
        settleGenericOperatorArguments(
            calleeGroup,
            &overloads->second,
            withInputs,
            normInputs,
            withInputTypes,
            normInputTypes,
            gct);
        // A call an edit block's lowering makes to its commit answers for the block's result:
        // the operator's result type is the function the block yields, and the arguments state
        // only the function the draft was opened on. The block's position states that result
        // when it states a function type; without one it is the function the draft was opened
        // on. Any other call keeps the position it was written in.
        Type *overloadExpected = expectedResult;
        if (blockCommitTargets_.contains(targetNode)) {
            const camel::core::type::OtherType *draft = nullptr;
            Type *sourceFunction                      = nullptr;
            for (const Argument &input : normInputs) {
                if (input.left || input.node == nullptr) {
                    continue;
                }
                Type *inputType = nodeTypeOf(input.node);
                if (inputType == nullptr) {
                    continue;
                }
                if (sourceFunction == nullptr && inputType->code() == TypeCode::Function) {
                    sourceFunction = inputType;
                }
                const auto *candidate =
                    dynamic_cast<const camel::core::type::OtherType *>(inputType);
                if (draft == nullptr && candidate != nullptr && candidate->typeArguments() &&
                    candidate->paramCount() >= 1 &&
                    candidate->mangle().rfind("graph.Draft", 0) == 0) {
                    draft = candidate;
                }
            }
            if (draft != nullptr) {
                // The graph commit's declaration is the function the draft was opened on; a
                // reference commit has no draft and keeps the position it was written in.
                Type *opened   = draft->paramsSpan()[0];
                Type *fallback = sourceFunction != nullptr ? sourceFunction : opened;
                if (containsTypeVar(fallback)) {
                    fallback = substituteTypeVars(fallback, typeBindings_);
                }
                if (fallback == nullptr || containsTypeVar(fallback)) {
                    fallback = opened;
                }
                overloadExpected = editBlockResultType(fallback);
            }
        }
        // The resolver's record is the one choice: a program overload is the graph or template
        // it names, a built-in rule is left to the group path below, and an ambiguity or an
        // unmet condition is reported here with the same rendering the program path always used.
        const GCT::TypedTree::TypedNode *typed = typedRecordOf(gct);
        const GCT::TypedTree::ResolutionRecord *resolution =
            typed != nullptr ? typed->resolution.get() : nullptr;
        const OperatorOverloads &set = overloads->second;
        if (resolution != nullptr) {
            const std::string display =
                camel::core::displayNameOf(set.ops != nullptr ? set.ops->name() : set.name);
            if (resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous &&
                resolution->operatorProgram) {
                rejectAmbiguousCall(
                    display,
                    strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }),
                    resolution->ambiguity,
                    gct->at(0));
            }
            if (resolution->status == GCT::TypedTree::ResolutionRecord::Status::UnmetCondition &&
                resolution->operatorProgram) {
                yieldToPipe(gct);
                std::vector<std::string> conditions;
                conditions.reserve(resolution->unmetConditions.size());
                for (const auto &part : resolution->unmetConditions) {
                    conditions.push_back(unmetConditionText(part));
                }
                std::sort(conditions.begin(), conditions.end());
                conditions.erase(
                    std::unique(conditions.begin(), conditions.end()),
                    conditions.end());
                diags_->of(SemanticDiag::WhenConditionUnmet)
                    .atOrigin(gct->origin())
                    .commit(
                        display,
                        strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }),
                        strutil::join(conditions, "; ", [](const std::string &s) { return s; }));
                throw BuildAbortException();
            }
            // A generic template whose type variables are not all bound (or whose result type
            // the checker cannot state yet) is not a complete answer: the generic call path
            // still chooses it and reports the undetermined type parameter, as it did before
            // the operator record. Only a complete selection names the body here.
            // A type pack binding is a `TypeCall`, not a type variable: a generic whose only
            // non-concrete binding is a pack (`fill<a, b>`, rest arguments) still has a body
            // here. Pending means a type variable with no binding at all (`make<T>()`'s result-only
            // `T`), which only the generic call path can report as undetermined.
            const auto unboundTemplate = [&]() {
                if (typed == nullptr ||
                    typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Template) {
                    return false;
                }
                if (!resolution->typeBindings.empty()) {
                    return std::any_of(
                        resolution->typeBindings.begin(),
                        resolution->typeBindings.end(),
                        [](Type *bound) { return bound == nullptr || containsTypeVar(bound); });
                }
                return typed->selected.signature != nullptr &&
                       containsTypeVar(const_cast<FunctionType *>(typed->selected.signature));
            };
            const bool pendingTemplate = unboundTemplate();
            if (resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
                !pendingTemplate) {
                // A selected body the builder cannot find is not a reason to ask the rule group
                // instead: the record is the choice, and a group is a different candidate set.
                // The one exception is stated below and checked by URI: a native declaration's
                // body is the group's rule, which the group path resolves from the same record.
                const auto groupHolds = [&](const std::string &uri) {
                    if (set.ops == nullptr || uri.empty()) {
                        return false;
                    }
                    return std::any_of(
                        set.ops->resolvers().begin(),
                        set.ops->resolvers().end(),
                        [&](const auto &rule) { return rule.first == uri; });
                };
                const auto selectedArguments = [&]() {
                    return std::format(
                        "<{}> ({})",
                        strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                        strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
                };
                const GCT::TypedTree::SelectedDecl &selected = typed->selected;
                if (selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function &&
                    !selected.resolvedOperator.native) {
                    bool found = false;
                    for (const compile_graph_ptr_t &graph : set.graphs) {
                        if (graph->funcType() != resolution->selectedSourceSignature) {
                            continue;
                        }
                        if (!graph->funcType()->hasExitType()) {
                            if (failedBodies_.contains(graph.get())) {
                                throw BuildAbortException();
                            }
                            diags_->of(SemanticDiag::CallingIncompleteFunction)
                                .atOrigin(gct->origin())
                                .commit(
                                    displayNameOf(graph->name()),
                                    graph->funcType()->toString());
                            throw BuildAbortException();
                        }
                        operatorOverload = graph;
                        found            = true;
                        break;
                    }
                    if (!found && !groupHolds(selected.nativeUri)) {
                        reportInternalError(
                            gct,
                            std::format(
                                "the overload record selected function '{}' for arguments {} but "
                                "the graph builder's overload set holds neither that graph nor a "
                                "native rule '{}'",
                                display,
                                selectedArguments(),
                                selected.nativeUri));
                    }
                } else if (selected.kind == GCT::TypedTree::SelectedDecl::Kind::Template) {
                    for (const generic_template_ptr_t &tmpl : set.templates) {
                        if (tmpl->funcType != resolution->selectedSourceSignature &&
                            tmpl->func != resolution->selectedNode &&
                            tmpl->decl.get() != resolution->selectedTemplate) {
                            continue;
                        }
                        operatorOverload = resolveGenericCall(
                            tmpl,
                            withInputs,
                            normInputs,
                            withInputTypes,
                            normInputTypes,
                            gct,
                            overloadExpected);
                        if (operatorOverload != nullptr) {
                            break;
                        }
                    }
                    if (operatorOverload == nullptr && !groupHolds(selected.nativeUri)) {
                        reportInternalError(
                            gct,
                            std::format(
                                "the overload record selected template '{}' for arguments {} but "
                                "the graph builder's overload set holds neither an instance of it "
                                "nor a native rule '{}'",
                                display,
                                selectedArguments(),
                                selected.nativeUri));
                    }
                } else if (
                    selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function &&
                    !groupHolds(selected.nativeUri)) {
                    reportInternalError(
                        gct,
                        std::format(
                            "the overload record selected native function '{}' for arguments {} "
                            "but the graph builder's rule group holds no rule '{}'",
                            display,
                            selectedArguments(),
                            selected.nativeUri));
                } else if (
                    selected.kind != GCT::TypedTree::SelectedDecl::Kind::Rule &&
                    selected.kind != GCT::TypedTree::SelectedDecl::Kind::Operator &&
                    selected.kind != GCT::TypedTree::SelectedDecl::Kind::Function) {
                    reportInternalError(
                        gct,
                        std::format(
                            "the overload record selected no declaration for '{}' with arguments "
                            "{}",
                            display,
                            selectedArguments()));
                }
            }
        }
        if (operatorOverload == nullptr &&
            (resolution == nullptr ||
             resolution->status == GCT::TypedTree::ResolutionRecord::Status::Undecided ||
             resolution->status == GCT::TypedTree::ResolutionRecord::Status::NoMatch)) {
            // A call the checker never walked (the plain operator a compound assignment is
            // rewritten to, and the compiler's own operator calls) still chooses among the
            // program's operator bodies here. A NoMatch the checker could not settle from its
            // candidate source (a generic operator of a module the builder imports, with a
            // reference parameter or a condition over a type variable) is re-read over the
            // builder's complete set; a native rule whose signature and own `when` both hold
            // keeps the call for the group path, which answers the record's Undecided or missing
            // rule; a rule whose condition is false is not a candidate for this call.
            std::vector<std::string> fallbackUnmet;
            bool nativeTakes = false;
            if (set.ops != nullptr) {
                std::vector<StaticArg> statics;
                statics.reserve(normInputs.size());
                for (const Argument &input : normInputs) {
                    statics.push_back(staticArgOf(input.node));
                }
                // The built-in layer is asked the same question the resolver asks: the with and
                // ordinary arguments as written, then each rule's own `when`. A group rule that
                // takes this call owns it until a program body is the exact match.
                if (set.ops->resolve(withInputTypes, normInputTypes, statics).has_value()) {
                    for (const auto &[uri, resolver] : set.ops->resolvers()) {
                        (void)uri;
                        if (ruleVerdictForCall(
                                resolver,
                                set.ops->name(),
                                withInputTypes,
                                normInputTypes) == RuleVerdict::Applies) {
                            nativeTakes = true;
                            break;
                        }
                    }
                }
            }
            const auto exactFor = [&](FunctionType *type) {
                if (type == nullptr || type->withTypesCount() != 0 ||
                    type->normTypesCount() != normInputTypes.size()) {
                    return false;
                }
                for (size_t i = 0; i < normInputTypes.size(); ++i) {
                    if (!type->normTypeAt(i)->equals(valueTypeOf(normInputTypes[i]))) {
                        return false;
                    }
                }
                return true;
            };
            std::vector<compile_graph_ptr_t> graphs;
            for (const compile_graph_ptr_t &graph : set.graphs) {
                if (graph != nullptr && (accepts(graph->funcType(), false, false) ||
                                         accepts(graph->funcType(), true, false))) {
                    graphs.push_back(graph);
                }
            }
            std::vector<generic_template_ptr_t> templates;
            for (const generic_template_ptr_t &tmpl : set.templates) {
                if (tmpl != nullptr && genericCandidateBinds(
                                           tmpl,
                                           withInputs,
                                           normInputs,
                                           withInputTypes,
                                           normInputTypes,
                                           &fallbackUnmet)) {
                    templates.push_back(tmpl);
                }
            }
            // A program body exactly typed for these arguments is preferred over a native rule
            // that takes them as a family, as the old operator choice did; otherwise a native
            // rule that holds leaves the call to the group path.
            if (!nativeTakes ||
                (templates.empty() && std::ranges::any_of(graphs, [&](const auto &graph) {
                     return exactFor(graph->funcType());
                 }))) {
                if (graphs.size() == 1 && templates.empty()) {
                    const compile_graph_ptr_t &chosen = graphs.front();
                    if (!chosen->funcType()->hasExitType()) {
                        if (failedBodies_.contains(chosen.get())) {
                            throw BuildAbortException(); // its body is in error, reported there
                        }
                        diags_->of(SemanticDiag::CallingIncompleteFunction)
                            .atOrigin(gct->origin())
                            .commit(displayNameOf(chosen->name()), chosen->funcType()->toString());
                        throw BuildAbortException();
                    }
                    operatorOverload = chosen;
                } else if (graphs.empty() && templates.size() == 1) {
                    operatorOverload = resolveGenericCall(
                        templates.front(),
                        withInputs,
                        normInputs,
                        withInputTypes,
                        normInputTypes,
                        gct,
                        overloadExpected);
                    if (operatorOverload == nullptr) {
                        throw BuildAbortException();
                    }
                }
            }
            if (operatorOverload == nullptr && graphs.empty() && templates.empty() &&
                !fallbackUnmet.empty() && !nativeTakes) {
                // Every program candidate's parameters took the call and its own `when` refused
                // it: the call reports the conditions it failed, as the old operator choice did,
                // instead of going to the group path whose rule set does not hold the program
                // operator (`edit` on a non-function).
                const std::string fallbackDisplay =
                    camel::core::displayNameOf(set.ops != nullptr ? set.ops->name() : set.name);
                const std::string fallbackArgs = std::format(
                    "<{}> ({})",
                    strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                    strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
                std::sort(fallbackUnmet.begin(), fallbackUnmet.end());
                fallbackUnmet.erase(
                    std::unique(fallbackUnmet.begin(), fallbackUnmet.end()),
                    fallbackUnmet.end());
                diags_->of(SemanticDiag::WhenConditionUnmet)
                    .atOrigin(gct->origin())
                    .commit(
                        fallbackDisplay,
                        fallbackArgs,
                        strutil::join(fallbackUnmet, "; ", [](const std::string &s) { return s; }));
                throw BuildAbortException();
            }
        }
    }
    // A call through a value made from the still-open instance of a resource-generic template:
    // what the value's type left open (`uses f` names the resources of the callback it is called
    // with) is fixed by this call's arguments, so the call is an instance of the template chosen
    // by those arguments, the same node a direct call would make. The value itself and the
    // instance it holds stay as they were for every other use.
    if (const auto origin = genericTemplateValueOrigins_.find(targetNode);
        origin != genericTemplateValueOrigins_.end()) {
        targetNode = origin->second;
    }
    if (operatorOverload != nullptr) {
        checkIndexAxis();
        negateResult = negatedEqualities_.contains(targetNode);
        targetGraph  = operatorOverload;
        currGraph_->addDependencyGraph(targetGraph);
        targetNode     = createFuncDataNode(targetGraph, false, true);
        targetFuncType = targetGraph->funcType();
    } else if (restTemplate != nullptr) {
        // A rest function is expanded here, into the caller's graph: its fixed parameters take
        // the arguments and the rest parameter takes the nodes left over. No call node is
        // made and the function is never an instance.
        return inlineRestCall(restTemplate, withInputs, normInputs, gct, expectedResult);
    } else if (auto generic = genericDrefs_.find(targetNode); generic != genericDrefs_.end()) {
        // A call of a generic function: the checker selected the overload whose parameters take
        // these arguments (design principles 6.4); its record is the choice, and where the
        // arguments are named and the record leaves placing them to the call's binding, the names
        // written beside explicit type arguments reach the one declaration that has them
        // (`selectedGenericTemplate`). A name with one generic function needs no choice: the one
        // declaration is used, and its binding reports how the arguments fail. The builder does not
        // fit the candidates a second time.
        const std::vector<generic_template_ptr_t> candidates = genericOverloadsOf(targetNode);
        const GCT::TypedTree::TypedNode *typed               = typedRecordOf(gct);
        const GCT::TypedTree::ResolutionRecord *resolution =
            typed != nullptr ? typed->resolution.get() : nullptr;
        const generic_template_ptr_t chosenTemplate =
            selectedGenericTemplate(targetNode, typed, gct);
        if (chosenTemplate == nullptr && resolution != nullptr &&
            resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
            std::vector<std::string> also = resolution->ambiguity;
            std::sort(also.begin(), also.end());
            also.erase(std::unique(also.begin(), also.end()), also.end());
            rejectAmbiguousCall(
                candidates.empty() ? std::string("?") : candidates.front()->name,
                strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }),
                also,
                gct);
        } else if (
            chosenTemplate == nullptr && resolution != nullptr &&
            resolution->status == GCT::TypedTree::ResolutionRecord::Status::UnmetCondition) {
            yieldToPipe(gct);
            std::vector<std::string> conditions;
            conditions.reserve(resolution->unmetConditions.size());
            for (const auto &part : resolution->unmetConditions) {
                conditions.push_back(unmetConditionText(part));
            }
            std::sort(conditions.begin(), conditions.end());
            conditions.erase(std::unique(conditions.begin(), conditions.end()), conditions.end());
            diags_->of(SemanticDiag::WhenConditionUnmet)
                .atOrigin(gct->origin())
                .commit(
                    candidates.empty() ? std::string("?") : candidates.front()->name,
                    strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }),
                    strutil::join(conditions, "; ", [](const std::string &s) { return s; }));
            throw BuildAbortException();
        } else if (chosenTemplate == nullptr) {
            // No record, a site the checker could not decide, or no candidate that applies: the
            // generic path does not choose a candidate of its own. It reports the call against the
            // declarations the name carries; the checker's record has already answered whether
            // the arguments fit.
            std::vector<std::string> listed;
            listed.reserve(candidates.size());
            for (const generic_template_ptr_t &candidate : candidates) {
                // The reason is the explanation the pre-checker report carried; it is read only
                // after the checker's record has already refused the call, and never selects a
                // candidate. The choice above stays the checker's.
                std::string reason;
                genericCandidateBinds(
                    candidate,
                    withInputs,
                    normInputs,
                    withInputTypes,
                    normInputTypes,
                    nullptr,
                    nullptr,
                    &reason);
                std::string line = candidate->name + ": " + candidate->funcType->toString();
                if (!reason.empty()) {
                    line += " — " + reason;
                }
                listed.push_back(std::move(line));
            }
            const std::string argTypes =
                strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); });
            std::string written = argTypes;
            if (!withInputTypes.empty()) {
                written = std::format(
                    "<{}> ({})",
                    strutil::join(
                        withInputTypes,
                        ", ",
                        [](Type *t) { return t != nullptr ? t->toString() : std::string("?"); }),
                    argTypes);
            }
            // A function with a `var` parameter given where a candidate calls its function argument
            // with values: the reason the arguments fit no candidate is that one argument, and the
            // report is made at it, as it is for an operator that calls a function argument.
            if (rejectVarFunctionArgument(candidates, withInputs, withInputTypes)) {
                throw BuildAbortException();
            }
            yieldToPipe(gct);
            camel::compile::typecheck::reportNoMatchingFunction(
                *diags_,
                gct->origin(),
                written,
                strutil::join(listed, "; ", [](const std::string &s) { return s; }));
            throw BuildAbortException();
        }
        if (chosenTemplate != nullptr &&
            (withInputs.size() < chosenTemplate->funcType->withTypesCount() ||
             std::any_of(withInputs.begin(), withInputs.end(), [](const Argument &a) {
                 return a.left;
             }))) {
            completeWithFor(
                chosenTemplate.get(),
                chosenTemplate->funcType,
                withInputs,
                withInputTypes);
        }
        // The types the callee applied (`f::<T>(...)`): the call's binding fixes them on the
        // instance, so the explicit spelling and the inferred spelling make one instance with one
        // set of bindings. The bindings are the chosen declaration's type parameters, by name or by
        // position as the application wrote them.
        type_bindings_t explicitTypes;
        if (auto written = explicitCallTypeArguments_.find(targetNode);
            written != explicitCallTypeArguments_.end()) {
            WrittenTypeArguments applied = std::move(written->second);
            explicitCallTypeArguments_.erase(written);
            explicitTypes = explicitTypeBindingsFor(
                chosenTemplate,
                std::move(applied.types),
                applied.given,
                applied.writtenAt);
        }
        targetGraph = resolveGenericCall(
            chosenTemplate,
            withInputs,
            normInputs,
            withInputTypes,
            normInputTypes,
            gct,
            expectedResult,
            explicitTypes);
        if (targetGraph == nullptr) {
            // The instance does not compile for the types these arguments have, and a scope is
            // open that holds the attempt back (`SpeculativeInstantiation`): the call has no
            // function then, which is what a caller above the scope is deciding. The instance
            // that is tried *inside* the attempt makes this reachable -- a rule's `when` whose
            // predicate is generic over a type the program also uses -- so the failure has to be
            // an attempt that failed, not a null instance walked into (
            // on `generic-rule-instantiation-set-and-predicate`, §3).
            throw BuildAbortException();
        }
        if (!targetGraph->funcType()->hasExitType()) {
            diags_->of(SemanticDiag::CallingIncompleteFunction)
                .atOrigin(gct->origin())
                .commit(targetGraph->name(), targetGraph->funcType()->toString());
            throw BuildAbortException();
        }
        // An instance of a generic `#impl` function whose type an executor was found for: a
        // direct call is one OPER of the kernel, exactly as for a non-generic `#impl` function
        // (design principles 8.8). The instance's body stays the
        // semantics, and an instance whose type has no executor falls through to the call of
        // the body, which is what it runs.
        if (std::optional<ImplKernel> kernel = implKernelOfGraph(targetGraph);
            kernel.has_value() && !insideImplBody()) {
            std::vector<StaticArg> kernelStatics;
            kernelStatics.reserve(normInputs.size());
            for (const Argument &input : normInputs) {
                kernelStatics.push_back(staticArgOf(input.node));
            }
            if (const auto resolved = kernel->group->resolveForCall(
                    kernel->types,
                    expectedResult,
                    withInputTypes,
                    normInputTypes,
                    kernelStatics);
                resolved.has_value()) {
                // The implementation this call reaches says of itself that its result may change
                // with the schedule (`#nondeterministic` on its declaration, design principles
                // 8.8, contract 6). A call of it is a use of that permission, and the code that
                // holds the call has to grant it: the tag grants to the code it marks (7.5). With
                // the permission granted the call is what it always was -- the selection among
                // implementations is not this check's business.
                checkNondeterministicImplementation(*kernel, gct);
                targetOperator = *resolved;
                targetNode = currGraph_->addOperNode(targetOperator, 0);
                stampPermissions(targetNode);
                registerNodeOrigin(context_, targetNode, gct->at(0), "gir.link.oper");
                targetFuncType = targetOperator->funcType();
                targetGraph    = nullptr;
            }
        }
        if (targetGraph != nullptr) {
            currGraph_->addDependencyGraph(targetGraph);
            targetNode     = createFuncDataNode(targetGraph, false, true);
            targetFuncType = targetGraph->funcType();
            // A generic function that takes a function through its `with` list (the library's
            // `foreach` over a range) is resolved to its instance here, and the parameter's type
            // is what says the body given to it drops a value (rejectValueDroppedByParameter).
            rejectValueDroppedByParameter(targetFuncType, withInputs);
            // The instance is one per `constas` value, and the extents those values fixed are in
            // its type already; the dimensions of the arguments are not (the instance is shared by
            // the calls that differ in them), so they are bound here and the result is refined
            // below as it is for a function that is no instance (design principles 7.4).
            for (const GenericInstance &instance : chosenTemplate->instances) {
                if (instance.graph == targetGraph) {
                    dimValues = instance.extents;
                    break;
                }
            }
            const auto bindInstance = [&](const type_vec_t &types, bool with) {
                const size_t count =
                    with ? targetFuncType->withTypesCount() : targetFuncType->normTypesCount();
                for (size_t i = 0; i < types.size() && i < count; ++i) {
                    Type *param =
                        with ? targetFuncType->withTypeAt(i) : targetFuncType->normTypeAt(i);
                    if (param == nullptr || types[i] == nullptr) {
                        continue;
                    }
                    std::string unmatched;
                    bindExtents(param, types[i], dimValues, dimPacks, unmatched);
                }
            };
            bindInstance(withInputTypes, true);
            bindInstance(normInputTypes, false);
        }
    } else if (isDrefNode(targetNode)) {
        const auto &drefTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
        if (std::holds_alternative<graph_vec_ptr_t>(drefTarget)) {
            auto graphs = asCompileGraphVec(drefTarget);
            // Overloads are tried in two passes (design principles 7.1): first with the
            // argument types as they are -- a literal has not entered any parameter type yet
            // -- and then with every literal entering the type of the parameter it is given
            // to. Several candidates in the pass that is used is an ambiguity, never settled
            // by declaration order; the same report is made for `f<w>` used as a value
            // (partialApplicationOf).
            // Only the chosen one has to be complete: an overload the call does not mean may
            // still be waiting for its return type.
            // A decorated overload is what its decorators return: it is chosen by that
            // function's parameters and called through it.
            compile_graph_ptr_t chosenDecorated = nullptr;
            // Candidates that took the arguments but whose `when` condition is false: if no
            // other candidate applies, the call is reported as one whose conditions are unmet
            // (design principles 6.4), not as an ordinary mismatch.
            std::vector<std::pair<std::string, std::string>> unmetConditions;
            const auto signatureOf = [&](const compile_graph_ptr_t &g) -> FunctionType * {
                if (auto it = decoratedOf_.find(g.get()); it != decoratedOf_.end()) {
                    // `decoratedOf_` is written in one place, with the graph
                    // `buildDecoratedGraph` returned (`builder.cpp#Builder::visitFuncNode`), and
                    // that function sets the graph's exit type from the value its decorators
                    // answered only after refusing one that is not a function
                    // (`builder_annotated_blocks.cpp#Builder::buildDecoratedGraph`). The exit type
                    // is therefore a function by that refusal; the check states it where the cast
                    // spends it.
                    Type *decoratedType = it->second->funcType()->exitType();
                    GUARD(
                        decoratedType != nullptr && decoratedType->code() == TypeCode::Function,
                        "A decorated graph's exit type must be the function its decorator "
                        "answered.");
                    return tt::as_ptr<FunctionType>(decoratedType);
                }
                return g->funcType();
            };
            // The arguments as written, for the ambiguity report: the context arguments
            // first, then the ordinary ones.
            std::vector<std::string> argumentTypeTexts;
            for (Type *type : withInputTypes) {
                argumentTypeTexts.push_back(type->toString());
            }
            for (Type *type : normInputTypes) {
                argumentTypeTexts.push_back(type->toString());
            }
            const std::string argumentTypes =
                strutil::join(argumentTypeTexts, ", ", [](const std::string &s) { return s; });
            // A call that hands a pack among the `with` parameters an argument: every argument the
            // pack takes is of the type the declaration wrote for it (`with <..ws: int>`), the
            // rule an ordinary parameter follows one type further out (design principles 6.4,
            // 7.6). It is decided here, at the call, because the pack's element type is the
            // declaration's and the arguments are the call's; what the body may do with the pack
            // is step 3 of the same work, and until then such a call is reported as one with no
            // matching function, the type notwithstanding.
            if (graphs->size() == 1) {
                FunctionType *packed   = signatureOf(graphs->front());
                const size_t fixedWith = packed->withTypesCount() - (packed->hasWithRest() ? 1 : 0);
                Type *element          = packed->withRestType();
                if (element != nullptr && withInputTypes.size() > fixedWith) {
                    for (size_t i = fixedWith; i < withInputTypes.size(); ++i) {
                        if (element->assignableFrom(valueTypeOf(withInputTypes[i]))) {
                            continue;
                        }
                        diags_->of(SemanticDiag::WithPackArgumentType)
                            .atOrigin(gct->origin())
                            .commit(
                                std::string(packed->argNameAt(fixedWith)),
                                graphs->front()->name(),
                                element->toString(),
                                std::to_string(i - fixedWith + 1),
                                valueTypeOf(withInputTypes[i])->toString());
                        throw BuildAbortException();
                    }
                }
            }
            // A declaration takes every count of `with` arguments from its required ones to its
            // full arity (design principles 6.4): the call is completed for each declaration with
            // the defaults that declaration registers, and the arguments of the one chosen are
            // the completed ones.
            const std::vector<Argument> writtenWith = withInputs;
            const type_vec_t writtenWithTypes       = withInputTypes;
            std::unordered_map<const void *, std::pair<std::vector<Argument>, type_vec_t>>
                completedWith;
            std::unordered_map<const void *, FunctionType *> resolvedTypes;
            // A declaration may wait for a compile-time value its call gives: `Match<rules>` in a
            // parameter or result type is a deferred value type function, and the rule set is the
            // with argument the call writes. Read that value from a literal rule set, then give
            // the signature the concrete type it computes before any argument is matched. A rule
            // set the call computes or holds in a variable gives no static value here; a
            // declaration whose use needs its record (`Match<rule>` on a metric) is refused at
            // the use, where the value is written.
            const auto resolvedSignature = [&](FunctionType *funcType) -> FunctionType * {
                return resolveDependentSignature(funcType, writtenWith);
            };
            const auto leavesOut = [&](FunctionType *funcType) {
                return writtenWith.size() < funcType->withTypesCount() ||
                       std::any_of(
                           writtenWith.begin(),
                           writtenWith.end(),
                           [](const Argument &a) { return a.left; });
            };
            // The checker's record is the one choice this call reads (design principles 6.4): the
            // selected declaration is the call's function, and its decorated form is the function
            // the call goes through. A call the record answered is not fitted again; a record that
            // leaves the choice open (a condition the checker cannot decide, an argument only the
            // position states) keeps the fit below, as does a site the checker has no record for.
            const GCT::TypedTree::TypedNode *typed = typedRecordOf(gct);
            const GCT::TypedTree::ResolutionRecord *resolution =
                typed != nullptr ? typed->resolution.get() : nullptr;
            // A record that answered the call: a selected declaration, an ambiguity or unmet
            // conditions.
            const bool recordAnswered =
                resolution != nullptr &&
                (resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected ||
                 resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous ||
                 resolution->status == GCT::TypedTree::ResolutionRecord::Status::UnmetCondition ||
                 resolution->status == GCT::TypedTree::ResolutionRecord::Status::ConditionError);
            // A refusal the checker made against the candidates it saw is the call's answer. Only a
            // refusal with no candidate at all can be the checker's candidate source missing a
            // layer the builder gathers (a module's own body-less native group), and that one
            // still needs the builder's fit.
            const bool recordNoMatch =
                resolution != nullptr &&
                resolution->status == GCT::TypedTree::ResolutionRecord::Status::NoMatch &&
                resolution->candidateCount > 0;
            bool recordDecided = false;
            if (recordAnswered) {
                // The reading of the record has a frame of its own: this function is the one
                // frame every layer of a nested expression is walked through, and the layers
                // the compiler states it takes (`long_expression`: 448 operator layers) get
                // exactly the stack the walk left for them. What the record's answer needs to
                // read lives in this closure, not in the walk.
                const auto decideRecordedCall = [&]() __attribute__((noinline)) -> bool {
                    if (resolution->status ==
                        GCT::TypedTree::ResolutionRecord::Status::ConditionError) {
                        // The checker read the declaration's `when` condition and found a
                        // declaration error: the record carries the outcome, the declaration, the
                        // subject, the detail and the condition node. The builder only reports it;
                        // it does not read the condition or choose a candidate again.
                        const auto &problem = resolution->conditionProblem;
                        WhenResult verdict;
                        verdict.subject = problem.subject;
                        verdict.detail  = problem.detail;
                        switch (problem.kind) {
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::NotBool:
                            verdict.outcome = WhenOutcome::NotBool;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::
                            TypeNotConcrete:
                            verdict.outcome = WhenOutcome::TypeNotConcrete;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::
                            NeedsWithValue:
                            verdict.outcome = WhenOutcome::NeedsWithValue;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::NotEvaluable:
                            verdict.outcome = WhenOutcome::NotEvaluable;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::UnknownName:
                            verdict.outcome = WhenOutcome::UnknownName;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::NotImported:
                            verdict.outcome = WhenOutcome::NotImported;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::
                            NotCompileTime:
                            verdict.outcome = WhenOutcome::NotCompileTime;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::
                            PredicateAmbiguous:
                            verdict.outcome = WhenOutcome::PredicateAmbiguous;
                            break;
                        case GCT::TypedTree::ResolutionRecord::ConditionProblem::Kind::None:
                            reportInternalError(
                                gct,
                                "the checker's condition problem carries no outcome");
                            break;
                        }
                        reportWhenProblemAt(
                            verdict,
                            problem.declaration.empty()
                                ? (graphs != nullptr && !graphs->empty() ? graphs->front()->name()
                                                                         : std::string("?"))
                                : problem.declaration,
                            problem.condition);
                    }
                    if (resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
                        // A pipe whose receiver is tagged and that no declaration takes as it is:
                        // the record's ambiguity is the one the peeled receiver found, so the pipe
                        // peels first. An ambiguity the declarations take as written stays here.
                        if (GCT::Tree::of(gct)->isPipe(gct) && !normInputTypes.empty() &&
                            asTagged(normInputTypes[0]) != nullptr &&
                            std::none_of(
                                graphs->begin(),
                                graphs->end(),
                                [&](const compile_graph_ptr_t &g) {
                                    withInputs     = writtenWith;
                                    withInputTypes = writtenWithTypes;
                                    return accepts(resolvedSignature(signatureOf(g)), false, false);
                                })) {
                            yieldToPipe(gct);
                        }
                        std::vector<std::string> also = resolution->ambiguity;
                        std::sort(also.begin(), also.end());
                        also.erase(std::unique(also.begin(), also.end()), also.end());
                        rejectAmbiguousCall(
                            graphs->empty() ? std::string("?") : graphs->front()->name(),
                            argumentTypes,
                            also,
                            gct);
                    } else if (
                        resolution->status ==
                        GCT::TypedTree::ResolutionRecord::Status::UnmetCondition) {
                        yieldToPipe(gct);
                        std::vector<std::string> conditions;
                        conditions.reserve(resolution->unmetConditions.size());
                        for (const auto &part : resolution->unmetConditions) {
                            // A failed condition is recorded as the declaration's name and its
                            // written signature in one text, beside the condition. The graph path
                            // names a candidate by its name alone, as the declarations of the name
                            // are listed; the signature the record also carries is the generic
                            // report's.
                            std::string named = part.first;
                            if (const size_t colon = named.find(": ");
                                colon != std::string::npos &&
                                    named.find('(') == std::string::npos ||
                                (colon != std::string::npos && named.find('(') > colon)) {
                                named.resize(colon);
                            }
                            conditions.push_back(
                                unmetConditionText(std::pair{std::move(named), part.second}));
                        }
                        std::sort(conditions.begin(), conditions.end());
                        conditions.erase(
                            std::unique(conditions.begin(), conditions.end()),
                            conditions.end());
                        diags_->of(SemanticDiag::WhenConditionUnmet)
                            .atOrigin(gct->origin())
                            .commit(
                                graphs->empty() ? std::string("?") : graphs->front()->name(),
                                argumentTypes,
                                strutil::join(conditions, "; ", [](const std::string &s) {
                                    return s;
                                }));
                        throw BuildAbortException();
                    } else if (
                        typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Function &&
                        typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::CallValue) {
                        reportInternalError(
                            gct,
                            std::format(
                                "the overload record selected another declaration than a function "
                                "for a call whose name stands for functions: arguments {}",
                                argumentTypes));
                    } else {
                        compile_graph_ptr_t chosen;
                        if (typed->selected.kind == GCT::TypedTree::SelectedDecl::Kind::CallValue) {
                            // A call through a value: the checker selected the one function the
                            // binding carries and recorded its type. The builder does not fit the
                            // value's functions again; it reads the graph whose function type is
                            // the recorded one. No graph or more than one graph of that type is a
                            // record the build cannot answer, never a choice by declaration order.
                            const FunctionType *valueSignature = typed->selected.signature;
                            if (valueSignature == nullptr) {
                                reportInternalError(
                                    gct,
                                    std::format(
                                        "the overload record selected a call through the value "
                                        "'{}' for arguments {} but carries no function type",
                                        graphs->empty() ? std::string("?")
                                                        : graphs->front()->name(),
                                        argumentTypes));
                            }
                            for (const compile_graph_ptr_t &g : *graphs) {
                                if (g == nullptr || g->funcType() == nullptr ||
                                    !g->funcType()->equals(
                                        const_cast<FunctionType *>(valueSignature))) {
                                    continue;
                                }
                                if (chosen != nullptr) {
                                    reportInternalError(
                                        gct,
                                        std::format(
                                            "the overload record selected the function type '{}' "
                                            "of a call through the value '{}' for arguments {}, "
                                            "and the value carries more than one function of it",
                                            valueSignature->toString(),
                                            graphs->empty() ? std::string("?")
                                                            : graphs->front()->name(),
                                            argumentTypes));
                                }
                                chosen = g;
                            }
                            if (chosen == nullptr) {
                                reportInternalError(
                                    gct,
                                    std::format(
                                        "the overload record selected the function type '{}' of a "
                                        "call through the value '{}' for arguments {}, and no "
                                        "function of the value the build holds has it",
                                        valueSignature->toString(),
                                        graphs->empty() ? std::string("?")
                                                        : graphs->front()->name(),
                                        argumentTypes));
                            }
                        } else if (graphs->size() == 1) {
                            chosen = graphs->front();
                        } else {
                            // The record names the declaration it selected by its stable identity:
                            // the module that declares it and the declaration's ordinal in that
                            // module's name table. The graph is the declaration's own: the one its
                            // definition made, the one its declaration node made while the body is
                            // not built (a unit a module cache answered), or the one carrying the
                            // declared type the declaration writes. Several declarations that
                            // write one signature stay apart by this identity, and a node a later
                            // tree rebuilt is not needed.
                            const camel::compile::name::Declaration *selectedDeclaration = nullptr;
                            if (resolution->selectedModule != nullptr &&
                                resolution->selectedDeclarationOrdinal !=
                                    GCT::TypedTree::ResolutionRecord::kNoDeclarationOrdinal) {
                                const camel::compile::name::ModuleNames *selectedNames =
                                    nameTableFor(*resolution->selectedModule);
                                if (selectedNames != nullptr &&
                                    resolution->selectedDeclarationOrdinal <
                                        selectedNames->declarations.size()) {
                                    selectedDeclaration =
                                        selectedNames
                                            ->declarations[resolution->selectedDeclarationOrdinal]
                                            .get();
                                }
                            }
                            for (const compile_graph_ptr_t &g : *graphs) {
                                const auto node = graphGctOf_.find(g.get());
                                const GCT::Node *built =
                                    node != graphGctOf_.end() ? node->second : nullptr;
                                if (selectedDeclaration != nullptr) {
                                    if (built != nullptr &&
                                        (built == selectedDeclaration->definition ||
                                         built == selectedDeclaration->node)) {
                                        chosen = g;
                                        break;
                                    }
                                    // A graph this build wrote outside the construction tree's
                                    // node table is still the declaration's own: its declared
                                    // type is the one the declaration writes, one type object
                                    // per declaration, so two declarations of a signature keep
                                    // apart.
                                    if (selectedDeclaration->signature != nullptr &&
                                        g->funcType() == selectedDeclaration->signature) {
                                        chosen = g;
                                        break;
                                    }
                                    continue;
                                }
                                // A candidate the name table does not hold (a function of the
                                // name's own scope): its graph is the one the record's node names.
                                if (built != nullptr && built == resolution->selectedNode) {
                                    chosen = g;
                                    break;
                                }
                            }
                            if (chosen == nullptr && selectedDeclaration != nullptr) {
                                reportInternalError(
                                    gct,
                                    std::format(
                                        "the overload record selected declaration '{}' but its "
                                        "graph is not among the functions the name carries",
                                        selectedDeclaration->name));
                            }
                            if (chosen == nullptr) {
                                reportInternalError(
                                    gct,
                                    std::format(
                                        "the overload record selected function '{}' for arguments "
                                        "{} but it is not among the functions the name carries",
                                        graphs->empty() ? std::string("?")
                                                        : graphs->front()->name(),
                                        argumentTypes));
                            }
                        }
                        // A function of the top level not built yet is built now: its return type
                        // may come from its body, and its decorated form exists once it is built.
                        ensureFunctionBuilt(chosen);
                        withInputs               = writtenWith;
                        withInputTypes           = writtenWithTypes;
                        FunctionType *chosenType = resolvedSignature(signatureOf(chosen));
                        if (leavesOut(chosenType)) {
                            completeWithFor(
                                chosen.get(),
                                chosenType,
                                withInputs,
                                withInputTypes);
                        }
                        // A pipe whose receiver is tagged and that the chosen function does not
                        // take as written: the record is the peeled selection, so the pipe takes
                        // the receiver apart as it does for a call the fit refuses.
                        if (GCT::Tree::of(gct)->isPipe(gct) && !normInputTypes.empty() &&
                            asTagged(normInputTypes[0]) != nullptr &&
                            !accepts(chosenType, false, false)) {
                            yieldToPipe(gct);
                        }
                        // The built types are what the call is made with. A declaration the record
                        // selected that the arguments fit by no pass (a composite literal the
                        // position does not enter, a function value whose body writes what a
                        // bounded position does not allow) cannot be built from the record. The
                        // builder's own fit, below, is asked once more to answer the call from the
                        // built declarations; the record only answers a call the build can take.
                        if (!(accepts(chosenType, false, false) ||
                              accepts(chosenType, true, false) ||
                              accepts(chosenType, true, true))) {
                            return false;
                        }
                        if (auto it = decoratedOf_.find(chosen.get()); it != decoratedOf_.end()) {
                            chosenDecorated = it->second;
                        } else {
                            targetGraph = chosen;
                            if (!chosenType->hasExitType()) {
                                if (failedBodies_.contains(chosen.get())) {
                                    // Its body is in error, which was reported there.
                                    throw BuildAbortException();
                                }
                                diags_->of(SemanticDiag::CallingIncompleteFunction)
                                    .atOrigin(gct->origin())
                                    .commit(chosen->name(), chosenType->toString());
                                throw BuildAbortException();
                            }
                        }
                        return true;
                    }
                    // Every status a record that answered the call can carry was answered above,
                    // by deciding the call or by reporting why it cannot be built.
                    reportInternalError(
                        gct,
                        std::format(
                            "the overload record for '{}' answered arguments {} with a status this "
                            "build does not read",
                            graphs->empty() ? std::string("?") : graphs->front()->name(),
                            argumentTypes));
                };
                recordDecided = decideRecordedCall();
            }
            if (!recordDecided && !recordNoMatch) {
                // No record, a record that leaves the choice open (a condition the checker
                // cannot decide, an argument only the position states), or a selection the built
                // types cannot take: the builder fits the candidates it gathered.
                for (const int stage : {0, 1, 2}) {
                    if (targetGraph || chosenDecorated) {
                        break;
                    }
                    const bool entering     = stage != 0;
                    const bool streamsEnter = stage == 2;
                    std::vector<compile_graph_ptr_t> fitted;
                    for (const auto &g : *graphs) {
                        FunctionType *funcType = resolvedSignature(signatureOf(g));
                        withInputs             = writtenWith;
                        withInputTypes         = writtenWithTypes;
                        if (leavesOut(funcType) &&
                            !completeWithFor(g.get(), funcType, withInputs, withInputTypes)) {
                            continue;
                        }
                        if (!accepts(funcType, entering, streamsEnter)) {
                            continue;
                        }
                        completedWith[g.get()] = {withInputs, withInputTypes};
                        resolvedTypes[g.get()] = funcType;
                        // A function of the top level not built yet is built now: its return type
                        // may come from its body, its decorated form exists once it is built (step
                        // two of loading builds on demand).
                        ensureFunctionBuilt(g);
                        if (auto when = whenClauses_.find(g.get()); when != whenClauses_.end()) {
                            // The condition is checked at selection, before the candidate is
                            // called: a false one makes it inapplicable, not erroneous.
                            std::unordered_map<std::string, data_ptr_t> withValues;
                            for (size_t i = 0;
                                 i < g->funcType()->withTypesCount() && i < withInputs.size();
                                 ++i) {
                                data_ptr_t value = constantOfNode(withInputs[i].node);
                                if (value != nullptr) {
                                    withValues.emplace(
                                        std::string(g->funcType()->argNameAt(i)),
                                        value);
                                }
                            }
                            const WhenResult verdict = evaluateWhenCondition(
                                when->second.condition,
                                g->funcType(),
                                {},
                                withValues,
                                nullptr,
                                unitOfFunction(g));
                            if (verdict.fails()) {
                                unmetConditions.emplace_back(g->name(), when->second.text);
                                continue;
                            }
                            if (!verdict.holds()) {
                                reportWhenProblem(verdict, g->name(), when->second.condition);
                            }
                        }
                        fitted.push_back(g);
                    }
                    if (fitted.empty()) {
                        continue;
                    }
                    if (fitted.size() > 1) {
                        // Both (or more) take the arguments in this pass: no declaration order
                        // chooses between them. The report lists each candidate as it is written,
                        // with the condition it wrote when every one of them wrote one (design
                        // principles 6.4).
                        const bool allConditioned =
                            std::all_of(fitted.begin(), fitted.end(), [&](const auto &g) {
                                return whenClauses_.contains(g.get());
                            });
                        if (allConditioned) {
                            std::vector<std::string> listed;
                            for (const auto &g : fitted) {
                                listed.push_back(
                                    signatureOf(g)->toString() + " — when " +
                                    whenClauses_.at(g.get()).text);
                            }
                            std::ranges::sort(listed);
                            rejectAmbiguousCall(
                                graphs->front()->name(),
                                argumentTypes,
                                listed,
                                gct);
                        }
                        std::vector<FunctionType *> candidates;
                        candidates.reserve(fitted.size());
                        for (const auto &g : fitted) {
                            candidates.push_back(signatureOf(g));
                        }
                        rejectAmbiguousCall(
                            graphs->front()->name(),
                            argumentTypes,
                            candidates,
                            gct);
                    }
                    const compile_graph_ptr_t &g = fitted.front();
                    FunctionType *funcType       = signatureOf(g);
                    if (auto it = decoratedOf_.find(g.get()); it != decoratedOf_.end()) {
                        chosenDecorated = it->second;
                        break;
                    }
                    if (!funcType->hasExitType()) {
                        if (failedBodies_.contains(g.get())) {
                            // Its body is in error, which was reported there.
                            throw BuildAbortException();
                        }
                        diags_->of(SemanticDiag::CallingIncompleteFunction)
                            .atOrigin(gct->origin())
                            .commit(g->name(), funcType->toString());
                        throw BuildAbortException();
                    }
                    targetGraph = g;
                }
                withInputs     = writtenWith;
                withInputTypes = writtenWithTypes;
                if (targetGraph) {
                    if (const auto done = completedWith.find(targetGraph.get());
                        done != completedWith.end()) {
                        withInputs     = done->second.first;
                        withInputTypes = done->second.second;
                    }
                    if (const auto resolved = resolvedTypes.find(targetGraph.get());
                        resolved != resolvedTypes.end()) {
                        targetFuncType = resolved->second;
                    }
                }
            }
            if (!targetGraph && !chosenDecorated) {
                yieldToPipe(gct);
                if (!unmetConditions.empty()) {
                    // Every candidate that took the arguments was made inapplicable by its
                    // condition. The report names each candidate and the condition it wrote
                    // (design principles 6.4: the call-site error lists the unmet conditions).
                    std::map<std::string, std::string> listed;
                    for (const auto &[name, text] : unmetConditions) {
                        listed.emplace(name, text);
                    }
                    std::string conditions;
                    for (const auto &[name, text] : listed) {
                        conditions += (conditions.empty() ? "" : "; ") + name + " — when " + text;
                    }
                    diags_->of(SemanticDiag::WhenConditionUnmet)
                        .atOrigin(gct->origin())
                        .commit(graphs->front()->name(), argumentTypes, conditions);
                    throw BuildAbortException();
                }
                std::vector<std::pair<std::string, FunctionType *>> candidates;
                for (const auto &g : *graphs) {
                    candidates.emplace_back(g->name(), signatureOf(g));
                }
                reportConversionGaps(
                    candidates,
                    withInputs,
                    normInputs,
                    withInputTypes,
                    normInputTypes,
                    gct);
                std::string argTypesStr = std::format(
                    "<{}> ({})",
                    strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                    strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
                // Every argument written in the parentheses of a function that takes some of
                // them in angle brackets: say which, and how the call is written.
                if (withInputTypes.empty()) {
                    for (const auto &g : *graphs) {
                        FunctionType *type     = signatureOf(g);
                        const size_t normCount = type->normTypesCount();
                        const size_t withCount = type->withTypesCount();
                        bool fits              = withCount > 0 && normCount > 0 &&
                                                 withCount + normCount == normInputTypes.size();
                        for (size_t i = 0; fits && i < normInputTypes.size(); ++i) {
                            Type *param = i < normCount ? type->normTypeAt(i)
                                                        : type->withTypeAt(i - normCount);
                            fits = containsTypeVar(param) || param->equals(normInputTypes[i]) ||
                                   param->assignableFrom(normInputTypes[i]);
                        }
                        if (fits) {
                            argTypesStr += withArgumentsHint(g->name(), normInputs, normCount);
                            break;
                        }
                    }
                }
                std::string overloadsStr =
                    "\n    " +
                    strutil::join(
                        *graphs,
                        "\n    ",
                        [&](const graph_ptr_t &g) {
                            return g->name() + ": " + signatureOf(g)->toString();
                        }) +
                    "\n";
                camel::compile::typecheck::reportNoMatchingFunction(
                    *diags_,
                    gct->origin(),
                    argTypesStr,
                    overloadsStr);
                throw BuildAbortException();
            }
            if (chosenDecorated) {
                callDecorated(chosenDecorated);
            } else {
                currGraph_->addDependencyGraph(targetGraph);
                // A rule's right side has to hold the callee of a direct `static` call, not a
                // FUNC node naming a graph of the program the side was built in: the side may be
                // published in a program of its own, where that graph id names nothing (or names
                // another graph), and the call is expanded only when the rule is applied, with
                // the values the match gave. The pattern therefore holds the callee as a
                // function value -- its graph kept by value -- and the rewrite engine expands
                // the call from that graph at the application site.
                const bool staticRuleRightSide =
                    buildingRuleRightSide() && GCT::Tree::of(gct)->isStaticCall(gct);
                if (staticRuleRightSide) {
                    const node_handle_t functionValue =
                        createFuncDataNode(targetGraph, true, false);
                    node_handle_t invokeNode =
                        addCallSite(currGraph_, targetGraph->funcType()->loweredExitType());
                    linkNodes(LinkType::With, functionValue, invokeNode);
                    std::vector<camel::source::origin_id_t> callInputs;
                    if (context_ && context_->sourceContext() != nullptr) {
                        auto calleeOrigin = boundNodeOrigin(functionValue);
                        if (calleeOrigin != camel::source::kInvalidOriginId) {
                            callInputs.push_back(calleeOrigin);
                        }
                    }
                    registerCallExpressionOrigin(
                        context_,
                        invokeNode,
                        gct,
                        "gir.link.call",
                        {},
                        std::move(callInputs));
                    targetNode          = invokeNode;
                    targetFuncType      = targetGraph->funcType();
                    functionValueCallee = functionValue;
                } else {
                    targetNode     = createFuncDataNode(targetGraph, false, true);
                    targetFuncType = targetGraph->funcType();
                }
                // The call of the wrapper a library declares is the call that reaches the
                // operator taking the element function: the parameter's type is what says the
                // body's value is dropped (rejectValueDroppedByParameter).
                rejectValueDroppedByParameter(targetFuncType, withInputs);
            }
        } else if (std::holds_alternative<oper_group_ptr_t>(drefTarget)) {
            auto ops = std::get<oper_group_ptr_t>(drefTarget);
            const camel::core::ConstructedOperators &constructed =
                camel::core::constructedOperators();
            // The name the reports use for this call. `a != b` resolves in `==`'s group
            // (operatorDrefOf) but the program wrote `!=`, and a report about a call that
            // failed names the operator that failed: for every other call this is the group's
            // own name, unchanged.
            const char *negatedWhole       = negatedWholeOf(writtenGroup);
            const std::string &reportGroup = negatedWhole != nullptr ? writtenGroup : ops->name();
            // `a != b` over `==`: whether the group resolved here is `==`'s (operatorDrefOf names
            // it directly when no program overload is present) or the written `!=` group carrying
            // the program's equality overloads, what the equality rule gives is negated at the
            // end of this call, over this one result (`negateResult`, below). A program equality
            // chosen as a body leaves through the body branch above, which reads
            // negatedEqualities_; an applicable native equality reached here still needs the
            // negation even when a program equality exists for another type.
            if (negatedWhole != nullptr) {
                negateResult = true;
            }
            if (auto expanded = explicitOperatorTypes_.contains(targetNode)
                                    ? nullptr
                                    : expandTreeCall(ops, withInputs, normInputs, gct)) {
                LEAVE("LINK");
                return expanded;
            }
            if (groupHasOperator(ops, constructed.ruleGenericMaker)) {
                // The maker of a rule whose head declares type parameters: its sides are generic
                // functions, which have no value, so it takes their templates and is called with
                // the id they are registered under (design principles 7.5).
                settleGenericRuleMaker(normInputs, normInputTypes, gct);
            }
            if (groupHasOperator(ops, constructed.ruleMaker)) {
                // The maker of a rule whose head declares no type parameters: the call keeps its
                // two function values and the rule value is an ordinary rule, but the two graphs
                // are registered in the table of rule templates too, so a transform that picks
                // between the laws of one key can find a law whose parameter types name a type
                // ( two laws of one key are told apart by their parameter
                // types). The call itself is not changed: an ordinary rule stays ordinary.
                settleRuleMaker(normInputs, normInputTypes, gct);
            }
            if (groupHasOperator(ops, constructed.factMaker)) {
                // The maker of a fact whose head declares type parameters: the functions it is made
                // of are generic, and this call is the instance of its query, so the type arguments
                // they are made at are the ones that instance was resolved with (rewrite design
                // 7.5; design principles 7.9).
                settleGenericFactMaker(normInputs, normInputTypes, gct);
            }
            // The overload set the DREF of this call stands for, when it has one beyond the
            // rules of its group: a declaration of the name with a body is a candidate of this
            // call like a rule, and the probe asks both.
            const auto setOf = operatorOverloads_.find(targetNode);
            settleGenericOperatorArguments(
                ops,
                setOf != operatorOverloads_.end() ? &setOf->second : nullptr,
                withInputs,
                normInputs,
                withInputTypes,
                normInputTypes,
                gct);
            // The resolver's record is the one choice this call reads: whether the literal
            // adaptation ran, whether the call the failed first reading was retried with a
            // literal in the other operand's type, and which rule answered.
            const GCT::TypedTree::TypedNode *groupTyped = typedRecordOf(gct);
            const GCT::TypedTree::ResolutionRecord *groupResolution =
                groupTyped != nullptr ? groupTyped->resolution.get() : nullptr;
            // `x == null` / `x != null` is the tag test of the value, not a comparison of two
            // values (design principles 3.7): the checker's record names the test and the side
            // the written operator negates it on, and the test is built from that. It is built
            // in a function of its own: this call is the recursive step of a nested expression,
            // so its frame is kept the size it was. A value whose type is never null has a fixed
            // answer and the warning instead.
            if (node_handle_t test = buildNullTest(gct, normInputs, normInputTypes)) {
                LEAVE("LINK");
                return test;
            }
            // Design principles 7.1: a literal operand takes the type of the other operand
            // (`x * 2 + 1` with `x: f32`). Done before the resolvers see the arguments,
            // because a resolver matches types exactly. Only a binary arithmetic or
            // comparison operator relates its operands so: the operands of a tuple or an
            // array are independent, and a with-argument has a parameter of its own.
            const bool groupUndecided =
                groupResolution != nullptr &&
                groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::Undecided;
            if ((groupResolution == nullptr || groupResolution->initialAdapted || groupUndecided) &&
                withInputs.empty() && normInputs.size() == 2) {
                adaptLiteralOperands(ops->name(), normInputs, normInputTypes, gct);
            }
            // A selected call that needed the failed first reading retried with the literal in
            // the other operand's type takes the retried arguments; a call the first reading
            // answered keeps them as written.
            std::optional<std::vector<StaticArg>> retriedStatics;
            if (groupResolution != nullptr && groupResolution->literalRetryAdapted &&
                withInputs.empty() && normInputs.size() == 2) {
                std::vector<Argument> retriedInputs = normInputs;
                type_vec_t retriedTypes             = normInputTypes;
                adaptLiteralOperands(ops->name(), retriedInputs, retriedTypes, gct, true);
                if (retriedTypes != normInputTypes) {
                    normInputs     = std::move(retriedInputs);
                    normInputTypes = std::move(retriedTypes);
                    std::vector<StaticArg> statics;
                    statics.reserve(normInputs.size());
                    for (const Argument &input : normInputs) {
                        statics.push_back(staticArgOf(input.node));
                    }
                    retriedStatics = std::move(statics);
                }
            }
            // The two lists the resolution reads besides the argument types. Taking the explicit
            // type arguments consumes them, so this is asked here, where the call resolves.
            auto resolutionInputs = takeCallResolutionInputs(targetNode, withInputs, normInputs);
            if (retriedStatics.has_value()) {
                resolutionInputs.statics = std::move(*retriedStatics);
            }
            // Candidates that took the arguments but whose own `when` condition is false: if no
            // other candidate applies, the call is reported as one whose conditions are unmet
            // (design principles 6.4), not as an ordinary mismatch and never by writing order.
            std::vector<std::pair<std::string, std::string>> unmetConditions;
            // The arguments as written, for the ambiguity report: the context arguments first,
            // then the ordinary ones (the same rendering an ordinary call's ambiguity uses).
            const auto argumentTypes = [&]() {
                std::vector<std::string> written;
                written.reserve(withInputTypes.size() + normInputTypes.size());
                for (Type *type : withInputTypes) {
                    written.push_back(type->toString());
                }
                for (Type *type : normInputTypes) {
                    written.push_back(type->toString());
                }
                return strutil::join(written, ", ", [](const std::string &s) { return s; });
            };
            // Candidates whose own `when` holds for these arguments: one of them is the call,
            // and more than one is a call with no answer (design principles 6.4:
            // "带 `when` 的候选都适用时，调用处报
            // 歧义，列出两条候选与各自成立的条件"). The declaration-time check asks about one type
            // at a time, so this is the first place the pair can be seen.
            std::vector<std::string> ambiguousConditions;
            // `a op= b` is `a = a op b`: the plain operator is the value node, and the write
            // stores it, so a compound assignment is rewritten before the group is asked for an
            // overload of its own. Whether the store may update the place in memory is the memory
            // planner's question, not a compound operator's (design principles 6.2). Rewriting
            // here, before the resolution, is what gives the compound assignment a value node of
            // the plain operator to hand out where a value is wanted; a compound the plain
            // operator does not define falls through and is reported by the group as written.
            if (withInputs.empty() &&
                camel::core::plainGroupOfCompoundAssignment(ops->name()).has_value()) {
                if (node_handle_t rebound = compoundAssignmentByRebinding(
                        ops->name(),
                        gct,
                        normInputs,
                        normInputTypes)) {
                    LEAVE("LINK");
                    return rebound;
                }
            }
            std::optional<oper_idx_ptr_t> res;
            bool selectedUnresolved                       = false;
            const std::optional<ImplKernel> kernelOfGroup = implKernelOfGroup(ops);
            if (groupResolution != nullptr) {
                // A selected rule is resolved as itself. A native declaration of a module (a
                // body-less `export func` of a C++ module, written like an ordinary call and
                // answered by the group's rule) names its rule by the native URI: the candidate
                // is the declaration and the group still holds the rule that takes this call.
                const auto &selected =
                    groupTyped != nullptr ? groupTyped->selected : GCT::TypedTree::SelectedDecl{};
                const bool selectedRule = selected.kind == GCT::TypedTree::SelectedDecl::Kind::Rule;
                // A body-less native declaration selected as a Function/Template may carry its
                // URI only on the declaration node, not in the record (`mean`, `relu`, `sigmoid`):
                // recover it from the node the record names, as the candidate source does.
                // The record names the rule/body by its native URI. The declaration identity is
                // not a node (a native module function records its declaration), so the URI is
                // read from the record's own field, never recovered by casting that identity.
                std::string selectedUri = selected.nativeUri;
                const bool selectedNative =
                    (selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function ||
                     selected.kind == GCT::TypedTree::SelectedDecl::Kind::Template) &&
                    !selectedUri.empty();
                // A direct call of a non-generic `#impl` function selects the semantic body; the
                // DREF the builder follows for that callee is the kernel group, whose one rule is
                // the implementation the body names. That is the same call, not a second choice.
                const bool selectedImplBody =
                    selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function &&
                    selected.nativeUri.empty() && kernelOfGroup.has_value();
                selectedUnresolved =
                    groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
                    groupTyped != nullptr && !selectedRule && !selectedNative && !selectedImplBody;
                // A pipe's record names the rule for the receiver's payload when no overload takes
                // the tagged receiver as it is (`visitPipeLink`): the call built with the receiver
                // as written is not that call, and the peeled arm is the one the record answers.
                if (selectedRule && GCT::Tree::of(gct)->isPipe(gct) && !normInputTypes.empty() &&
                    asTagged(normInputTypes[0]) != nullptr && selected.signature != nullptr &&
                    selected.signature->normTypesCount() > 0 &&
                    asTagged(selected.signature->normTypeAt(0)) == nullptr) {
                    throw PipeNoMatch();
                }
                if (groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
                    groupTyped != nullptr && (selectedRule || selectedNative || selectedImplBody)) {
                    // A range in an array position reaches the selected rule through its
                    // conversion, as the checker's range retry already read it: the checker picked
                    // `stream`/`from_array` for a Range in an array parameter, and the builder
                    // builds the same call by converting the operand. The selected signature is
                    // the one the record names; a rule's own parameter is read again if it is not.
                    if (selectedRule && selected.signature != nullptr) {
                        for (size_t i = 0; i < normInputs.size(); ++i) {
                            if (i >= selected.signature->normTypesCount()) {
                                break;
                            }
                            Type *parameter = selected.signature->normTypeAt(i);
                            Type *actual    = valueTypeOf(nodeTypeOf(normInputs[i].node));
                            if (!rangeEntersArray(parameter, actual)) {
                                continue;
                            }
                            if (node_handle_t entered =
                                    checkValue(normInputs[i].node, parameter, normInputs[i].expr);
                                entered != nullptr) {
                                normInputs[i].node = entered;
                                normInputTypes[i]  = parameter;
                            }
                        }
                    }
                    GCT::TypedTree::ResolvedOperator operatorOfThisCall = selected.resolvedOperator;
                    if (operatorOfThisCall.uri.empty()) {
                        operatorOfThisCall.uri =
                            selectedImplBody ? kernelOfGroup->uri : selectedUri;
                    }
                    res = resolveSelectedOperatorRule(
                        ops,
                        resolutionInputs.explicitTypes,
                        expectedResult,
                        withInputTypes,
                        normInputTypes,
                        resolutionInputs.statics,
                        &withInputs,
                        gct,
                        operatorOfThisCall);
                } else if (
                    groupResolution->status ==
                        GCT::TypedTree::ResolutionRecord::Status::UnmetCondition &&
                    !groupResolution->operatorProgram) {
                    for (const auto &[candidate, condition] : groupResolution->unmetConditions) {
                        unmetConditions.emplace_back(candidate, condition);
                    }
                } else if (
                    groupResolution->status ==
                        GCT::TypedTree::ResolutionRecord::Status::Ambiguous &&
                    !groupResolution->operatorProgram) {
                    ambiguousConditions = groupResolution->ambiguity;
                }
            }
            // A NoMatch the checker made with candidates is the answer: the candidates it fitted
            // are the ones the group has, each refused for the operand types the call binds, and
            // the group's resolver refuses the same call the same way (the element-wise tensor
            // rule on an element type it has no kernel for, the scalar rules on a tuple or an
            // array, a law instance at a program type). Fitting the group again changed the
            // answer in none of the 527 tests. Two NoMatches are not the answer: one with no
            // candidates at all (a body-less native group rule's row the checker's import row
            // does not carry, `graph::name`), and one on a rule maker (`__rule`/`__rule_when`/
            // `__rule_generic`, `__fact`), whose sides are functions the checker has no type
            // for and whose kernel the builder binds; those still go through the group's own
            // selection. A NoMatch of a group whose declared rules bind a tagged ordinary
            // parameter is asked again below, where the builder enters the ordinary argument.
            const camel::core::ConstructedOperators &makerOperators =
                camel::core::constructedOperators();
            const bool makerGroup = groupHasOperator(ops, makerOperators.ruleMaker) ||
                                    groupHasOperator(ops, makerOperators.ruleWhenMaker) ||
                                    groupHasOperator(ops, makerOperators.ruleGenericMaker) ||
                                    groupHasOperator(ops, makerOperators.factMaker);
            const bool noMatchUnanswered =
                groupResolution != nullptr &&
                groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::NoMatch &&
                (groupResolution->candidateCount == 0 || makerGroup);
            if (!res.has_value() &&
                (groupResolution == nullptr ||
                 groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::Undecided ||
                 noMatchUnanswered || selectedUnresolved)) {
                // The checker left this call without a selected body: it never walked a
                // compiler-made call, a candidate's type-layer condition is beyond its reading,
                // its candidate source had nothing at all (a body-less native group rule such as
                // `graph::name`/`graph::exit`, whose name layer the checker's export row does not
                // carry), or a NoMatch still needs the group rules the checker's import/prelude
                // rows do not carry at checking time. A Selected record whose body the group set
                // holds neither as a rule nor as a native URI also comes here: a selected native
                // declaration whose URI was not recorded is answered by the same rule identity
                // instead of stopping the compiler. A record that selected a body the group set
                // holds is not re-answered here.
                res = resolveUnrecordedGroupedCall(
                    ops,
                    resolutionInputs.explicitTypes,
                    expectedResult,
                    withInputTypes,
                    normInputTypes,
                    resolutionInputs.statics,
                    unmetConditions,
                    &ambiguousConditions,
                    &withInputs,
                    gct);
                if (!res.has_value() && withInputs.empty() && normInputs.size() == 2) {
                    // A call the checker left undecided still retries with a literal operand in
                    // the other operand's type, as a call the checker never walked does (`x * 2.0`
                    // with `x: f32` and a `*` group whose kernel rule takes a constant scalar):
                    // the retry is the builder's, the candidate's own resolver the one that
                    // decides. A selected record already made this retry; an undecided one could
                    // not.
                    std::vector<Argument> retriedInputs = normInputs;
                    type_vec_t retriedTypes             = normInputTypes;
                    adaptLiteralOperands(ops->name(), retriedInputs, retriedTypes, gct, true);
                    if (retriedTypes != normInputTypes) {
                        std::vector<StaticArg> retriedStatics;
                        retriedStatics.reserve(retriedInputs.size());
                        for (const Argument &input : retriedInputs) {
                            retriedStatics.push_back(staticArgOf(input.node));
                        }
                        std::vector<std::pair<std::string, std::string>> retriedUnmet;
                        std::vector<std::string> retriedAmbiguous;
                        std::optional<oper_idx_ptr_t> retried = resolveUnrecordedGroupedCall(
                            ops,
                            resolutionInputs.explicitTypes,
                            expectedResult,
                            withInputTypes,
                            retriedTypes,
                            retriedStatics,
                            retriedUnmet,
                            &retriedAmbiguous,
                            &withInputs,
                            gct);
                        if (retried.has_value()) {
                            normInputs               = std::move(retriedInputs);
                            normInputTypes           = std::move(retriedTypes);
                            resolutionInputs.statics = std::move(retriedStatics);
                            res                      = std::move(retried);
                        }
                    }
                }
            }
            // A group rule's ordinary argument can enter the parameter form its declaration
            // states even though the checker reads a rule's ordinary arguments as written: the
            // declaration's variables are bound from the arguments the call wrote, and the
            // parameter becomes the tagged form the argument enters
            // (`state::set::<T>(r: T&, v: T)` takes `(int?&, int)`). A NoMatch of a group whose
            // declared rules bind such a form is therefore asked of the builder's own reading
            // (callRuleWithEntering), which enters the ordinary argument after binding; the
            // record's refusal stands when that finds no rule, and the conditions a failed retry
            // collects do not replace the record's report.
            if (!res.has_value() && groupResolution != nullptr &&
                groupResolution->status == GCT::TypedTree::ResolutionRecord::Status::NoMatch &&
                groupResolution->candidateCount > 0 &&
                std::any_of(
                    ops->resolvers().begin(),
                    ops->resolvers().end(),
                    [](const auto &entry) {
                        FunctionType *form =
                            entry.second != nullptr ? entry.second->declaredSignature() : nullptr;
                        if (form == nullptr) {
                            return false;
                        }
                        for (size_t i = 0; i < form->normTypesCount(); ++i) {
                            Type *parameter = form->normTypeAt(i);
                            if (parameter != nullptr &&
                                (asTagged(parameter) != nullptr || containsTypeVar(parameter))) {
                                return true;
                            }
                        }
                        return false;
                    })) {
                std::vector<std::pair<std::string, std::string>> enteredUnmet;
                std::vector<std::string> enteredAmbiguous;
                res = resolveUnrecordedGroupedCall(
                    ops,
                    resolutionInputs.explicitTypes,
                    expectedResult,
                    withInputTypes,
                    normInputTypes,
                    resolutionInputs.statics,
                    enteredUnmet,
                    &enteredAmbiguous,
                    &withInputs,
                    gct);
            }
            if (res.has_value()) {
                // The chosen rule may name ordinary parameters the call left to a default
                // (`slice`'s `step`, `debug::print`'s `place`, `error`'s `message`). The
                // resolution above appended their types and static slots for the chosen
                // declaration; the call now gets the declaration's static node for each, at the
                // parameter position the default fills. A heterogeneous group has no single
                // declaration for `defaultsOfCallee`, so the rule's declaration signature is
                // read here: its defaults are the one statement of what the call may omit.
                if (FunctionType *chosenSignature = (*res)->funcType();
                    chosenSignature != nullptr) {
                    const size_t count = chosenSignature->normTypesCount();
                    const size_t fixed =
                        chosenSignature->hasRest() && count > 0 ? count - 1 : count;
                    if (normInputTypes.size() < fixed) {
                        const std::vector<std::optional<ParameterDefaultValue>> *defaults = nullptr;
                        const auto covers =
                            [&](const std::vector<std::optional<ParameterDefaultValue>> &values) {
                                if (values.size() < fixed) {
                                    return false;
                                }
                                for (size_t i = normInputTypes.size(); i < fixed; ++i) {
                                    if (!values[i].has_value() || values[i]->data == nullptr) {
                                        return false;
                                    }
                                }
                                return true;
                            };
                        // The record's selected declaration first, when it names one: the
                        // selection is the one choice, and its declaration's own defaults are the
                        // values the call left out.
                        if (groupResolution != nullptr &&
                            groupResolution->status ==
                                GCT::TypedTree::ResolutionRecord::Status::Selected &&
                            groupResolution->selectedSourceSignature != nullptr) {
                            if (const auto found =
                                    defaults_.find(groupResolution->selectedSourceSignature);
                                found != defaults_.end() && covers(found->second.norm)) {
                                defaults = &found->second.norm;
                            }
                        }
                        for (const auto &[ruleUri, rule] : ops->resolvers()) {
                            if (defaults != nullptr || ruleUri != (*res)->uri() ||
                                rule == nullptr) {
                                continue;
                            }
                            FunctionType *declared = rule->fixedSignature() != nullptr
                                                         ? rule->fixedSignature()
                                                         : rule->declaredSignature();
                            if (declared == nullptr) {
                                continue;
                            }
                            const auto found = defaults_.find(declared);
                            if (found == defaults_.end() || !covers(found->second.norm)) {
                                continue;
                            }
                            defaults = &found->second.norm;
                            break;
                        }
                        if (defaults != nullptr) {
                            for (size_t i = normInputTypes.size(); i < fixed; ++i) {
                                const auto &value  = *(*defaults)[i];
                                node_handle_t node = defaultArgumentNode(value);
                                normInputs.push_back(Argument{node, value.expr, std::nullopt});
                                normInputTypes.push_back(value.data->type());
                                resolutionInputs.statics.push_back(staticArgOf(node));
                            }
                        }
                    }
                }
                checkIndexAxis();
                // A call that resolves in an `#impl` function's kernel group reaches the
                // implementation: what its declaration grants is used here, so it is asked here
                // too. A non-generic function's direct call arrives by this path (the name is a
                // DREF to the kernel group), and a generic instance by the one above; both are
                // the same use of the permission (design principles 8.8).
                if (std::optional<ImplKernel> kernel = implKernelOfGroup(ops); kernel.has_value()) {
                    checkNondeterministicImplementation(*kernel, gct);
                }
                // The with arguments the rule took are the ones it completes (design principles
                // 6.4: a parameter with a default may be left out).
                for (const auto &[ruleUri, rule] : ops->resolvers()) {
                    FunctionType *declared = rule->fixedSignature() != nullptr
                                                 ? rule->fixedSignature()
                                                 : rule->declaredSignature();
                    if (ruleUri == (*res)->uri() && declared != nullptr &&
                        (withInputs.size() < declared->withTypesCount() ||
                         std::any_of(withInputs.begin(), withInputs.end(), [](const Argument &a) {
                             return a.left;
                         }))) {
                        completeWithFor(declared, declared, withInputs, withInputTypes);
                    }
                    if (ruleUri != (*res)->uri() || declared == nullptr) {
                        continue;
                    }

                    // A `with` parameter the declaration marks `constas` selects the instance of
                    // the declaration, so what is written at its position has to be a value the
                    // compiler works out before the program runs (design principles 7.4). A call of
                    // a function value is held to that in `takeConstasValues`; a call of an
                    // operator reaches its rule through `resolveForCall` and does not pass that
                    // way, so the same refusal is made here -- one check, the one the operator path
                    // lacks.
                    const size_t declaredWithCount = declared->withTypesCount();
                    for (size_t i = 0; i < withInputs.size() && i < declaredWithCount; ++i) {
                        if (!declared->withIsConstasAt(i)) {
                            continue;
                        }
                        const Argument &argument = withInputs[i];
                        // A value the compiler works out where it stands: a literal, a compile-time
                        // value handed on, or a call of a pure function that reduces to one. The
                        // same set `takeConstasValues` accepts; a local `let` is a variable even
                        // when its value was folded into a constant node.
                        bool constant = argument.expr != nullptr &&
                                        argument.expr->type() == GCT::NodeKind::DATA;
                        const bool directNameIsCompileTime =
                            argument.expr == nullptr ||
                            argument.expr->type() != GCT::NodeKind::DREF ||
                            compileTimeNameOf(argument.expr);
                        if (!constant && directNameIsCompileTime && argument.node != nullptr) {
                            constant = constantOfNode(argument.node) != nullptr ||
                                       staticArgOf(argument.node).value.has_value();
                        }
                        if (!constant && argument.expr != nullptr &&
                            argument.expr->type() == GCT::NodeKind::LINK) {
                            const FoldedCall folded = foldConstantCall(argument.expr);
                            if (folded.data != nullptr) {
                                constant = true;
                            } else if (folded.refusal != FoldRefusal::NotAProgramCall) {
                                reportFoldRefusal(folded, argument.expr);
                            }
                        }
                        if (constant) {
                            continue;
                        }
                        diags_->of(SemanticDiag::ConstasValueNotConstant)
                            .atOrigin(
                                argument.expr != nullptr && argument.expr->origin() != 0
                                    ? argument.expr->origin()
                                    : gct->origin())
                            .commit(
                                std::string(declared->argNameAt(i)),
                                declared->withTypeAt(i)->toString());
                        throw BuildAbortException();
                    }
                }
            }
            if (!res.has_value()) {
                // A name the call did not settle has no value: `fold<add, 0>` over an array is a
                // name the operator turns into the function its parameter names, and a name whose
                // parameter does not name a function is refused here, at the use. Asking before
                // the rules run would refuse a name the rules are about to settle (`add` keeps its
                // signature in the operator table, not in the name's own set).
                for (auto *inputs : {&withInputs, &normInputs}) {
                    for (Argument &input : *inputs) {
                        if (isDrefNode(input.node)) {
                            rejectNameWithoutValue(
                                input.node,
                                input.expr->type() == GCT::NodeKind::DREF ? input.expr->name()
                                                                          : std::string("the name"),
                                input.expr);
                        }
                    }
                }
                }
            if (!ambiguousConditions.empty()) {
                // The candidates are listed each with the condition it wrote, sorted, so that
                // two files holding one program with the declarations in the two orders report
                // one and the same diagnostic.
                rejectAmbiguousCall(reportGroup, argumentTypes(), ambiguousConditions, gct);
            }
            if (!res.has_value()) {
                yieldToPipe(gct);
                if (!unmetConditions.empty()) {
                    // Every candidate whose parameters took the arguments was made inapplicable
                    // by its own `when` (design principles 6.4: a rule that does not apply is
                    // not the call's overload, and the call goes on to the other candidates).
                    // The report names each declaration and the condition it wrote, so that a
                    // call that reaches no rule at all says which conditions it failed rather
                    // than which declaration happened to be written first. A declaration is
                    // named by its signature and its condition together: the two arms of one
                    // name share the signature and are told apart by the condition alone, the
                    // way WhenDeclarationOverlap names them.
                    std::vector<std::pair<std::string, std::string>> listed;
                    std::string conditions;
                    for (const auto &[signature, text] : unmetConditions) {
                        if (std::ranges::find(listed, std::pair{signature, text}) != listed.end()) {
                            continue;
                        }
                        listed.emplace_back(signature, text);
                        conditions += (conditions.empty() ? "" : "; ") +
                                      unmetConditionText(std::pair{signature, text});
                    }
                    const std::string argTypes = std::format(
                        "<{}> ({})",
                        strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                        strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
                    diags_->of(SemanticDiag::WhenConditionUnmet)
                        .atOrigin(gct->origin())
                        .commit(reportGroup, argTypes, conditions);
                    throw BuildAbortException();
                }
                // An argument that states no element type (`[]`, an array whose element type
                // nobody wrote) is not a mismatch of types: the type variable of the parameter it
                // stands at can be fixed by nothing, and the call is reported as the type argument
                // it cannot infer (design principles 7.1, 7.2). The candidate that would have
                // taken the argument names the variable.
                if (const std::string name =
                        unstatedBindingForCall(ops, resolutionInputs.explicitTypes, normInputTypes);
                    !name.empty()) {
                    diags_->of(SemanticDiag::FunctionTypeArgumentNotInferred)
                        .atOrigin(gct->origin())
                        .commit(name, reportGroup);
                    throw BuildAbortException();
                }
                // A function with a `var` parameter given to an operator that calls it with values:
                // no rule takes it, and the reason is the parameter, not the operator's overloads.
                // Only a rule the table says calls graphs runs the function, so only such a group
                // makes the parameter the reason: an operator that takes a function value without
                // calling it (`graphs_of` reads the graphs the value names) leaves a `var`
                // parameter a writing convention of a call that never happens here, and the call
                // reaches no rule for its own reason -- the "no matching function" report below.
                //
                // This question and the one `selectedCallsItsArgument` answers below are two
                // questions at two moments, and neither can stand for the other: here nothing is
                // chosen yet, so the answer has to be "some candidate would call it" -- the
                // conservative one -- or a group whose chosen rule never calls the value would
                // refuse a `var` parameter for a reason that is not the reason. The asymmetries
                // are deliberate and known: this side skips a candidate without an operator
                // identity (`kNoOper`) where the selected side reads it as "calls arguments", and
                // this side asks nothing about a macro where the selected side answers no for one.
                const auto groupCallsArgumentAt = [](const auto &group, bool with, size_t index) {
                    const auto &table = camel::core::OperatorTable::instance();
                    for (size_t rule = 0; rule < group.resolvers().size(); ++rule) {
                        const camel::core::OperId oper = group.operAt(rule);
                        if (oper != camel::core::kNoOper && table.callsGraphs(oper) &&
                            ruleCallsArgumentAt(group.resolvers()[rule].second, with, index)) {
                            return true;
                        }
                    }
                    return false;
                };
                for (const bool with : {true, false}) {
                    const auto &inputs = with ? withInputs : normInputs;
                    for (size_t at = 0; at < inputs.size(); ++at) {
                        const Argument &input = inputs[at];
                        Type *type            = valueTypeOf(nodeTypeOf(input.node));
                        if (type == nullptr || type->code() != TypeCode::Function) {
                            continue;
                        }
                        const auto *func   = tt::as_ptr<FunctionType>(type);
                        bool takesVariable = false;
                        for (size_t i = 0; i < func->normTypesCount(); ++i) {
                            takesVariable = takesVariable || func->normIsVarAt(i);
                        }
                        if (takesVariable && groupCallsArgumentAt(*ops, with, at)) {
                            diags_->of(SemanticDiag::ArgumentsRejected)
                                .atOrigin(input.expr->origin())
                                .commit(
                                    reportGroup,
                                    type->toString(),
                                    "an operator calls a function argument with values, and a "
                                    "function with a var parameter must be given a variable");
                            throw BuildAbortException();
                        }
                    }
                }
                std::string argTypesStr = std::format(
                    "<{}> ({})",
                    strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                    strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
                // An overload whose parameter kinds fit may know the precise reason (e.g. a
                // static tensor shape conflict); report that instead of "no match". A rule may
                // also name its own diagnostic for the rejection, when the generic one would not
                // say the right thing (grad's NotDifferentiable, 9.9), and that diagnostic's
                // message may take the extent the rule refused beside the reason.
                std::vector<std::string> reasons;
                std::optional<SemanticDiag> dedicated;
                std::vector<std::string> dedicatedParams;
                bool mixedDiagnostics = false;
                for (const auto &[uri, resolver] : ops->resolvers()) {
                    if (auto rejection = resolver->explainCallRejection(
                            resolutionInputs.explicitTypes,
                            expectedResult,
                            withInputTypes,
                            normInputTypes,
                            resolutionInputs.statics)) {
                        if (std::ranges::find(reasons, rejection->reason) == reasons.end()) {
                            const std::optional<SemanticDiag> diag =
                                rejection->diag ? rejection->diag : resolver->rejectionDiag();
                            if (diag) {
                                if (dedicated.has_value() && *dedicated != *diag) {
                                    mixedDiagnostics = true;
                                } else {
                                    dedicated       = diag;
                                    dedicatedParams = std::move(rejection->params);
                                }
                            } else {
                                mixedDiagnostics = true;
                            }
                            reasons.push_back(std::move(rejection->reason));
                        }
                    }
                }
                if (!reasons.empty()) {
                    if (dedicated.has_value() && !mixedDiagnostics) {
                        if (dedicatedParams.empty()) {
                            diags_->of(*dedicated)
                                .atOrigin(gct->origin())
                                .commit(strutil::join(reasons, "; "));
                        } else {
                            diags_->of(*dedicated)
                                .atOrigin(gct->origin())
                                .commitParams(dedicatedParams);
                        }
                    } else {
                        diags_->of(SemanticDiag::ArgumentsRejected)
                            .atOrigin(gct->origin())
                            .commit(reportGroup, argTypesStr, strutil::join(reasons, "; "));
                    }
                    throw BuildAbortException();
                }
                // An operator written in the program: say which, the group name is not what
                // the program wrote.
                if (const char *symbol = operatorSymbolOf(reportGroup)) {
                    argTypesStr += std::format(
                        "; operator '{}' is not defined for these operand types",
                        symbol);
                }
                // Where it was looked for, when that went beyond the lexical scope: an
                // operator of the type's declaring module was searched for and not found
                // (design principles 7.7), so the message names the modules involved.
                argTypesStr += operatorSearchScopeText(withInputTypes, normInputTypes);
                // Every argument written in the parentheses of an operator that takes some of
                // them in angle brackets (`split('a,b', ',')`, `put(m, k, v)`): if the call
                // resolves with the trailing arguments moved there, say so.
                if (withInputTypes.empty() && operatorSymbolOf(ops->name()) == nullptr) {
                    for (size_t normCount = 1; normCount < normInputTypes.size(); ++normCount) {
                        const type_vec_t asNorm(
                            normInputTypes.begin(),
                            normInputTypes.begin() + static_cast<std::ptrdiff_t>(normCount));
                        const type_vec_t asWith(
                            normInputTypes.begin() + static_cast<std::ptrdiff_t>(normCount),
                            normInputTypes.end());
                        const std::vector<StaticArg> statics(
                            resolutionInputs.statics.begin(),
                            resolutionInputs.statics.begin() +
                                static_cast<std::ptrdiff_t>(normCount));
                        if (ops->resolve(asWith, asNorm, statics).has_value()) {
                            // A call of a function with an `#impl` kernel resolves in the
                            // kernel's group: the hint names the declaration, not the kernel.
                            const std::string declared = declaredNameOfKernelGroup(ops);
                            argTypesStr += withArgumentsHint(
                                declared.empty() ? ops->name() : declared,
                                normInputs,
                                normCount);
                            break;
                        }
                    }
                }
                // The group, the rules it offers and the types the call wrote: a resolution that
                // finds no rule is read from the log, where the room is, since the diagnostic
                // carries the verdict alone (design principles 14.2).
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "GIR Builder",
                    "operator '{}' matches none of its {} rule(s); the types the call wrote: {}",
                    ops->name(),
                    ops->resolvers().size(),
                    strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); })));
                EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                    "GIR Builder",
                    "  its rules: {}",
                    strutil::join(
                        ops->resolvers(),
                        "\n    ",
                        [](const std::pair<std::string, resolver_ptr_t> &rule) {
                            return rule.first + ": " + rule.second->signature();
                        })));
                EXEC_WHEN_DEBUG(
                    CAMEL_LOG_DEBUG_S("GIR Builder", "  the program's own overloads: {}", [&] {
                        std::string texts;
                        if (auto found = operatorOverloads_.find(targetNode);
                            found != operatorOverloads_.end()) {
                            for (const auto &graph : found->second.graphs) {
                                texts += "\n    " + displayNameOf(graph->name()) + ": " +
                                         graph->funcType()->toString();
                            }
                            for (const auto &tmpl : found->second.templates) {
                                texts += "\n    " + displayNameOf(tmpl->name) + ": " +
                                         tmpl->funcType->toString();
                            }
                        }
                        return texts;
                    }()));
                std::string overloadsStr =
                    "\n    " +
                    strutil::join(
                        ops->resolvers(),
                        "\n    ",
                        [this](const std::pair<std::string, resolver_ptr_t> &p) {
                            return calleeNameForMessage(p.first) + ": " + p.second->signature();
                        }) +
                    "\n";
                // The overloads of the program are part of the set (design principles 14.2).
                if (auto overloads = operatorOverloads_.find(targetNode);
                    overloads != operatorOverloads_.end()) {
                    for (const auto &graph : overloads->second.graphs) {
                        overloadsStr += "    " + displayNameOf(graph->name()) + ": " +
                                        graph->funcType()->toString() + "\n";
                    }
                    for (const auto &tmpl : overloads->second.templates) {
                        overloadsStr += "    " + displayNameOf(tmpl->name) + ": " +
                                        tmpl->funcType->toString() + "\n";
                    }
                }
                camel::compile::typecheck::reportNoMatchingFunction(
                    *diags_,
                    gct->origin(),
                    argTypesStr,
                    overloadsStr);
                throw BuildAbortException();
            }
            targetOperator = *res;
            // `range(a, b, step)` is the integers `a`, `a + step`, ... below `b` (design
            // principles 6.2), so
            // a step of 0 names no sequence at all: a fault when the step is known only at the
            // run, and the refusal here when it is a constant, where the step is written. A
            // constant step that is not 0 is left to the call: the array it builds is the value
            // of the program, and building a constant one here would be folding, not checking.
            // The operator is known by its id, not by the name the call reached it by: an
            // imported name and an alias reach the same one, and a step of 0 is the same fault
            // however it was spelled. Which form the operator is -- and so that its third ordinary
            // argument is the step -- is its record's answer (`Record::subscript`), not a URI this
            // file would have to spell.
            if (camel::core::OperatorTable::instance().subscriptFormOf(targetOperator->oper()) ==
                    camel::ops::SubscriptForm::Range &&
                normInputs.size() == 3 && withInputs.empty()) {
                const auto stepIsZero = [](const data_ptr_t &data) {
                    if (const auto integer = std::dynamic_pointer_cast<LongData>(data);
                        integer != nullptr) {
                        return integer->data() == 0;
                    }
                    const auto integer = std::dynamic_pointer_cast<IntData>(data);
                    return integer != nullptr && integer->data() == 0;
                };
                if (stepIsZero(constantOfNode(normInputs[2].node))) {
                    // The caret is under the step, the argument that says why the call can never
                    // be right.
                    const GCT::node_ptr_t &stepNode = gct->at(gct->size() - 1);
                    const auto where = stepNode->origin() != 0 ? stepNode->origin() : gct->origin();
                    diags_->of(SemanticDiag::RangeStepZero)
                        .atOrigin(where)
                        .commit(sourceTextOf(normInputs[0].expr), sourceTextOf(normInputs[1].expr));
                    throw BuildAbortException();
                }
            }
            // A slice with a constant step of 0 takes no element at all: the same rule as the step
            // of a range, refused where the step is written (design principles 7.4 for the
            // slice, 4.2 for the range). The two spellings of the node are one node -- the
            // subscript's
            // `__slice__` and the function form's `slice(t, axis, start, end, step)`, both
            // the core's `:op/slice_sub`, or `:op/slice_str` on a string -- so the check reads the
            // node and not the spelling: one fault has one answer, the catalog's `SliceStepZero`,
            // with the caret under the step. "This is a slice" is the operator record's answer
            // (`Record::subscript`), which the three operators state where they are registered: no
            // file spells one of their URIs, and none of them has an id. The step is the node's
            // fifth ordinary argument (the
            // value, the axis, the two bounds, the step), and a call that stops at four words left
            // it out: the kernel reads that as 1, which is not 0, so there is nothing to check.
            if (camel::core::OperatorTable::instance().subscriptFormOf(targetOperator->oper()) ==
                    camel::ops::SubscriptForm::Slice &&
                normInputs.size() == 5 && withInputs.empty() && gct->size() >= 1 &&
                gct->at(0)->type() == GCT::NodeKind::DREF) {
                const auto stepIsZero = [](const data_ptr_t &data) {
                    if (const auto integer = std::dynamic_pointer_cast<LongData>(data);
                        integer != nullptr) {
                        return integer->data() == 0;
                    }
                    const auto integer = std::dynamic_pointer_cast<IntData>(data);
                    return integer != nullptr && integer->data() == 0;
                };
                if (stepIsZero(constantOfNode(normInputs[4].node))) {
                    // The caret is under the step, the argument that says why the slice can
                    // never be right.
                    const GCT::node_ptr_t &stepExpr = normInputs[4].expr;
                    const auto where                = stepExpr != nullptr && stepExpr->origin() != 0
                                                          ? stepExpr->origin()
                                                          : gct->origin();
                    diags_->of(SemanticDiag::SliceStepZero).atOrigin(where).commit();
                    throw BuildAbortException();
                }
            }
            // A conversion of a constant argument (`int(1.0e30)`, `int('12abc')`) is an
            // ordinary call of the conversion operator: it is not refused here and is not
            // folded, and the standard fold pass warns about it and leaves it to run time
            // (docs/design/operators/integers, section 6).
            // The empty literal `[]` stated no element type where it was written, and the type
            // argument the call wrote is what fixes it now (`show::<f32>([])` has an `f32[]`
            // argument, not the `void[]` it was built as): it takes the type of the parameter it
            // stands at, the way it takes the type of any other position it stands in (design
            // principles 3.7, 7.1). An argument already of the parameter's type is left as it is.
            if (!resolutionInputs.explicitTypes.empty()) {
                for (size_t i = 0; i < normInputs.size(); ++i) {
                    if (i >= targetOperator->funcType()->normTypesCount()) {
                        break;
                    }
                    Type *parameter = targetOperator->funcType()->normTypeAt(i);
                    if (Type *type = valueTypeOf(nodeTypeOf(normInputs[i].node));
                        type != nullptr && type->equals(parameter)) {
                        continue;
                    }
                    if (node_handle_t typed =
                            checkValue(normInputs[i].node, parameter, normInputs[i].expr);
                        typed != nullptr) {
                        normInputs[i].node = typed;
                        normInputTypes[i]  = parameter;
                        continue;
                    }
                    // The operator this call resolved to may still be a template: its signature
                    // writes its type variables (`fill` resolves to
                    // `(template: T, ...fields: ...F)`), and the type argument the call wrote
                    // instantiates it where the rule runs, not here. The premise of this check --
                    // that the parameters are the concrete types the call's type arguments left --
                    // does not hold for such a signature, so an argument that does not compare with
                    // it is not an argument that fits no parameter (design principles 6.4).
                    if (containsTypeVar(targetOperator->funcType())) {
                        continue;
                    }
                    // The argument does not take the parameter the call's own type arguments leave
                    // it, and nothing has been reported for it: a call whose argument does not fit
                    // is a call with no instance, the same report an ordinary call gives (design
                    // principles 6.4). Swallowing it here lets the call through with a value of a
                    // type its parameters never accepted -- a draft of one function type committed
                    // as another, for one.
                    std::string overloadsStr = "\n    " + targetOperator->name() + ": " +
                                               (targetOperator->funcType() != nullptr
                                                    ? targetOperator->funcType()->toString()
                                                    : std::string("?")) +
                                               "\n";
                    camel::compile::typecheck::reportNoMatchingFunction(
                        *diags_,
                        gct->origin(),
                        argumentTypes(),
                        overloadsStr);
                    throw BuildAbortException();
                }
            }
            // A parameter that hands back nothing drops the value the body of the function at it
            // ends with (rejectValueDroppedByParameter; design principles 14.5).
            rejectValueDroppedByParameter(
                argumentSignature != nullptr ? argumentSignature : targetFuncType,
                withInputs);
            // A range at a position this rule writes as an array is the array here, not the range
            // it was written as: the resolver chose the rule with the array the conversion makes,
            // and the operand the node reads is that converted value, so
            // that what the node says about its inputs -- its index-semantics instance among them
            // -- is what it says when the program writes the array itself. A range at a position
            // that states no array (`f(x: T)`) keeps its own type and is passed as the value it
            // is: a range enters an array position only where the expected type writes the array
            // shape (design principles 7.4, ranges are values).
            for (size_t i = 0; i < normInputs.size(); ++i) {
                if (i >= targetOperator->funcType()->normTypesCount()) {
                    break;
                }
                Type *parameter = targetOperator->funcType()->normTypeAt(i);
                Type *actual    = valueTypeOf(nodeTypeOf(normInputs[i].node));
                if (!rangeEntersArray(parameter, actual)) {
                    continue;
                }
                if (node_handle_t entered =
                        checkValue(normInputs[i].node, parameter, normInputs[i].expr);
                    entered != nullptr) {
                    normInputs[i].node = entered;
                    normInputTypes[i]  = parameter;
                }
            }
            // A constant format string is checked against the arguments it formats now, not
            // when the program runs (CallSpec::checkFormat; design principles 7.4).
            const auto *callSpec =
                camel::core::OperatorTable::instance().callSpec(targetOperator->uri());
            if (callSpec != nullptr && callSpec->checkFormat) {
                const bool patternInWith = callSpec->formatWithArg >= 0;
                const auto &patterns     = patternInWith ? withInputs : normInputs;
                const size_t at          = static_cast<size_t>(
                    patternInWith ? callSpec->formatWithArg : callSpec->formatNormArg);
                if (at < patterns.size()) {
                    const StaticArg pattern = staticArgOf(patterns[at].node);
                    if (pattern.value.has_value() && *pattern.value != NullSlot &&
                        valueTypeOf(nodeTypeOf(patterns[at].node))->code() == TypeCode::String) {
                        const std::string_view text =
                            rtdata::fromSlot<const ::String *>(*pattern.value)->view();
                        const type_vec_t &formatted =
                            patternInWith ? normInputTypes : withInputTypes;
                        if (const auto problem = callSpec->checkFormat(text, formatted)) {
                            // A formatted string was lowered to this call: its pattern has one
                            // placeholder per interpolation, so the specification that does
                            // not fit is reported at the expression it was written for.
                            const auto &arguments = patternInWith ? normInputs : withInputs;
                            if (patterns[at].expr != nullptr &&
                                patterns[at].expr->type() == GCT::NodeKind::DATA &&
                                patterns[at].expr->fromFormattedString()) {
                                const auto placeholders = formatPlaceholders(text);
                                const size_t count =
                                    std::min(placeholders.size(), arguments.size());
                                for (size_t i = 0; i < count; ++i) {
                                    if (arguments[i].expr == nullptr) {
                                        continue;
                                    }
                                    const auto part = callSpec->checkFormat(
                                        placeholders[i],
                                        type_vec_t{formatted[i]});
                                    if (!part) {
                                        continue;
                                    }
                                    auto rejection = diags_->of(SemanticDiag::ArgumentsRejected)
                                                         .atOrigin(arguments[i].expr->origin());
                                    // The first ':' outside every bracket ends the expression,
                                    // so a ':' in a lambda written there is read as the start of
                                    // the specification. The fix is parentheses around the lambda
                                    // (item 1; the parse-side twin is in ast/builder_data.cpp,
                                    // for the case where that cut leaves the expression
                                    // incomplete).
                                    if (placeholders[i].find("=>") != std::string::npos) {
                                        rejection.note(
                                            "a lambda with a return type needs its own "
                                            "parentheses at the top level of an interpolation: "
                                            "the ':' of the format specification is read first. "
                                            "Write it as ${(func (x: int) => int { x })}");
                                    }
                                    rejection.commit(
                                        reportGroup,
                                        "format specifier '" + placeholders[i] +
                                            "' of an interpolation",
                                        *part);
                                    throw BuildAbortException();
                                }
                            }
                            diags_->of(SemanticDiag::ArgumentsRejected)
                                .atOrigin(patterns[at].expr->origin())
                                .commit(
                                    reportGroup,
                                    "format string '" + std::string(text) + "'",
                                    *problem);
                            throw BuildAbortException();
                        }
                    }
                }
            }
            // An operator calls a function argument with values. A function with a `var`
            // parameter needs a variable there, which an operator does not have. A macro
            // operator (grad, with_grad, ...) does not call its argument: it rewrites the
            // function's graph into another function, whose `var` parameters are passed by
            // the caller of that function as usual.
            //
            // What the operator does with the function is the operator table's answer and not
            // "this is not a macro": an operator can take a function value without ever calling it
            // -- `graphs_of` reads the graphs the value names -- and a `var` parameter of that
            // function is then a writing convention of a call that never happens here (design
            // principles 3.5: `var` is how a parameter is written, not a value's shape). Only an
            // operator the table says calls graphs runs the function, and only that one needs a
            // variable at the argument. A rule that names no operator keeps the conservative
            // answer, because nothing about it is known here.
            const auto takesVariable = [](Type *type) {
                if (type == nullptr || type->code() != TypeCode::Function) {
                    return false;
                }
                const auto *func = tt::as_ptr<FunctionType>(type);
                for (size_t i = 0; i < func->normTypesCount(); ++i) {
                    if (func->normIsVarAt(i)) {
                        return true;
                    }
                }
                for (size_t i = 0; i < func->withTypesCount(); ++i) {
                    if (func->withIsVarAt(i)) {
                        return true;
                    }
                }
                return false;
            };
            const auto &operatorTable = camel::core::OperatorTable::instance();
            const bool targetIsMacro  = operatorTable.isMacro(targetOperator->uri());
            // The other question, asked after resolution has picked the rule that runs: "will the
            // one chosen call it". It cannot be answered by the group question above -- a group may
            // hold both a rule that calls the value and one that only reads the graphs it names --
            // and the two asymmetries between them are deliberate: a macro operator answers no here
            // (the group side asks nothing about macros), and an operator with no operator identity
            // answers yes here (the group side skips those candidates).
            const auto selectedCallsItsArgument = [](bool isMacro, camel::core::OperId oper) {
                if (isMacro) {
                    return false;
                }
                return oper == camel::core::kNoOper ||
                       camel::core::OperatorTable::instance().callsGraphs(oper);
            };
            const bool callsArguments =
                selectedCallsItsArgument(targetIsMacro, targetOperator->oper());
            // Which arguments the operator calls: the ones the chosen rule declares as functions
            // (`ruleCallsArgumentAt`).
            const auto operatorCallsArgumentAt = [&](bool with, size_t index) {
                for (const auto &[uri, resolver] : ops->resolvers()) {
                    if (uri == targetOperator->uri()) {
                        return ruleCallsArgumentAt(resolver, with, index);
                    }
                }
                return true;
            };
            for (const bool with : {true, false}) {
                const auto &inputs = with ? withInputs : normInputs;
                for (size_t at = 0; at < inputs.size(); ++at) {
                    const Argument &input = inputs[at];
                    Type *type            = valueTypeOf(nodeTypeOf(input.node));
                    if (callsArguments && takesVariable(type) &&
                        operatorCallsArgumentAt(with, at)) {
                        diags_->of(SemanticDiag::ArgumentsRejected)
                            .atOrigin(input.expr->origin())
                            .commit(
                                reportGroup,
                                type->toString(),
                                "an operator calls a function argument with values, and a "
                                "function with a var parameter must be given a variable");
                        throw BuildAbortException();
                    }
                }
            }
            if (!resolutionInputs.explicitTypes.empty()) {
                // A call whose answer is a fact of the type arguments it names and which reads no
                // operand (`extent_of::<float[2, 3]>()` is `[2, 3]`) is settled here: the rule is
                // asked what it answers about those arguments (`settledAnswerOf`), and the graph
                // holds that answer. A node keeps the instantiated type of the call but not the
                // type argument it was written with, so nothing at run time could answer it. That
                // is also why such an operator carries no kernel
                // (`src/kernel/builtin/operators/struct.cpp`): the answer exists before the node
                // would.
                //
                // Nothing is invented, and no rule is recognized by its name: a rule that answers
                // nothing here is an ordinary operator and keeps its node. A type argument the
                // rule cannot answer for was refused by the resolver before this point
                // (`SemanticDiag::ExtentOfNeedsStatedShape`), so the answer exists exactly where
                // the rule says it does.
                if (const auto settled = settledAnswerOf(
                        ops,
                        targetOperator->uri(),
                        resolutionInputs.explicitTypes,
                        targetOperator->funcType() != nullptr
                            ? targetOperator->funcType()->exitType()
                            : nullptr)) {
                    Type *answerType = settled->type;
                    if (isGCTraced(answerType->code()) && settled->value != NullSlot) {
                        typeFoldedRoots_.emplace_back(
                            camel::core::mm::autoSpace(),
                            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
                                settled->value),
                            answerType,
                            "gir.build.settled");
                    }
                    auto &draft               = currGraph_->transaction().edit();
                    node_handle_t settledNode =
                        draft.ref(draft.materializeStaticValue(settled->value, answerType, 0));
                    registerNodeOrigin(context_, settledNode, gct->at(0), "gir.link.oper");
                    LEAVE("LINK");
                    return settledNode;
                }
            }
            // Entering is the step the **compiler** inserts to make two types meet, and it always
            // succeeds (design principles 7.1, "entering is not a conversion"). A program that
            // writes `enter::<T, U>(x)` itself can therefore only mean a step that cannot fail:
            // where the pair does need a conversion that may fail, that conversion is `cast` and
            // is the program's to write, so the call is a type error here and no node is built.
            // This is the program-written half of the boundary `Builder::castNodeTo` states for
            // the compiler-written one, and the two answer with one diagnostic.
            if (targetOperator->oper() == camel::core::constructedOperators().enter &&
                !normInputTypes.empty() && normInputTypes[0] != nullptr &&
                (targetOperator->funcType() == nullptr ||
                 targetOperator->funcType()->exitType() == nullptr ||
                 !targetOperator->funcType()->exitType()->castEntersFrom(normInputTypes[0]))) {
                diags_->of(SemanticDiag::ConversionNeededWhereTheCompilerWouldInsertOne)
                    .atOrigin(gct->origin())
                    .commit(
                        normInputTypes[0]->toString(),
                        targetOperator->funcType() != nullptr &&
                                targetOperator->funcType()->exitType() != nullptr
                            ? targetOperator->funcType()->exitType()->toString()
                            : std::string("void"));
                throw BuildAbortException();
            }
            targetNode = currGraph_->addOperNode(targetOperator, 0);
            if (targetOperator->uri() == camel::core::kStreamOperatorUri) {
                // A sequence read as a stream is the elements already made, and the stream ends
                // with the empty tuple. The declaration's `T..` states no terminal; the operator's
                // own value does.
                if (auto *streamType = asStreamType(nodeTypeOf(targetNode));
                    streamType != nullptr) {
                    setNodeType(
                        targetNode,
                        StreamType::create(
                            streamType->elemType(),
                            streamType->resources(),
                            TupleType::create()));
                }
            }
            stampPermissions(targetNode);
            registerNodeOrigin(context_, targetNode, gct->at(0), "gir.link.oper");
            targetFuncType = targetOperator->funcType();
            // A result that the argument types fix (the shape of a tensor whose type carries
            // it) is a constant for the operators it is passed to, as a literal would be.
            // The arguments in kernel order (joinKernelArguments), the statics aligned with them.
            type_vec_t foldTypes     = normInputTypes;
            type_vec_t foldWithTypes = withInputTypes;
            camel::core::joinKernelArguments(targetOperator->uri(), foldTypes, foldWithTypes);
            if (const auto *folder =
                    camel::core::OperatorTable::instance().typeFolder(targetOperator->uri());
                folder != nullptr && foldWithTypes.empty()) {
                Type *resultType = targetFuncType->exitType();
                std::optional<slot_t> value;
                try {
                    value = (*folder)(
                        foldTypes,
                        resolutionInputs.statics,
                        camel::core::mm::autoSpace());
                } catch (const std::exception &) {
                    value = std::nullopt;
                }
                if (value && resultType != nullptr) {
                    if (isGCTraced(resultType->code()) && *value != NullSlot) {
                        typeFoldedRoots_.emplace_back(
                            camel::core::mm::autoSpace(),
                            camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(*value),
                            resultType,
                            "gir.build.typefold");
                    }
                    typeFoldedValues_[targetNode] = *value;
                }
            }
        } else if (std::holds_alternative<graph_ptr_t>(drefTarget)) {
            callDecorated(std::get<graph_ptr_t>(drefTarget));
        } else {
            throw std::runtime_error(
                "Dref target must be graph set, operator group, or decorated graph.");
        }
    } else {
        Type *dataType = nodeTypeOf(targetNode);
        // A stream is not a function and a call of one runs nothing: its value is a recipe, and the
        // elements are read by a `for` over it or by the delivery a construct that delivers one is
        // started as. So there is no case for it here -- a call whose target is a stream reaches
        // the refusal below, which names the type and says the value is not a function.
        // A `T!` called as a function: what the call would run is the result the value may hold,
        // and the error it may hold instead has nowhere to go, so the call cannot be built. That
        // is a fact about the input rather than about the compiler, and it is an error, not a
        // warning: a warning would let the statement be dropped and the run go on as if the call
        // had been made (`UnusedFallibleValue` is the other case, a value whose loss the writer
        // may choose).
        if (asFallible(dataType) != nullptr) {
            diags_->of(SemanticDiag::CalledFallibleValue)
                .atOrigin(gct->origin())
                .commit(dataType->toString());
            throw BuildAbortException();
        }
        // A call runs the function the target value holds, so the target of a LINK is a function
        // or an operator node: that is the builder's own contract, and it is what the cast below
        // needs. A program can stand a value of another type there -- a number, a tuple, the answer
        // a transform hands back before the member it names is built -- and an ordinary program
        // that does is not a broken builder. Reporting it and refusing the call is what keeps the
        // contract:an assertion here would stop the process instead, which is
        // what the fallible case above would do for every other type. A target
        // whose type the *builder* failed to record is the one case left for a `GUARD`, and it is
        // the precondition of the cast and nothing a program can write.
        if (dataType == nullptr || dataType->code() != TypeCode::Function) {
            const std::string argTypesStr = std::format(
                "<{}> ({})",
                strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
            const std::string calleeType =
                dataType != nullptr ? dataType->toString() : std::string("void");
            // What the report names as the callee: the name the program wrote where it wrote one
            // (`t`), and the type the value has where the callee is an expression
            // (`transpose(f)(1.0, 1.0)` -- there is no name to quote, and the type is what the
            // reader has to look at). The reason says the same thing either way: this type holds
            // no function, so a call of it has nothing to run.
            const std::string writtenName = writtenCalleeName(gct->at(0));
            const bool namesCallee        = !writtenName.empty();
            diags_->of(SemanticDiag::ArgumentsRejected)
                .atOrigin(gct->origin())
                .commit(
                    namesCallee ? writtenName : calleeType,
                    argTypesStr,
                    (namesCallee
                         ? "the value this call stands on has type '" + calleeType + "', and that"
                         : std::string("a value of that type")) +
                        " is not a function: a call runs the function a value holds, so there is "
                        "nothing here to call");
            throw BuildAbortException();
        }
        GUARD(dataType != nullptr, "A LINK target node must have a type.");
        auto *funcType = tt::as_ptr<FunctionType>(dataType);
        if (!accepts(funcType, false, false) && !accepts(funcType, true, false)) {
            yieldToPipe(gct);
            reportConversionGaps(
                {{std::string(), funcType}},
                withInputs,
                normInputs,
                withInputTypes,
                normInputTypes,
                gct);
            std::string argTypesStr = std::format(
                "<{}> ({})",
                strutil::join(withInputTypes, ", ", [](Type *t) { return t->toString(); }),
                strutil::join(normInputTypes, ", ", [](Type *t) { return t->toString(); }));
            diags_->of(SemanticDiag::ArgumentsMismatch)
                .atOrigin(gct->origin())
                .commit(funcType->toString(), argTypesStr);
            throw BuildAbortException();
        }
        const node_handle_t functionValue = targetNode;
        node_handle_t invokeNode = addCallSite(currGraph_, funcType->loweredExitType());
        linkNodes(LinkType::With, targetNode, invokeNode);
        std::vector<camel::source::origin_id_t> callInputs;
        if (context_ && context_->sourceContext() != nullptr) {
            auto calleeOrigin = boundNodeOrigin(targetNode);
            if (calleeOrigin != camel::source::kInvalidOriginId) {
                callInputs.push_back(calleeOrigin);
            }
        }
        registerCallExpressionOrigin(
            context_,
            invokeNode,
            gct,
            "gir.link.call",
            {},
            std::move(callInputs));
        targetNode     = invokeNode;
        targetFuncType = funcType;
        functionValueCallee = functionValue;
    }

    // A built-in operator reads the argument types its signature names (the arguments are not
    // converted on the way in). Three entrances are the exception, and all go through
    // `Builder::coerceTo`, the one place a value's type is made to fit a position. A struct value
    // that enters a struct parameter is the first (design principles 7.2): an unnamed value is
    // copied into the named type, field by field and by name, so the operator reads the layout it
    // was given. The second is the edge between `T` and `T[..]` (design principles 7.4): the slot
    // of the open rank holds a rank-zero array, and the value of the element type is wrapped into
    // one as it enters -- and read back out when an open-rank argument enters a parameter of the
    // element type. The third is a value that enters a `T?` / `T!` parameter (design principles
    // 3.7): the operand is put into the form the parameter states, which is the type the group was
    // asked with when the operand is that form's payload (the resolver's form entrance). A call
    // argument is the one entrance that is not a position's own `coerceTo`, so without this the
    // callee would read a slot that holds the element as if it were an array, or a value where the
    // form is expected. What the judgement reads is the type the node holds: `types[i]` may already
    // have been written as the parameter's form by the retry that asked the rules with it, and the
    // conversion is about the value, not the record of it.
    const auto enterConvertedParameters = [&](FunctionType *funcType) {
        const auto enter = [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < inputs.size() && i < count; ++i) {
                Type *param  = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                Type *actual = types[i];
                if (inputs[i].node != nullptr) {
                    if (Type *held = valueTypeOf(nodeTypeOf(inputs[i].node)); held != nullptr) {
                        actual = held;
                    }
                }
                if (param == nullptr || actual == nullptr || param->equals(actual)) {
                    continue;
                }
                // The untyped null of a dependent default is no value of the deferred record the
                // parameter names while its rule set is unresolved; the nullable form takes it
                // without a conversion, so the slot keeps the determined `void` type.
                if (actual->code() == TypeCode::Void && asNullable(param) != nullptr &&
                    containsDeferredMatch(param)) {
                    continue;
                }
                const bool structEnters =
                    param->code() == TypeCode::Struct && actual->code() == TypeCode::Struct;
                // A `T?` / `T!` parameter and a value that is its payload: the value is put into
                // the form, one level at a time (`int` -> `int?`, `int` -> `int!`), and a value
                // already of the form is not put into it again -- `entersImplicitly` says both.
                const bool formEnters = asTagged(param) != nullptr && asTagged(actual) == nullptr &&
                                        entersImplicitly(param, actual);
                if (!structEnters && !isRankZeroEdge(param, actual) && !formEnters) {
                    continue;
                }
                node_handle_t &linked = linkedNode(inputs[i]);
                if (node_handle_t entered = checkValue(linked, param, inputs[i].expr)) {
                    linked   = entered;
                    types[i] = param;
                }
            }
        };
        enter(withInputs, withInputTypes, true);
        enter(normInputs, normInputTypes, false);
    };

    GUARD(targetFuncType != nullptr, "Target function type must be resolved.");
    if (targetOperator == nullptr) {
        enterParameters(targetFuncType);
    } else {
        enterConvertedParameters(targetFuncType);
    }
    // A `static` call whose value the build does not know is the callee's body built at the call:
    // an argument the build does not know stays code, the parts it knows are computed, and the
    // effects the callee has stay code too (design principles 9.7). A function value or a literal
    // specializes to the body it holds; a call of an operator (or of any declaration with no
    // body) has no body to expand and is computed or reported; a marked step that cannot be done
    // is reported here. The ordinary call stands where the call is a rule's right side (the
    // rewrite engine expands it where the rule is applied) or where the result is refined by
    // extents the expansion would not bring to its type.
    if (targetNode != nullptr && GCT::Tree::of(gct)->isStaticCall(gct) && dimValues.empty() &&
        dimPacks.empty()) {
        if (node_handle_t expanded = expandStaticCall(
                gct,
                targetNode,
                functionValueCallee,
                targetGraph,
                targetOperator,
                withInputs,
                normInputs,
                targetFuncType,
                expectedResult,
                negateResult)) {
            if (negateResult) {
                // `a != b` through an overload of `==`: the expanded body gives the overload's
                // value, and the call is its negation, exactly as the ordinary call is.
                if (Type *equal = valueTypeOf(nodeTypeOf(expanded));
                    equal == nullptr || equal->code() != TypeCode::Bool) {
                    diags_->of(SemanticDiag::OperatorOverloadInvalid)
                        .atOrigin(gct->origin())
                        .commit(
                            "==",
                            std::format(
                                "'!=' is the negation of '==', and the overload of '==' for "
                                "these operands returns '{}', not 'bool'",
                                equal != nullptr ? equal->toString() : std::string("void")));
                    throw BuildAbortException();
                }
                expanded = applyTagOperator("__not__", bindTemporary(expanded), gct);
            }
            LEAVE("LINK");
            return expanded;
        }
    }
    if (recorder_) {
        const bool macroCallee =
            targetGraph != nullptr
                ? isMacroGraph(targetGraph)
                : (targetOperator != nullptr &&
                   camel::core::OperatorTable::instance().isMacro(targetOperator->uri()));
        recorder_->callResolved(
            gct->origin(),
            gct->at(0)->origin(),
            targetGraph ? targetGraph->graphId() : runtime::kInvalidGraphId,
            targetOperator ? targetOperator->uri() : std::string(),
            targetFuncType,
            macroCallee);
    }
    // A call is located at the call expression -- the callee and its argument list together --
    // not at the callee's definition (a FUNC node is made with its graph's origin) and not at
    // the argument list alone (the GCT call node's own span). A call through a function value
    // made earlier is a CALL node made by createFuncDataNode; either stands for this call.
    if (targetGraph && targetNode &&
        (nodeKindOf(targetNode) == camel::runtime::GCNodeKind::Func ||
         nodeKindOf(targetNode) == camel::runtime::GCNodeKind::Call)) {
        registerCallExpressionOrigin(context_, targetNode, gct, "gir.link.func");
    }

    std::string targetName = targetGraph
                                 ? targetGraph->name()
                                 : (targetOperator ? "<" + targetOperator->name() + ">" : "");
    // A function value has no name of its own; its type stands for it in diagnostics.
    const std::string calleeLabel = targetName.empty() ? targetFuncType->toString() : targetName;

    // How an argument is passed: as a value. A `var` position of a function is a value that goes in
    // and comes back with the call's result (`FunctionType::loweredExitType`), and the name -- or
    // the place -- the argument stands for is bound to what comes back once the call is built.
    struct Passed {
        node_handle_t node;
        LinkType link;
        // The argument stands at a `var` position of a function that hands the parameter's final
        // value back: the value that comes back with the call's result is the name's -- or the
        // place's -- value from the call on.
        bool varResult = false;
        GCT::node_ptr_t place;
    };
    // Two `var` arguments of one call that name the same place are two write-backs into one
    // target, and which element a subscript names is known only at run time, so the name is
    // what is judged (design principles 3.5).
    std::set<std::string> varArgumentRoots;
    const auto passArgument =
        [&](const Argument &arg, bool isVar, Type *param, const std::string &paramLabel) -> Passed {
        if (!isVar) {
            return Passed{arg.node, LinkType::Norm};
        }
        // The write-back target is the name the argument path starts with, not the whole path:
        // (a[0], a[1]) writes back into the array twice and (v.a, v.b) into the struct twice, and
        // which element a subscript names is known only at run time (design principles 3.5).
        // The root of the path: the first name in it that is a name in the program. An index
        // expression carries the operator it applies (__idx__) beside the array it reads, so the
        // walk asks each name and takes the first one the program wrote.
        const auto rootOf = [&](const GCT::node_ptr_t &expr, const auto &self) -> std::string {
            if (expr == nullptr) {
                return {};
            }
            if (expr->type() == GCT::NodeKind::DREF) {
                const std::string name = moduleLevelName(expr->name());
                if (name.empty() || name.starts_with("__")) {
                    return {};
                }
                const size_t cut = name.find_first_of(".[");
                return cut == std::string::npos ? name : name.substr(0, cut);
            }
            for (size_t i = 0; i < expr->size(); ++i) {
                if (std::string found = self(expr->at(i), self); !found.empty()) {
                    return found;
                }
            }
            return {};
        };
        if (const std::string root = rootOf(arg.expr, rootOf); !root.empty()) {
            if (!varArgumentRoots.insert(root).second) {
                diags_->of(SemanticDiag::VarArgumentSameRoot)
                    .atOrigin(arg.expr->origin())
                    .commit(root);
                throw BuildAbortException();
            }
        }
        // A name bound by `let` is refused with the reason that names it, and it is refused here
        // -- before the shape check -- because the specific reason must answer for a position
        // where the generic one could also apply. `let k = 0; k = 5` is answered with
        // `ImmutablePassedToVarParam` ("'k' is immutable ..."), not with
        // `AssignmentTargetNotVariable` ("the target must be a variable"): a diagnostic that does
        // not say what to change is not the one to keep. A name a closure captured is answered by
        // the capture rule.
        requireWritableRoot(arg.expr, calleeLabel);
        // A `var` parameter is two-way: the callee reads the caller's variable and hands the
        // value back, so the argument is accepted only when each side's type accepts the other's
        // values (design principles 3.5). A shape one side leaves open is not such a pair: a
        // `var w: f32[..]` may write a two-dimensional array into a variable that holds an
        // `f32[]`, and the caller's type never said it could hold one.
        if (targetOperator != nullptr) {
            // An operator takes the value: the write it stands for is an assignment, and its target
            // has to be a name or a path from one (`point().x = 9` writes a value nobody can name,
            // and the store would be lost without a trace).
            if (store.has_value() &&
                (arg.expr == nullptr || arg.expr->type() != GCT::NodeKind::DREF)) {
                diags_->of(SemanticDiag::AssignmentTargetNotVariable)
                    .atOrigin(arg.expr != nullptr ? arg.expr->origin() : gct->origin())
                    .commit();
                throw BuildAbortException();
            }
            return Passed{arg.node, LinkType::Norm};
        }
        if (param != nullptr) {
            Type *have = valueTypeOf(nodeTypeOf(arg.node));
            // The type of a variable is the one it was declared with, not that of the value it
            // holds now.
            if (arg.expr != nullptr && arg.expr->type() == GCT::NodeKind::DREF) {
                const SsaEnv::Entry *entry =
                    ssa_.find(nodeScope_, moduleLevelName(arg.expr->name()));
                if (entry != nullptr && entry->type != nullptr) {
                    have = entry->type;
                }
            }
            if (have == nullptr || !param->assignableFrom(have) || !have->assignableFrom(param)) {
                if (targetFuncType != nullptr && have != nullptr && !param->assignableFrom(have)) {
                    // An argument that needs a conversion to reach the parameter is reported as
                    // one, and a `var` parameter takes the variable itself.
                    type_vec_t declaredWith = withInputTypes;
                    type_vec_t declaredNorm = normInputTypes;
                    for (size_t k = 0; k < withInputs.size() && k < declaredWith.size(); ++k) {
                        if (withInputs[k].expr == arg.expr) {
                            declaredWith[k] = have;
                        }
                    }
                    for (size_t k = 0; k < normInputs.size() && k < declaredNorm.size(); ++k) {
                        if (normInputs[k].expr == arg.expr) {
                            declaredNorm[k] = have;
                        }
                    }
                    reportConversionGaps(
                        {{std::string(), targetFuncType}},
                        withInputs,
                        normInputs,
                        declaredWith,
                        declaredNorm,
                        gct);
                }
                diags_->of(SemanticDiag::VarArgumentTypeMismatch)
                    .atOrigin(arg.expr->origin())
                    .commit(
                        calleeLabel,
                        paramLabel,
                        param->toString(),
                        have != nullptr ? have->toString() : std::string("void"));
                throw BuildAbortException();
            }
        }
        Passed byValue{arg.node, LinkType::Norm};
        byValue.varResult = true;
        byValue.place     = arg.expr;
        return byValue;
    };

    // All arguments are read before the call is recorded as a writer: a variable passed both
    // by value and to a `var` parameter (`f(c, c)`) is read before the call, not after it.
    std::vector<Passed> passed;
    // What a `var` position says about the argument: the parameter's type, and the name the
    // signature gives it, which the diagnostic uses (`with` parameters first, as written).
    const auto argLabel = [&](bool with, size_t index) {
        const size_t nameIndex = (with ? 0 : targetFuncType->withTypesCount()) + index;
        return nameIndex < targetFuncType->argNamesCount()
                   ? std::string(targetFuncType->argNameAt(nameIndex))
                   : std::to_string(index + 1);
    };
    const auto varParameterOf = [&](size_t index, bool with) {
        if (with) {
            if (index >= targetFuncType->withTypesCount()) {
                return std::pair<Type *, std::string>{nullptr, std::string()};
            }
            return std::pair<Type *, std::string>{
                targetFuncType->withTypeAt(index),
                argLabel(with, index)};
        }
        if (index >= targetFuncType->normTypesCount()) {
            return std::pair<Type *, std::string>{nullptr, std::string()};
        }
        return std::pair<Type *, std::string>{
            targetFuncType->normTypeAt(index),
            argLabel(with, index)};
    };
    for (size_t i = 0; i < withInputs.size(); i++) {
        bool isVar       = i < targetFuncType->withTypesCount() && targetFuncType->withIsVarAt(i);
        const auto param = varParameterOf(i, true);
        Passed arg       = passArgument(withInputs[i], isVar, param.first, param.second);
        arg.link         = LinkType::With;
        passed.push_back(arg);
    }
    for (size_t i = 0; i < normInputs.size(); i++) {
        bool isVar       = i < targetFuncType->normTypesCount() && targetFuncType->normIsVarAt(i);
        const auto param = varParameterOf(i, false);
        Passed arg       = passArgument(normInputs[i], isVar, param.first, param.second);
        arg.link         = LinkType::Norm;
        passed.push_back(arg);
    }
    for (const Passed &arg : passed) {
        linkNodes(arg.link, arg.node, targetNode);
    }
    // A function with `var` parameters hands their final values back with its result: the call's
    // value is the pack (`FunctionType::loweredExitType`), and the result the position takes is
    // its first part.
    const bool packedCall       = targetOperator == nullptr && targetFuncType != nullptr &&
                                  targetFuncType->varParamCount() > 0;
    const bool callReturnsValue = targetFuncType != nullptr && targetFuncType->hasExitType() &&
                                  !isVoidGraphExitType(targetFuncType->exitType());

    // Outside a `sync` block there is no chain to be a statement of. Inside one, a call is a
    // statement by what its callee turns out to be (design principles 3.4): a call of a body that
    // reaches no resource, holds nothing that may fault and is not recursive is one of the
    // computations the compiler arranges freely, so the chain passes it by and the statement before
    // this one keeps its place.
    const bool chainStatement = synced_ && callIsChainStatement(targetNode);
    if (synced_ && chainStatement) {
        linkSyncStatement(lastSyncedNode_, targetNode);
        lastSyncedNode_ = targetNode;
    }
    if (packedCall) {
        // The final value of each `var` argument came back in the pack, after the result when the
        // function declares one, in the order the arguments are written: a name is bound to it
        // from here on, a place (`v[i]`, `s.f`) is assigned it as an ordinary path write.
        size_t part = callReturnsValue ? 1 : 0;
        for (const Passed &arg : passed) {
            if (!arg.varResult) {
                continue;
            }
            node_handle_t returned = callValuePartOf(targetNode, part++);
            // What the call handed back for this argument is the argument's own place (a `var`
            // parameter is a value handed in and handed back), so a use the body makes through
            // this value is a use of the place it was handed, not of a value the callee made: the
            // resource walk reads it back that way (placeOfHandedBack).
            if (arg.node != nullptr) {
                handedBackPlaces_[returned] = arg.node;
            }
            if (arg.place == nullptr) {
                continue;
            }
            if (arg.place->type() == GCT::NodeKind::DREF) {
                const std::string name = moduleLevelName(arg.place->name());
                if (ssa_.find(nodeScope_, name) != nullptr) {
                    ssa_.rebind(nodeScope_, name, returned);
                    noteLoopStateWrite(name, returned);
                }
            } else if (
                const GCT::Node *root = placeRootOf(arg.place);
                root != nullptr && root != arg.place &&
                isWritableNameRoot(moduleLevelName(root->name()))) {
                writePathValue(returned, arg.place);
            }
        }
    }
    if (targetOperator == nullptr && targetFuncType != nullptr && targetFuncType->hasExitType()) {
        // The return type may speak about the names the parameters bound (`: f32[n, k]`), and a
        // computed extent that names none of them (`: f32[next(8)]`) is a call of constants the
        // build answers here, as the one evaluator answers a call anywhere else.
        // The function still has one graph: what varies with the call is only the static type,
        // and the value is passed through the language's shape check to it (the same check `as`
        // makes, as its own operator and not as a conversion the program wrote; design principles
        // 7.4, `Builder::refineExtentNodeOf`), so a body that breaks the relation is caught where
        // the call runs.
        Type *namedExit = targetFuncType->exitType();
        std::vector<ExtentForm> forms;
        bool hasComputed    = false;
        const bool hasForms = namedExit != nullptr && namedExit->extentForms(forms);
        if (hasForms) {
            for (const ExtentForm &form : forms) {
                hasComputed |= form.isComputed();
            }
        }
        if (hasForms && (!dimValues.empty() || !dimPacks.empty() || hasComputed)) {
            bool hasNames = !namedExit->packName().empty();
            for (const ExtentForm &form : forms) {
                hasNames |= form.hasNames() || form.isComputed();
            }
            // An extent the call's constants make negative is no dimension: the call is refused
            // where it is written, not left to fault when the kernel runs.
            for (const ExtentForm &form : forms) {
                if (!form.hasNames() && !form.isComputed()) {
                    continue;
                }
                if (const auto value = form.evaluate(dimValues); value.has_value() && *value < 0) {
                    diags_->of(SemanticDiag::ExtentNotADimension)
                        .atOrigin(gct->origin())
                        .commit(form.toString(), std::to_string(*value));
                    throw BuildAbortException();
                }
            }
            Type *actualExit = valueTypeOf(nodeTypeOf(targetNode));
            Type *refined =
                hasNames ? const_cast<Type *>(namedExit->withExtentValues(dimValues, dimPacks))
                         : nullptr;
            // THE STOP: the exit type of a call whose names the call bound, against the extent the
            // body produced. Same location as the argument refinement above and the same reason:
            // the two types are the same type once the extents are read, and only the value can
            // say whether the body kept the relation, so the check is a run-time conversion here
            // (design principles 7.4). Making it a compile-time type error instead is the rule's
            // other arm and it refuses `computed.cml`; the owner decides which arm holds.
            if (refined != nullptr && refined != namedExit && actualExit != nullptr &&
                !refined->equals(actualExit) &&
                refined->castSafetyFrom(actualExit) != CastSafety::Forbidden) {
                targetNode = refineExtentNodeOf(targetNode, refined, gct);
            }
        }
    }
    if (negateResult) {
        // `a != b` through an overload of `==`: `!(a == b)`, which needs a bool from it.
        if (Type *equal = valueTypeOf(nodeTypeOf(targetNode));
            equal == nullptr || equal->code() != TypeCode::Bool) {
            diags_->of(SemanticDiag::OperatorOverloadInvalid)
                .atOrigin(gct->origin())
                .commit(
                    "==",
                    std::format(
                        "'!=' is the negation of '==', and the overload of '==' for these "
                        "operands returns '{}', not 'bool'",
                        equal != nullptr ? equal->toString() : std::string("void")));
            throw BuildAbortException();
        }
        node_handle_t negation =
            applyTagOperator(camel::core::negationOperatorGroup(), bindTemporary(targetNode), gct);
        LEAVE("LINK");
        return negation;
    }
    if (GCT::Tree::of(gct)->isStaticCall(gct) && targetNode != nullptr) {
        const auto *header = nodeHeaderOf(targetNode);
        if (header != nullptr && (header->kind == camel::runtime::GCNodeKind::Func ||
                                  header->kind == camel::runtime::GCNodeKind::Call ||
                                  header->kind == camel::runtime::GCNodeKind::Oper)) {
            setNodeStaticCall(targetNode, true);
        }
    }
    // What an assignment gives where a value is wanted is the value it wrote: the write's second
    // operand, one data edge (design principles 2.1: the value
    // and the version are two, and the write itself gives the version -- the cell it writes
    // into). Written as a statement, or where the position wants no value at all (the last
    // statement of a `: void` body), the write stands for it: the write is what the statement
    // does.
    // Whether this call is the store a write makes (`isWritten`): the plain write, the rebinding to
    // an in-place operator's result, and a compound one -- but not the whole variable's rebuild a
    // path write makes, which reads the variable it writes and gives no value of its own here.
    const bool assignment = isWritten;
    // Whether a value is wanted here: the statement's value is not dropped (`unusedStatement`),
    // and the position is not a `void` one (a body declared `: void` takes its last statement's
    // value in no position -- `visitExecNode` builds it and drops it). A position that declares no
    // type still wants the value: a body whose exit type is inferred is one, and that is the whole
    // reason its exit type can be inferred. `expectedResult` is the position's type as its caller
    // passed it; `expectedValueType_` is nil for the whole of a call (`callScope`).
    const bool valueWanted =
        !unusedStatement && !(expectedResult != nullptr && isVoidGraphExitType(expectedResult));
    if (assignment && valueWanted && normInputs.size() == 2) {
        // What the position takes is the value the write wrote -- the write's second operand, one
        // data edge, no read of the cell and no new anchor. The write is an effect of its own and
        // the value is not it, and nothing else in the graph depends on the write here, so the
        // value is handed on behind a gate whose other input is the write: that is what makes the
        // write run where the write's version has no reader of its own.
        node_handle_t value = normInputs[1].node;
        node_handle_t gate  = currGraph_->addGateNode(nodeTypeOf(value));
        linkNodes(LinkType::Norm, value, gate);
        // The write is what the gate waits on. In a `sync` block that wait is a chain link
        // (docs/design/graph-model/model.cn.md 5.3). Outside one there is no chain to be a link of,
        // and the control edge the kind still gives is what makes the write run where the value it
        // wrote has no reader of its own.
        if (synced_) {
            writeSyncLink(lastSyncedNode_, gate);
        } else {
            writeOrderLink(targetNode, gate);
        }
        LEAVE("LINK");
        return gate;
    }
    LEAVE("LINK");
    if (packedCall && callReturnsValue && valueWanted) {
        // The value the position takes is the call's return value, the first part of what the
        // call hands on. A call whose value nothing wants builds no access node for it.
        return callValuePartOf(targetNode, 0);
    }
    if (packedCall && !(callReturnsValue && valueWanted)) {
        // What the call stands for where no result is taken is nothing: the pack is the
        // call's way of handing the arguments back, not a value of the program. The call is
        // what the gate waits on.
        node_handle_t empty = currGraph_->addStaticDataNode(Data::null());
        node_handle_t gate  = currGraph_->addGateNode(nodeTypeOf(empty));
        linkNodes(LinkType::Norm, empty, gate);
        // A call that is a statement of the chain is what the chain continues from; a call whose
        // callee touches nothing (a `var` parameter is a value handed in and back) stands outside
        // the chain, and the gate waits on it by a control edge.
        if (synced_ && chainStatement) {
            writeSyncLink(lastSyncedNode_, gate);
        } else {
            writeOrderLink(targetNode, gate);
        }
        return gate;
    }
    return targetNode;
}

} // namespace camel::compile::gir