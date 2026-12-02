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

#include "camel/compile/gir/static_function.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/debug.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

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
// The entering operator (`prelude.cml`, `#op(':op/enter')`), whose id the compiler resolved once
// (`camel::core::constructedOperators`). It is asked by id rather than by URI because the question
// is about a **call the program wrote** against the one `Builder::castNodeTo` writes itself: both
// are the same operator, and the builder decides what the call means by comparing that identity.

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

camel::core::type::type_vec_t Builder::explicitTypesOf(node_handle_t target) const {
    if (auto typed = explicitOperatorTypes_.find(target); typed != explicitOperatorTypes_.end()) {
        return typed->second;
    }
    return {};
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
        // answered
        // -- and `G` is the type the block states, or `F` when it states none (design
        // `graph-editing` 2: without an expectation the declaration is the original function's
        // type). Both are written here, in the layer that lowers the block: the type checker knows
        // no operator by name and has no default to fill.
        blockCommitTargets_.erase(target);
        const camel::core::type::Type *draftType = nullptr;
        for (const Argument &input : normInputs) {
            if (input.left || input.node == nullptr) {
                continue;
            }
            draftType = nodeTypeOf(input.node);
            break;
        }
        const auto *draft = dynamic_cast<const camel::core::type::OtherType *>(draftType);
        if (draft != nullptr && draft->typeArguments() && draft->paramCount() >= 1) {
            camel::core::type::Type *opened = draft->paramsSpan()[0];
            inputs.explicitTypes.insert(inputs.explicitTypes.begin(), opened);
            if (inputs.explicitTypes.size() < 2) {
                inputs.explicitTypes.push_back(opened);
            }
        }
    }
    return inputs;
}

std::vector<camel::core::type::FunctionType *>
Builder::callCandidateSignatures(node_handle_t target) const {
    // The order of this list is the order a call reads its entries in, and it is a rule rather
    // than whatever a container happens to hold: the group's rules first, in the order the group
    // registers them, then the functions the built-in layer declares with a body, then its
    // generic templates, each in the order they were gathered. `operatorOverloads_` is an
    // unordered map, but it is indexed by the call's node and is never walked to order
    // candidates.
    std::vector<camel::core::type::FunctionType *> entries;
    if (target == nullptr || !isDrefNode(target)) {
        return entries;
    }
    // The rules of a group, each as the signature it declares: a rule that is declared has its
    // parameters whether or not the call's arguments have fixed them yet, and that is what a
    // position reads.
    const auto takeGroup = [&](const oper_group_ptr_t &group) {
        if (group == nullptr) {
            return;
        }
        for (const auto &[uri, resolver] : group->resolvers()) {
            (void)uri;
            if (resolver == nullptr) {
                continue;
            }
            camel::core::type::FunctionType *fixed = resolver->fixedSignature();
            if (fixed == nullptr) {
                fixed = resolver->declaredSignature();
            }
            if (fixed == nullptr) {
                fixed = resolver->graftedSignature();
            }
            if (fixed != nullptr) {
                entries.push_back(fixed);
            }
        }
    };
    // The entries of the set this call is resolved against: the rules of the name's operator group
    // and the functions the built-in layer declares under the same spelling, which
    // `operatorOverloads_` keeps as one set for this name. `foreach` over a `Range` is the
    // prelude's function beside the array's rule, and the group alone does not hold it.
    const auto set = operatorOverloads_.find(target);
    if (set != operatorOverloads_.end()) {
        takeGroup(set->second.ops);
        for (const auto &graph : set->second.graphs) {
            if (graph != nullptr && graph->funcType() != nullptr) {
                entries.push_back(graph->funcType());
            }
        }
        for (const auto &tmpl : set->second.templates) {
            if (tmpl != nullptr && tmpl->funcType != nullptr) {
                entries.push_back(tmpl->funcType);
            }
        }
        return entries;
    }
    const auto &selected = nodeGraphOf(target)->drefTarget(target);
    if (std::holds_alternative<oper_group_ptr_t>(selected)) {
        takeGroup(std::get<oper_group_ptr_t>(selected));
    }
    return entries;
}

node_handle_t
Builder::visitLinkNode(const GCT::node_ptr_t &gct, std::optional<GCT::AssignmentForm> store) {
    // A call. `store` says this call is the store a write makes: the two arguments are the cell
    // and the value, and the result is the cell's new state. Whether a value of this call may be
    // dropped, and which type an argument is expected to have, is asked of that.
    const bool isAssignment = store == GCT::AssignmentForm::Plain;
    const bool isWritten    = store.has_value() && *store != GCT::AssignmentForm::Rebuilt;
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
    if (gct->size() >= 1 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name().find("::") != std::string::npos) {
        // `Shape::Circle(1.0)`: the variant is built from its fields, not called (design
        // principles 5.3). A qualified name that is no variant is resolved as it was.
        EnumType *enumType = nullptr;
        size_t tag         = 0;
        if (enumVariantOfName(gct->at(0)->name(), gct->at(0), enumType, tag)) {
            node_handle_t built = visitEnumConstruction(gct, enumType, tag);
            LEAVE("LINK");
            return built;
        }
    }
    // `a..b` (gct.comp): the interval of two integers and no other construct (design principles
    // 4.2). The type this position expects says nothing about its operands.
    if (gct->size() == 3 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name() == camel::core::kCompositionCall) {
        node_handle_t composed = buildComposition(gct, expectedResult, true);
        LEAVE("LINK");
        return composed;
    }
    // `f <> g` (gct.compose): the composition and nothing else, so the interval reading is not
    // offered here (design principles 4.2).
    if (gct->size() == 3 && gct->at(0)->type() == GCT::NodeKind::DREF &&
        gct->at(0)->name() == camel::core::kComposeCall) {
        node_handle_t composed = buildComposition(gct, expectedResult, false);
        LEAVE("LINK");
        return composed;
    }
    // An expression of literals only is computed now, exactly (design principles 5.1):
    // `1 + 2`, `2 ^ 10`, `0.1 + 0.2 == 0.3`. Its value takes the type this position expects,
    // and the default type of its kind when nothing does.
    if (node_handle_t folded = foldLiteralCall(gct, expectedResult)) {
        LEAVE("LINK");
        return folded;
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
    // principles 5.1, 5.9). A lambda called with parentheses, `((x) => x + 1)(2)`, is not in such a
    // position. It is built after the arguments, which are typed without it.
    const bool lambdaCalleeAfterArguments =
        gct->at(0)->type() == GCT::NodeKind::FUNC && !gct->at(0)->decoratedBlock() &&
        gct->at(0)->name().empty() && GCT::Tree::of(gct)->isPipe(gct) && [&] {
            const auto *unwritten = GCT::Tree::of(gct->at(0))->unwrittenParamsOf(gct->at(0));
            return unwritten != nullptr && !unwritten->empty();
        }();
    const bool outerRuleBindingCallee = std::exchange(ruleBindingCallee_, true);
    any targetNodeRes;
    if (!lambdaCalleeAfterArguments) {
        targetNodeRes = visit(gct->at(0));
    }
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
    std::vector<Argument> withInputs, normInputs;
    type_vec_t withInputTypes, normInputTypes;

    if (auto bound = boundWithArgs_.find(targetNode); bound != boundWithArgs_.end()) {
        // Consumed by this call: a callee that is a value (`g<2>(x)` with `g` a variable) is
        // the same node at its next use, which must not find these arguments again.
        withInputs = std::move(bound->second);
        boundWithArgs_.erase(bound);
        boundWithCallee_.erase(targetNode);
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
    // (design principles 11.3). What says so is the parameter's type, not the place the argument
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
    // the type variables that result mentions (design principles 5.1, 5.5).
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
    // 5.9). Any other type leaves the value as it was.
    Type *assignedType = nullptr;
    // The declaration of a rest function, when this call names one: its arguments are expanded
    // into a body in place of the call, and no instance is made (inlineRestCall). A pack among the
    // `with` parameters is a pack like any other -- it stands for the `with` arguments given past
    // the fixed ones -- so a function that writes one is expanded the same way, and the body reads
    // the pack's own arguments as a compile-time tuple ( design
    // principles 4.4, 5.6).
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
    // may have a default (design principles 4.4). The name selects the parameter the value is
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
        // 5.1, 5.5): a parameter that still mentions one gives its argument no expected type,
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
        const bool takesVariable = isAssignment || (argumentSignature != nullptr &&
                                                    slot < argumentSignature->normTypesCount() &&
                                                    argumentSignature->normIsVarAt(slot));
        if (synced_ && !takesVariable && inputNode != nullptr && isVariable(inputNode)) {
            // An argument written after this one that does more than name a value may write the
            // variable: this one is read first.
            for (size_t later = i + 1; later < gct->size(); ++later) {
                const auto kind = gct->at(later)->type();
                if (kind != GCT::NodeKind::DATA && kind != GCT::NodeKind::DREF) {
                    normInputs.back().early = readVariable(inputNode);
                    break;
                }
            }
        }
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
    // default (design principles 4.4): the same binding as the `with` arguments,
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
        // was made, design principles 3.9) gets that position as one more, constant argument.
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
            // 4.4, 3.9). The call node's own span is its argument list, so the callee and the
            // arguments together are the expression.
            const camel::source::origin_id_t where = expressionPositionOf(gct);
            node_handle_t location                 = currGraph_->addStaticDataNode(
                tt::as_shared<Data>(std::make_shared<StringData>(sourceLocationOf(where))));
            registerNodeOrigin(context_, location, gct, "gir.data");
            normInputs.push_back({location, gct, std::nullopt});
        }
    }
    // The with-form of the core slice (design principles 5.4): `xs->slice<axis, start, end>` and
    // `<axis, start, end, step>` are the slice node the subscript and the function form build,
    // whose words after the value are the axis, the two bounds, the step and the mask saying both
    // bounds were written. The with-arguments become those ordinary words, so there is one node
    // and one rule for every consumer of it (its derivative, its checks, its lowering).
    if (isDrefNode(targetNode)) {
        const auto &sliceTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
        if (std::holds_alternative<oper_group_ptr_t>(sliceTarget) &&
            std::get<oper_group_ptr_t>(sliceTarget)->name() == "slice" && normInputs.size() == 1 &&
            (withInputs.size() == 3 || withInputs.size() == 4)) {
            const auto staticWord = [&](int64_t value) {
                node_handle_t word = currGraph_->addStaticDataNode(
                    tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(value)));
                registerNodeOrigin(context_, word, gct, "gir.data");
                return Argument{word, gct, std::nullopt};
            };
            for (const Argument &word : withInputs) {
                normInputs.push_back({word.node, word.expr, std::nullopt});
            }
            if (withInputs.size() == 3) {
                normInputs.push_back(staticWord(1));
            }
            normInputs.push_back(staticWord(3));
            withInputs.clear();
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
    // declaration's and a parameter's (design principles 3.8, one relation: entersImplicitly).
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
    // (design principles 4.4). The binding puts the arguments in the declaration's order and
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
    // signature's variables have their types. `reduce<(a, b) => a + b, 0>`: the element type
    // comes from the array and the accumulator type from the position the call stands at. A
    // variable that nothing binds stays open, and the argument is built without an expected
    // type, as it was before.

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
            // form does not say which of the two forms the value has (design principles 3.8,
            // 5.2, `determinedByPosition`). `let v: int? = [1, 2]->reduce<(a: int, b: int):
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
        // A function type is a usable expected type for a lambda when its parameters are
        // concrete; a type variable in its result says nothing and the body decides
        // (completeLambdaSignature). Any other type must be concrete.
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
        // A callee that is a set of declarations hands its arguments one signature only when its
        // entries agree (`signatureForArgumentContext`), and the entry a call reaches can be one
        // whose `with` parameter is concrete while the signature the arguments were typed by is
        // another entry's and names a type variable the ordinary arguments cannot bind. `foreach`
        // over a `Range` is that case: the range entry declares `with <f: (item: int) => void>`,
        // and the signature the arguments got is the array entry's `with <f: (item: T) => void>`,
        // whose `T` a `Range` says nothing about, so the lambda's parameter had no type to take.
        // The ordinary arguments are typed by now, so the entry they select is known, and its
        // `with` parameter is this position's -- the same rule the array form follows (design
        // principles 5.9: a lambda takes the types it does not write from the function type of
        // the position it stands in).
        // A callee that is a set of declarations hands its arguments one signature only when its
        // entries agree (`signatureForArgumentContext`), and the entry a call reaches can be one
        // whose `with` parameter is concrete while the signature the arguments were typed by is
        // another entry's and names a type variable the ordinary arguments cannot bind. `foreach`
        // over a `Range` is that case: the range entry declares `with <f: (item: int) => void>`,
        // and the signature the arguments got is the array entry's `with <f: (item: T) => void>`,
        // whose `T` a `Range` says nothing about, so the lambda's parameter had no type to take.
        // The ordinary arguments are typed by now, so the entries they fit are known: read this
        // position's `with` parameter from each of them and keep it as the one reading when they
        // agree. A set whose fitting entries disagree selects nothing, and nothing is what this
        // position then gets (design principles 5.9). The group's resolution cannot answer this
        // here: for a name the built-in layer also declares (`foreach` over a `Range`), the entry
        // that fits is one of those declarations, and the group does not hold it.
        const auto withParameterOfSelectedEntry = [&](size_t index) -> Type * {
            // The entries this call reaches -- the group's rules and the built-in layer's
            // declarations of the same spelling -- gathered in the one place that gathers them.
            const std::vector<FunctionType *> entries = callCandidateSignatures(targetNode);
            Type *found = nullptr;
            for (FunctionType *fixed : entries) {
                if (fixed == nullptr || fixed->hasRest() || fixed->hasWithRest()) {
                    continue;
                }
                if (fixed->normTypesCount() != normInputTypes.size() ||
                    fixed->withTypesCount() <= index) {
                    continue;
                }
                bool fits = true;
                for (size_t at = 0; at < normInputTypes.size() && fits; ++at) {
                    Type *parameter = fixed->normTypeAt(at);
                    fits            = parameter != nullptr && normInputTypes[at] != nullptr &&
                                      parameter->assignableFrom(normInputTypes[at]);
                }
                if (!fits) {
                    continue;
                }
                Type *candidate = fixed->withTypeAt(index);
                // The parameter is usable as a position when the types it is built from are known
                // (`usableExpected`): a function type whose parameters are written and whose
                // result is still a variable is one of those, because the lambda's body is what
                // decides the result (`completeLambdaSignature`). `map::<U>(r: Range)` declares
                // exactly that, `with <f: (item: int) => U>`; refusing it left the position open
                // for a name whose own entry types the parameter.
                if (candidate == nullptr ||
                    !usableExpected(substituteTypeVars(candidate, bindings))) {
                    // A parameter the entry still leaves open says nothing this position can be
                    // built with; the signature's own reading is the one that stands.
                    continue;
                }
                candidate = substituteTypeVars(candidate, bindings);
                if (found != nullptr && !found->equals(candidate)) {
                    return nullptr; // the entries the call fits disagree: nothing to give
                }
                found = candidate;
            }
            return found;
        };
        // A value that is not a function (the initial value of a reduction, a shape literal)
        // can be built before the function is: its own type binds the variables the signature
        // still leaves open (`reduce<(a, b) => a + b, 0>` with nothing else fixing the
        // accumulator type takes it from the `0`). Then the functions follow, with their
        // parameter types known.
        for (const bool functionsPass : {false, true}) {
            for (size_t i = 0; i < withInputs.size(); ++i) {
                if (withInputs[i].node != nullptr) {
                    continue;
                }
                Type *pattern = parameterOf(i);
                Type *wanted = pattern != nullptr ? substituteTypeVars(pattern, bindings) : nullptr;
                if (!usableExpected(wanted)) {
                    // The signature's own answer names a variable nothing here binds: the entry
                    // the ordinary arguments select may still declare this parameter concretely.
                    if (Type *selected = withParameterOfSelectedEntry(i); selected != nullptr) {
                        Type *substituted = substituteTypeVars(selected, bindings);
                        if (usableExpected(substituted)) {
                            pattern = selected;
                            wanted  = substituted;
                        }
                    }
                }
                const bool isFunction = wanted != nullptr && wanted->code() == TypeCode::Function;
                if (isFunction != functionsPass) {
                    continue;
                }
                const bool usable  = usableExpected(wanted);
                if (!usable && isElementFunction(withInputs[i].expr)) {
                    // A comprehension's element function stands where no position can give it a
                    // type: no entry of the callee fits the ordinary arguments (the source is
                    // neither an array nor a range), so the lambda has no function type to take
                    // its parameters from. What the program got wrong is the source, and that is
                    // what the report names: "the source has type 'int', which has no elements to
                    // take". Reporting the parameter here instead would say "nothing here expects
                    // a function type", which is true of the position and says nothing about the
                    // source the program actually wrote.
                    const Type *source = normInputTypes.empty() ? nullptr : normInputTypes.front();
                    diags_->of(SemanticDiag::ComprehensionSourceRefused)
                        .atOrigin(withInputs[i].expr->origin())
                        .commit(source != nullptr ? source->toString() : std::string("void"));
                    throw BuildAbortException();
                }
                const size_t diagsBefore = diags_->count();
                try {
                    withInputs[i].node =
                        visitInPosition(withInputs[i].expr, usable ? wanted : nullptr);
                } catch (const BuildAbortException &) {
                    // The element expression of a comprehension failed: the report names the
                    // element and where it is, and says which comprehension's elements were being
                    // built -- the secondary label an instance of a generic function carries
                    // (instantiateGeneric), so the reader is told the element type beside the
                    // error. The element type is the source array's (`[e for x in xs]` with `xs:
                    // string[]` has elements of type `string`).
                    if (isElementFunction(withInputs[i].expr) && !normInputTypes.empty()) {
                        const ArrayType *source = asArrayType(normInputTypes.front());
                        if (source != nullptr) {
                            diags_->addRelatedToErrorsFrom(
                                diagsBefore,
                                DiagLabel{
                                    SourceRange{withInputs[i].expr->origin()},
                                    std::format(
                                        "in a list comprehension whose elements have type '{}'",
                                        source->elemType()->toString()),
                                    ""},
                                3);
                        }
                    }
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
    // A `with` parameter declared `var` takes the caller's variable too (design principles 4.4,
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
        if (!genericDrefs_.contains(targetNode)) {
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
                if (node == nullptr || !isDrefNode(node)) {
                    continue;
                }
                if (with && restTemplate != nullptr && callableName(node)) {
                    continue;
                }
                if (genericDrefs_.contains(node)) {
                    // The name of a generic function (design principles 5.5). A callee
                    // with one known signature says which function it expects; a generic
                    // callee solves for it with its other arguments (resolveGenericCall);
                    // an operator tries the instances its other arguments suggest
                    // (settleGenericOperatorArguments). Any other callee says nothing.
                    const bool later = genericDrefs_.contains(targetNode) ||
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
                node_handle_t chosen{};
                if (boundWithArgs_.contains(node)) {
                    // `apply(scale<2>, x)`: the partial application the parameter asks for.
                    chosen = partialApplicationOf(
                        node,
                        inputs[i].expr,
                        expected != nullptr && expected->code() == TypeCode::Function
                            ? tt::as_ptr<FunctionType>(expected)
                            : nullptr);
                }
                if (chosen == nullptr && expected != nullptr &&
                    expected->code() == TypeCode::Function) {
                    chosen =
                        overloadValueFor(node, tt::as_ptr<FunctionType>(expected), inputs[i].expr);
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

    // Design principles 3.8: an argument enters a `T?` / `T!` parameter by itself, `null`
    // too, and `[]` takes the element type of its parameter. A callee is first tried with the
    // argument types as they are, so that among overloads an exact match wins (`f(5)` with
    // `f(x: int)` and `f(x: int?)`); then with every argument that enters its parameter
    // counted as having the parameter's type. The CASTs are added once the callee is known
    // (enterParameters below).
    // DESIGN-QUESTION(entering-operator-args): operators are not tried this way. Their
    // parameter types are computed from the arguments by C++ resolvers, so there is no
    // target type before a resolver has accepted the arguments (`append(xs, 5)` with
    // `xs: (int?)[]` still needs `5 as int?`, and `len([])` keeps `[]` without an element
    // type). The alternative is to let a resolver name the type it would accept.
    const auto enteringTypes = [&](FunctionType *funcType,
                                   const std::vector<Argument> &inputs,
                                   const type_vec_t &types,
                                   bool with) {
        type_vec_t entered = types;
        const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
        for (size_t i = 0; i < entered.size() && i < count; ++i) {
            Type *param      = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
            const bool isVar = with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
            if (isVar || param == nullptr || param->assignableFrom(entered[i])) {
                continue;
            }
            if (entersImplicitly(param, entered[i])) {
                entered[i] = param;
                continue;
            }
            // A literal takes the parameter's type when its value can be one of it (design
            // principles 5.1); whether the value fits is checked when the CAST is made.
            std::optional<literal::Value> value;
            if (i < inputs.size()) {
                value = literalValueOfExpr(inputs[i].expr);
            }
            if (value.has_value() && literal::kindEnters(*value, param)) {
                entered[i] = param;
                continue;
            }
            // A literal in a position of `T[..]` is the element (design principles 5.4): the
            // position states an element type and no dimension, so the value takes the element
            // type it can be, and the rank-zero value the slot holds is made where the argument
            // enters (coerceTo). Without this, `show(1.0)` with `v: f32[..]` has no candidate at
            // all, and the writing the principle promises cannot be compiled.
            if (value.has_value()) {
                if (Type *element = rankZeroElementOf(param);
                    element != nullptr && literal::kindEnters(*value, element)) {
                    entered[i] = param;
                    continue;
                }
            }
            // An array or struct literal is a position with an expected type too (design
            // principles 5.1): `pick([1.0])` with `xs: f32[]`, `norm({ x: 1.0 })` with a
            // struct parameter. Its elements are converted once, from the values they were
            // written as, when the callee is known (enterParameters, coerceTo); a literal that
            // does not fit is refused there, and one that does not fit at all stays a name
            // without a matching function.
            if (i < inputs.size() &&
                compositeLiteralEntersIn(inputs[i].node, param, inputs[i].expr)) {
                entered[i] = param;
            }
            // A range where the parameter wants the array of its integers enters through the
            // conversion the library declares for it (design principles 5.4): the position states
            // the array, and the range answers it. What the candidate is asked with is that array
            // -- `int[]` -- and not the parameter's own text: a parameter whose element is still a
            // variable (`xs: T[]`) takes its type from the array the argument becomes, and passing
            // the pattern back would bind the variable to itself. The conversion itself is made
            // once the callee is known (enterParameters, coerceTo), here as for every entrance.
            if (rangeEntersArray(param, entered[i])) {
                entered[i] = rangeArrayType();
            }
        }
        return entered;
    };
    // The argument types a candidate is read against: a headed block's own value states the type
    // its position writes (design `docs/design/graph-editing/README.cn.md` 2, 15.1), so this
    // argument is read as its parameter's own type -- a declaration, not a value entering the
    // type. Only the block's mark says so: every other argument is the type it was written
    // with, compared exactly as before, and the value is not converted (the call builder states
    // the type on the node once a candidate is chosen).
    const auto declaredArgumentTypes =
        [&](FunctionType *funcType, std::vector<Argument> &inputs, type_vec_t types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < types.size() && i < count && i < inputs.size(); ++i) {
                if (inputs[i].expr != nullptr &&
                    GCT::Tree::of(inputs[i].expr)->isBlockValue(inputs[i].expr)) {
                    types[i] = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                }
            }
            return types;
        };
    const auto accepts = [&](FunctionType *funcType, bool entering) {
        StaticFuncTypeResolver resolver(funcType);
        if (!entering) {
            return resolver
                .resolve(
                    declaredArgumentTypes(funcType, withInputs, withInputTypes, true),
                    declaredArgumentTypes(funcType, normInputs, normInputTypes, false))
                .has_value();
        }
        return resolver
            .resolve(
                declaredArgumentTypes(
                    funcType,
                    withInputs,
                    enteringTypes(funcType, withInputs, withInputTypes, true),
                    true),
                declaredArgumentTypes(
                    funcType,
                    normInputs,
                    enteringTypes(funcType, normInputs, normInputTypes, false),
                    false))
            .has_value();
    };
    // The node a call links for one argument. An argument that reads a variable is linked from
    // the read taken where the argument is written (`early`), because an argument after it may
    // write that variable (design principles 3.3, `f(c, g(c))`); every other argument is linked
    // as the value it holds. A conversion that puts the value into its parameter's form belongs
    // on this node and not on `node`: converting `node` alone left the link carrying the
    // unconverted early read, so the built graph said a call received a `string` where its
    // parameter takes a `string?` (defect A3, the `var` argument before a computed argument).
    const auto linkedNode = [](Argument &input) -> node_handle_t & {
        return input.early != nullptr ? input.early : input.node;
    };
    // The dimension names a call binds (design principles 5.4), remembered for the shape check of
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
            // not as a conversion the program wrote (design principles 5.4,
            // `Builder::refineExtentNodeOf`). This check is not a conversion either: it is its own
            // shape check, an operator that may fault, which is why a program
            // that declares `f32[n - w + 1]` and is called with `f32[6]` compiles and fails at the
            // call when the value does not have that shape.
            node_handle_t &refinedArg = linkedNode(*arg.input);
            refinedArg = refineExtentNodeOf(valueOf(refinedArg), refined, arg.input->expr);
            (*arg.types)[arg.index] = refined;
        }
        const auto enter = [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < inputs.size() && i < count; ++i) {
                Type *param      = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                const bool isVar = with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
                // A headed block's own value states the type its position writes (design
                // `docs/design/graph-editing/README.cn.md` 2, 15.1): the block is where the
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
        // (`builder_decorators.cpp#Builder::lowerDecoratedGraphValue`). So the type here is a
        // function by that refusal, and the check states it where the cast spends it: a decorator
        // that answers something else is a program the builder has already reported, never a
        // value that reaches this line.
        Type *decoratorValueType = nodeTypeOf(decoratorInvoke);
        GUARD(
            decoratorValueType != nullptr && decoratorValueType->code() == TypeCode::Function,
            "The value a decorator's invocation answers must be a function.");
        FunctionType *factoryType = tt::as_ptr<FunctionType>(decoratorValueType);
        if (!accepts(factoryType, false) && !accepts(factoryType, true)) {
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
        targetNode = addCallSite(currGraph_, factoryType->exitType());
        linkNodes(LinkType::With, decoratorInvoke, targetNode);
        // The call is written in the program: it is located where it is written, not where
        // the function's decorators left it.
        registerCallExpressionOrigin(context_, targetNode, gct, "gir.link.call");
        targetFuncType = factoryType;
    };

    // Design principles 5.7: an instance also uses the operators of the module that declares
    // the operand's type, so a module can offer its type and its operators together. The types
    // of the instance are concrete now, and the set is built from them, so an overload found
    // both there and through an import of this module stays one candidate.
    oper_group_ptr_t calleeGroup;
    if (isDrefNode(targetNode)) {
        const auto &drefTarget = nodeGraphOf(targetNode)->drefTarget(targetNode);
        if (std::holds_alternative<oper_group_ptr_t>(drefTarget)) {
            const auto &ops = std::get<oper_group_ptr_t>(drefTarget);
            // The rules of that group are half of the name's overload set below (design
            // principles 6.4), so the set is asked with them: the same question the group's own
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

    // A call with an argument of type `never` never runs (design principles 3.9):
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
            gct->at(0) == nullptr || gct->at(0)->type() != GCT::NodeKind::DREF ||
            gct->at(0)->name() != "__idx__") {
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

    // An operator with overloads of the program: one of them, or the built-in group below.
    // `a != b` by an overload of `==` is the negation of that call (`negateResult`).
    compile_graph_ptr_t operatorOverload = nullptr;
    bool negateResult                    = false;
    if (auto overloads = operatorOverloads_.find(targetNode);
        overloads != operatorOverloads_.end()) {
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
        operatorOverload = chooseOperatorOverload(
            overloads->second,
            withInputs,
            normInputs,
            withInputTypes,
            normInputTypes,
            gct,
            accepts);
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
        // A call of a generic function: the argument types select (and, the first time,
        // build) the instance, which is then called like any other function. A name with
        // several generic functions of it is a set of overloads like any other: the one whose
        // parameters take these arguments is the call (design principles 4.4).
        const generic_template_ptr_t chosenTemplate = chooseGenericOverload(
            genericOverloadsOf(targetNode),
            withInputs,
            normInputs,
            withInputTypes,
            normInputTypes,
            gct);
        if (chosenTemplate != nullptr &&
            (withInputs.size() < chosenTemplate->funcType->withTypesCount() ||
             std::any_of(withInputs.begin(), withInputs.end(), [](const Argument &a) {
                 return a.left;
             }))) {
            completeWithFor(
                chosenTemplate.get(),
                "",
                chosenTemplate->funcType,
                withInputs,
                withInputTypes);
        }
        targetGraph = resolveGenericCall(
            chosenTemplate,
            withInputs,
            normInputs,
            withInputTypes,
            normInputTypes,
            gct,
            expectedResult);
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
        // (design principles 10.4). The instance's body stays the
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
                targetOperator = *resolved;
                if (inPlaceCalls_.contains(gct)) {
                    // Written by inPlaceRebindingOf, which checked that this kernel has an
                    // in-place form: the call works on the array var/take hands it. The form is
                    // an operator of its own and the table named it here (`setInPlaceForm`
                    // interned it when the module declared the pair), so the id is the same
                    // answer it gave then -- the declaration records it, and the node is built
                    // from the id.
                    const auto form =
                        camel::core::OperatorTable::instance().inPlaceForm(targetOperator->uri());
                    GUARD(form.has_value(), "An in-place rebinding lost its in-place form.");
                    targetOperator = std::make_shared<OperatorIndex>(
                        targetOperator->name(),
                        targetOperator->funcType(),
                        *form,
                        camel::core::OperatorTable::instance().intern(*form));
                }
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
            // below as it is for a function that is no instance (design principles 5.4).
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
            // Overloads are tried in two passes (design principles 5.1): first with the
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
            // (design principles 4.4), not as an ordinary mismatch.
            std::vector<std::pair<std::string, std::string>> unmetConditions;
            const auto signatureOf = [&](const compile_graph_ptr_t &g) -> FunctionType * {
                if (auto it = decoratedOf_.find(g.get()); it != decoratedOf_.end()) {
                    // `decoratedOf_` is written in one place, with the graph
                    // `buildDecoratedGraph` returned (`builder.cpp#Builder::visitFuncNode`), and
                    // that function sets the graph's exit type from the value its decorators
                    // answered only after refusing one that is not a function
                    // (`builder_decorators.cpp#Builder::buildDecoratedGraph`). The exit type is
                    // therefore a function by that refusal; the check states it where the cast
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
            // rule an ordinary parameter follows one type further out (design principles 4.4,
            // 5.6). It is decided here, at the call, because the pack's element type is the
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
            // full arity (design principles 4.4): the call is completed for each declaration with
            // the defaults that declaration registers, and the arguments of the one chosen are
            // the completed ones.
            const std::vector<Argument> writtenWith = withInputs;
            const type_vec_t writtenWithTypes       = withInputTypes;
            std::unordered_map<const void *, std::pair<std::vector<Argument>, type_vec_t>>
                completedWith;
            const auto leavesOut = [&](FunctionType *funcType) {
                return writtenWith.size() < funcType->withTypesCount() ||
                       std::any_of(
                           writtenWith.begin(),
                           writtenWith.end(),
                           [](const Argument &a) { return a.left; });
            };
            for (const bool entering : {false, true}) {
                if (targetGraph || chosenDecorated) {
                    break;
                }
                std::vector<compile_graph_ptr_t> fitted;
                for (const auto &g : *graphs) {
                    FunctionType *funcType = signatureOf(g);
                    withInputs             = writtenWith;
                    withInputTypes         = writtenWithTypes;
                    if (leavesOut(funcType) &&
                        !completeWithFor(g.get(), "", funcType, withInputs, withInputTypes)) {
                        continue;
                    }
                    if (!accepts(funcType, entering)) {
                        continue;
                    }
                    completedWith[g.get()] = {withInputs, withInputTypes};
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
                                withValues.emplace(std::string(g->funcType()->argNameAt(i)), value);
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
                    // chooses between them. The signatures shown are the ones the call would
                    // be made with, decorated forms included.
                    // Overloads told apart by their conditions are listed each with the condition
                    // it wrote (design principles 4.4).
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
                        rejectAmbiguousCall(graphs->front()->name(), argumentTypes, listed, gct);
                    }
                    std::vector<FunctionType *> candidates;
                    candidates.reserve(fitted.size());
                    for (const auto &g : fitted) {
                        candidates.push_back(signatureOf(g));
                    }
                    rejectAmbiguousCall(graphs->front()->name(), argumentTypes, candidates, gct);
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
            }
            if (!targetGraph && !chosenDecorated) {
                yieldToPipe(gct);
                if (!unmetConditions.empty()) {
                    // Every candidate that took the arguments was made inapplicable by its
                    // condition. The report names each candidate and the condition it wrote
                    // (design principles 4.4: the call-site error lists the unmet conditions).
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
                diags_->of(SemanticDiag::NoMatchingFunction)
                    .atOrigin(gct->origin())
                    .commit(argTypesStr, overloadsStr);
                throw BuildAbortException();
            }
            if (chosenDecorated) {
                callDecorated(chosenDecorated);
            } else {
                currGraph_->addDependencyGraph(targetGraph);
                targetNode     = createFuncDataNode(targetGraph, false, true);
                targetFuncType = targetGraph->funcType();
                // The call of the wrapper a library declares is the call that reaches the
                // operator taking the element function: the parameter's type is what says the
                // body's value is dropped (rejectValueDroppedByParameter).
                rejectValueDroppedByParameter(targetFuncType, withInputs);
            }
        } else if (std::holds_alternative<oper_group_ptr_t>(drefTarget)) {
            auto ops = std::get<oper_group_ptr_t>(drefTarget);
            // The name the reports use for this call. `a != b` resolves in `==`'s group
            // (operatorDrefOf) but the program wrote `!=`, and a report about a call that
            // failed names the operator that failed: for every other call this is the group's
            // own name, unchanged.
            const char *negatedWhole       = negatedWholeOf(writtenGroup);
            const std::string &reportGroup = negatedWhole != nullptr ? writtenGroup : ops->name();
            // `a != b` over the built-in `==`: the group resolved here is `==`'s (operatorDrefOf),
            // and what that gives is negated at the end of this call, over this one result
            // (`negateResult`, below). Its single reader is there, so the built-in path needs
            // no entry in negatedEqualities_.
            if (negatedWhole != nullptr && ops->name() == negatedWhole) {
                negateResult = true;
            }
            if (auto expanded = explicitOperatorTypes_.contains(targetNode)
                                    ? nullptr
                                    : expandTreeCall(ops, withInputs, normInputs, gct)) {
                LEAVE("LINK");
                return expanded;
            }
            if (ops->name() == "__rule_generic") {
                // The maker of a rule whose head declares type parameters: its sides are generic
                // functions, which have no value, so it takes their templates and is called with
                // the id they are registered under (design principles 5.5).
                settleGenericRuleMaker(normInputs, normInputTypes, gct);
            }
            if (ops->name() == "__rule") {
                // The maker of a rule whose head declares no type parameters: the call keeps its
                // two function values and the rule value is an ordinary rule, but the two graphs
                // are registered in the table of rule templates too, so a transform that picks
                // between the laws of one key can find a law whose parameter types name a type
                // ( two laws of one key are told apart by their parameter
                // types). The call itself is not changed: an ordinary rule stays ordinary.
                settleRuleMaker(normInputs, normInputTypes, gct);
            }
            if (ops->name() == "__fact") {
                // The maker of a fact whose head declares type parameters: the functions it is made
                // of are generic, and this call is the instance of its query, so the type arguments
                // they are made at are the ones that instance was resolved with (rewrite design
                // 7.5; design principles 5.9).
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
            // Design principles 5.1: a literal operand takes the type of the other operand
            // (`x * 2 + 1` with `x: f32`). Done before the resolvers see the arguments,
            // because a resolver matches types exactly. Only a binary arithmetic or
            // comparison operator relates its operands so: the operands of a tuple or an
            // array are independent, and a with-argument has a parameter of its own.
            if (withInputs.empty() && normInputs.size() == 2) {
                adaptLiteralOperands(ops->name(), normInputs, normInputTypes, gct);
            }
            // The two lists the resolution reads besides the argument types. Taking the explicit
            // type arguments consumes them, so this is asked here, where the call resolves.
            auto resolutionInputs = takeCallResolutionInputs(targetNode, withInputs, normInputs);
            // Candidates that took the arguments but whose own `when` condition is false: if no
            // other candidate applies, the call is reported as one whose conditions are unmet
            // (design principles 4.4), not as an ordinary mismatch and never by writing order.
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
            // and more than one is a call with no answer (design principles 4.4:
            // "带 `when` 的候选都适用时，调用处报
            // 歧义，列出两条候选与各自成立的条件"). The declaration-time check asks about one type
            // at a time, so this is the first place the pair can be seen.
            std::vector<std::string> ambiguousConditions;
            // `a op= b` is `a = a op b`: the plain operator is the value node, and the write
            // stores it, so a compound assignment is rewritten before the group is asked for an
            // overload of its own. Whether the store may update the place in memory is the memory
            // planner's question, not a compound operator's (design principles 4.2). Rewriting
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
            auto res = resolveGroupedCall(
                ops,
                resolutionInputs.explicitTypes,
                expectedResult,
                withInputTypes,
                normInputTypes,
                resolutionInputs.statics,
                unmetConditions,
                &ambiguousConditions,
                &withInputs);
            if (res.has_value()) {
                checkIndexAxis();
                // The with arguments the rule took are the ones it completes (design principles
                // 4.4: a parameter with a default may be left out).
                for (const auto &[ruleUri, rule] : ops->resolvers()) {
                    FunctionType *declared = rule->fixedSignature() != nullptr
                                                 ? rule->fixedSignature()
                                                 : rule->declaredSignature();
                    if (ruleUri == (*res)->uri() && declared != nullptr &&
                        (withInputs.size() < declared->withTypesCount() ||
                         std::any_of(withInputs.begin(), withInputs.end(), [](const Argument &a) {
                             return a.left;
                         }))) {
                        completeWithFor(nullptr, ruleUri, declared, withInputs, withInputTypes);
                    }
                    if (ruleUri != (*res)->uri() || declared == nullptr) {
                        continue;
                    }

                    // A `with` parameter the declaration marks `constas` selects the instance of
                    // the declaration, so what is written at its position has to be a value the
                    // compiler works out before the program runs (design principles 5.4). A call of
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
                        // A value the compiler works out where it stands: a literal, a constant a
                        // name holds, a compile-time value handed on, or a call of a pure function
                        // that reduces to one. The same set `takeConstasValues` accepts.
                        bool constant = argument.expr != nullptr &&
                                        argument.expr->type() == GCT::NodeKind::DATA;
                        if (!constant && argument.node != nullptr) {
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
                // A name the call did not settle has no value: `reduce<add, 0>` over an array is a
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
                // A literal operand takes the other operand's type in a named operator call too:
                // `add(x, 2.0)` with an f32 tensor is the f32 sum, as `x * 2.0` already is
                // (design principles 5.1). Tried only where the first resolution failed, so an
                // operand of another meaning in the same position - an index, a shape - keeps its
                // type, and a predicate that still does not fit reports as it always did. The
                // adapted call is resolved again; when that fails too, the original report stands.
                std::vector<Argument> retriedInputs = normInputs;
                type_vec_t retriedTypes             = normInputTypes;
                adaptLiteralOperands(ops->name(), retriedInputs, retriedTypes, gct, true);
                if (retriedTypes != normInputTypes) {
                    std::vector<StaticArg> retriedStatics;
                    retriedStatics.reserve(retriedInputs.size());
                    for (const Argument &input : retriedInputs) {
                        retriedStatics.push_back(staticArgOf(input.node));
                    }
                    // The adapted call is tried with its own candidates and its own conditions;
                    // its answer is dropped when it fails, because the report the call gets is
                    // about the arguments the program wrote (the conditions below stand too).
                    // An ambiguity it finds is not such an answer and is reported below.
                    std::vector<std::pair<std::string, std::string>> retriedUnmet;
                    auto retried = resolveGroupedCall(
                        ops,
                        resolutionInputs.explicitTypes,
                        expectedResult,
                        withInputTypes,
                        retriedTypes,
                        retriedStatics,
                        retriedUnmet,
                        &ambiguousConditions);
                    if (retried.has_value()) {
                        normInputs     = std::move(retriedInputs);
                        normInputTypes = std::move(retriedTypes);
                        resolutionInputs.statics = std::move(retriedStatics);
                        res            = retried;
                    }
                }
            }
            if (!res.has_value()) {
                // A range in a position a declared rule writes as an array reaches that rule
                // through the conversion the library declares (design principles 5.4): the group
                // is asked again with the array the range converts to, `int[]`, in those positions
                // only. The answer is the rule's; the conversion itself is made when the chosen
                // rule's parameters are entered (enterParameters, coerceTo), as for every other
                // entrance. Tried only where the first resolution failed, so a call that already
                // has an answer keeps it.
                type_vec_t enteredTypes = rangeEnteredTypes(ops, normInputTypes);
                if (enteredTypes != normInputTypes) {
                    // The argument nodes stay the ones written: only the types the rules are
                    // asked about change.
                    auto held      = normInputTypes;
                    normInputTypes = enteredTypes;
                    std::vector<std::pair<std::string, std::string>> enteredUnmet;
                    std::vector<StaticArg> sameStatics = resolutionInputs.statics;
                    auto answered                      = resolveGroupedCall(
                        ops,
                        resolutionInputs.explicitTypes,
                        expectedResult,
                        withInputTypes,
                        normInputTypes,
                        sameStatics,
                        enteredUnmet,
                        &ambiguousConditions);
                    if (answered.has_value()) {
                        res = answered;
                    } else {
                        normInputTypes = std::move(held);
                    }
                }
            }
            if (!ambiguousConditions.empty()) {
                // The candidates are listed each with the condition it wrote, sorted, so that
                // two files holding one program with the declarations in the two orders report
                // one and the same diagnostic.
                rejectAmbiguousCall(reportGroup, argumentTypes(), ambiguousConditions, gct);
            }
            if (!res.has_value() && withInputs.empty()) {
                // `x == null` / `x != null` over a `T?`: the tag of `x`, not a comparison of
                // two values (design principles 3.8). The group asked about is the one the
                // program wrote: the DREF's own is `==`'s for the built-in rule, and `x != null`
                // would lose its negation to it.
                const std::string nullGroup = writtenGroup.empty() ? ops->name() : writtenGroup;
                if (node_handle_t test =
                        nullComparison(nullGroup, gct, normInputs, normInputTypes)) {
                    LEAVE("LINK");
                    return test;
                }
            }
            if (!res.has_value()) {
                yieldToPipe(gct);
                if (!unmetConditions.empty()) {
                    // Every candidate whose parameters took the arguments was made inapplicable
                    // by its own `when` (design principles 4.4: a rule that does not apply is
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
                        conditions +=
                            (conditions.empty() ? "" : "; ") + signature + " — when " + text;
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
                // it cannot infer (design principles 5.1, 5.2). The candidate that would have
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
                const auto groupCallsItsArgument = [](const auto &group) {
                    const auto &table = camel::core::OperatorTable::instance();
                    for (size_t rule = 0; rule < group.resolvers().size(); ++rule) {
                        const camel::core::OperId oper = group.operAt(rule);
                        if (oper != camel::core::kNoOper && table.callsGraphs(oper)) {
                            return true;
                        }
                    }
                    return false;
                };
                const bool groupCallsGraphs = groupCallsItsArgument(*ops);
                for (const auto *inputs : {&withInputs, &normInputs}) {
                    for (const Argument &input : *inputs) {
                        Type *type = valueTypeOf(nodeTypeOf(input.node));
                        if (type == nullptr || type->code() != TypeCode::Function) {
                            continue;
                        }
                        const auto *func   = tt::as_ptr<FunctionType>(type);
                        bool takesVariable = false;
                        for (size_t i = 0; i < func->normTypesCount(); ++i) {
                            takesVariable = takesVariable || func->normIsVarAt(i);
                        }
                        if (groupCallsGraphs && takesVariable) {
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
                // say the right thing (grad's NotDifferentiable, 9.9).
                std::vector<std::string> reasons;
                std::optional<SemanticDiag> dedicated;
                bool mixedDiagnostics = false;
                for (const auto &[uri, resolver] : ops->resolvers()) {
                    if (auto reason = resolver->explainCallRejection(
                            resolutionInputs.explicitTypes,
                            expectedResult,
                            withInputTypes,
                            normInputTypes,
                            resolutionInputs.statics)) {
                        if (std::ranges::find(reasons, *reason) == reasons.end()) {
                            if (auto diag = resolver->rejectionDiag()) {
                                if (dedicated.has_value() && *dedicated != *diag) {
                                    mixedDiagnostics = true;
                                } else {
                                    dedicated = diag;
                                }
                            } else {
                                mixedDiagnostics = true;
                            }
                            reasons.push_back(std::move(*reason));
                        }
                    }
                }
                if (!reasons.empty()) {
                    if (dedicated.has_value() && !mixedDiagnostics) {
                        diags_->of(*dedicated)
                            .atOrigin(gct->origin())
                            .commit(strutil::join(reasons, "; "));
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
                // (design principles 5.7), so the message names the modules involved.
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
                // carries the verdict alone (design principles 10.2).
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
                // The overloads of the program are part of the set (design principles 10.2).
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
                diags_->of(SemanticDiag::NoMatchingFunction)
                    .atOrigin(gct->origin())
                    .commit(argTypesStr, overloadsStr);
                throw BuildAbortException();
            }
            targetOperator = *res;
            // `range(a, b, step)` is the integers `a`, `a + step`, ... below `b` (design
            // principles 4.2), so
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
            // of a range, refused where the step is written (design principles 5.4 for the
            // slice, 4.2 for the range). The two spellings of the node are one node -- the
            // subscript's
            // `__slice__` and the function form's `slice(t, axis, start, end, step, written)`, both
            // the core's `:op/slice_sub`, or `:op/slice_str` on a string -- so the check reads the
            // node and not the spelling: one fault has one answer, the catalog's `SliceStepZero`,
            // with the caret under the step. "This is a slice" is the operator record's answer
            // (`Record::subscript`), which the three operators state where they are registered: no
            // file spells one of their URIs, and none of them has an id. The step is the node's
            // fifth ordinary argument (the
            // value, the axis, the two bounds, the step; the sixth is the mask that says which of
            // the two bounds were written, and a call that stops at five words wrote no mask, so it
            // is read as "both bounds", 3). A step that is not constant is a fault of the run
            // instead (RuntimeDiag::InvalidArgument, and a tensor's own slice checks its step with
            // the shape facts it holds).
            if (camel::core::OperatorTable::instance().subscriptFormOf(targetOperator->oper()) ==
                    camel::ops::SubscriptForm::Slice &&
                normInputs.size() >= 5 && normInputs.size() <= 6 && withInputs.empty() &&
                gct->size() >= 1 && gct->at(0)->type() == GCT::NodeKind::DREF) {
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
            if (inPlaceCalls_.contains(gct)) {
                // Written by inPlaceRebindingOf, which checked that this overload has an
                // in-place form: the call works on the array:var/take hands it.
                const auto form =
                    camel::core::OperatorTable::instance().inPlaceForm(targetOperator->uri());
                GUARD(form.has_value(), "An in-place rebinding lost its in-place form.");
                targetOperator = std::make_shared<OperatorIndex>(
                    targetOperator->name(),
                    targetOperator->funcType(),
                    *form,
                    camel::core::OperatorTable::instance().intern(*form));
            }
            rejectLiteralConversion(ops->name(), targetOperator->funcType(), normInputs, gct);
            // The empty literal `[]` stated no element type where it was written, and the type
            // argument the call wrote is what fixes it now (`show::<f32>([])` has an `f32[]`
            // argument, not the `void[]` it was built as): it takes the type of the parameter it
            // stands at, the way it takes the type of any other position it stands in (design
            // principles 3.8, 5.1). An argument already of the parameter's type is left as it is.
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
                    // it is not an argument that fits no parameter (design principles 4.4).
                    if (containsTypeVar(targetOperator->funcType())) {
                        continue;
                    }
                    // The argument does not take the parameter the call's own type arguments leave
                    // it, and nothing has been reported for it: a call whose argument does not fit
                    // is a call with no instance, the same report an ordinary call gives (design
                    // principles 4.4). Swallowing it here lets the call through with a value of a
                    // type its parameters never accepted -- a draft of one function type committed
                    // as another, for one.
                    std::string overloadsStr = "\n    " + targetOperator->name() + ": " +
                                               (targetOperator->funcType() != nullptr
                                                    ? targetOperator->funcType()->toString()
                                                    : std::string("?")) +
                                               "\n";
                    diags_->of(SemanticDiag::NoMatchingFunction)
                        .atOrigin(gct->origin())
                        .commit(argumentTypes(), overloadsStr);
                    throw BuildAbortException();
                }
            }
            // A parameter that hands back nothing drops the value the body of the function at it
            // ends with (rejectValueDroppedByParameter; design principles 11.3).
            rejectValueDroppedByParameter(
                argumentSignature != nullptr ? argumentSignature : targetFuncType,
                withInputs);
            // A range at a position this rule writes as an array is the array here, not the range
            // it was written as: the rule was chosen with the array the conversion makes
            // (`rangeEnteredTypes`), and the operand the node reads is that converted value, so
            // that what the node says about its inputs -- its index-semantics instance among them
            // -- is what it says when the program writes the array itself. A range at a position
            // that states no array (`f(x: T)`) keeps its own type and is passed as the value it
            // is: a range enters an array position only where the expected type writes the array
            // shape (design principles 5.4, ranges are values).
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
            // when the program runs (CallSpec::checkFormat; design principles 5.4).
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
            for (const auto *inputs : {&withInputs, &normInputs}) {
                for (const Argument &input : *inputs) {
                    Type *type = valueTypeOf(nodeTypeOf(input.node));
                    if (callsArguments && takesVariable(type)) {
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
            if (targetOperator->uri() == camel::execute::kAttemptTransformUri) {
                // `attempt(f)` (design principles 3.9) is a function transform and not a node:
                // the call gives a function value whose body is the marked call of `f`. What the
                // value captures is the argument, so no operand of this graph stands for it.
                node_handle_t transformed = attemptFunctionValue(normInputs[0], gct);
                LEAVE("LINK");
                return transformed;
            }
            if (!resolutionInputs.explicitTypes.empty()) {
                // A call whose answer is a fact of the type arguments it names and which reads no
                // operand (`extent_of::<float[2, 3]>()` is `[2, 3]`) is settled here: the rule is
                // asked what it answers about those arguments (`settledAnswerOf`), and the graph
                // holds that answer. A node keeps the instantiated type of the call but not the
                // type argument it was written with, so nothing at run time could answer it. That
                // is also why such an operator carries no kernel
                // (`src/builtin/operators/struct.cpp`): the answer exists before the node would.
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
                    node_handle_t settledNode = draft.ref(draft.materializeStaticValue(
                        settled->value,
                        answerType,
                        runtime::kGCNodeFlagConstant));
                    registerNodeOrigin(context_, settledNode, gct->at(0), "gir.link.oper");
                    LEAVE("LINK");
                    return settledNode;
                }
            }
            // Entering is the step the **compiler** inserts to make two types meet, and it always
            // succeeds (design principles 5.1, "entering is not a conversion"). A program that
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
            stampPermissions(targetNode);
            // An operator declared macro runs in std::macro once its inputs are static, like a call
            // of a macro function.
            if (targetIsMacro) {
                setNodeMacro(targetNode, true);
            }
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
        // A stream's value is its step function (StreamType::stepType), so a call of a stream is
        // one pull: the element with the rest of the stream, or `null` at the end. The call reads
        // the signature the stream type gives it, and nothing is converted -- the value already
        // is that function value -- so no arguments are taken and `s()` is the form.
        if (dataType != nullptr && dataType->code() == TypeCode::Stream) {
            // A pull is one consumer of the stream (design principles 5.4: a stream is read once on
            // each execution path), the other being a `for` over it; the check on the built graph
            // reads this pull from the data edge the call writes.
            dataType = tt::as_ptr<StreamType>(dataType)->stepType();
        }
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
        if (!accepts(funcType, false) && !accepts(funcType, true)) {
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
        node_handle_t invokeNode = addCallSite(currGraph_, funcType->exitType());
        linkNodes(LinkType::With, targetNode, invokeNode);
        std::vector<camel::source::origin_id_t> callInputs;
        if (auto *sourceContext = context_ ? context_->sourceContext().get() : nullptr) {
            auto calleeOrigin = sourceContext->resolveGirNodeOrigin(draftDebugKey(targetNode));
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
    }

    // A built-in operator reads the argument types its signature names (the arguments are not
    // converted on the way in). Two entrances are the exception, and both go through
    // `Builder::coerceTo`, the one place a value's type is made to fit a position. A struct value
    // that enters a struct parameter is the first (design principles 5.2): an unnamed value is
    // copied into the named type, field by field and by name, so the operator reads the layout it
    // was given. The second is the edge between `T` and `T[..]` (design principles 5.4): the slot
    // of the open rank holds a rank-zero array, and the value of the element type is wrapped into
    // one as it enters -- and read back out when an open-rank argument enters a parameter of the
    // element type. A call argument is the one entrance that is not a position's own `coerceTo`,
    // so without this the callee would read a slot that holds the element as if it were an array.
    const auto enterConvertedParameters = [&](FunctionType *funcType) {
        const auto enter = [&](std::vector<Argument> &inputs, type_vec_t &types, bool with) {
            const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < inputs.size() && i < count; ++i) {
                Type *param = with ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                if (param == nullptr || types[i] == nullptr || param->equals(types[i])) {
                    continue;
                }
                const bool structEnters =
                    param->code() == TypeCode::Struct && types[i]->code() == TypeCode::Struct;
                if (!structEnters && !isRankZeroEdge(param, types[i])) {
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

    // `s->tee<n>` reads one stream from two places: the two streams it gives share one buffer,
    // which holds the elements one side has read and the other has not (design principles 5.4).
    // `n` says how wide that buffer is expected to be -- a hint the executor may exceed by growing
    // the buffer -- but no buffer holds fewer than one element, the one being handed over, so a
    // constant width below 1 is refused where it is written, as a constant step of 0 is. A width
    // that is not constant is the executor's to take: it is a hint, and the executor clamps it and
    // grows the buffer, so it never faults. The callee is the library's `tee`, the only function of
    // that name whose stream it splits: a program's own function of that name is left alone.
    // The callee's name without the instantiation a generic function carries (`stream::tee<int>`),
    // so a check for a library function names it as it is written.
    const auto baseGraphName = [](const std::string &name) {
        const size_t generic = name.find('<');
        return generic == std::string::npos ? name : name.substr(0, generic);
    };
    if (targetGraph != nullptr && baseGraphName(targetGraph->name()) == "stream::tee" &&
        normInputs.size() == 1 && withInputs.size() == 1 && targetFuncType->normTypesCount() == 1 &&
        targetFuncType->normTypeAt(0) != nullptr &&
        targetFuncType->normTypeAt(0)->code() == TypeCode::Stream) {
        const auto widthBelowOne = [](const data_ptr_t &data) {
            if (const auto integer = std::dynamic_pointer_cast<LongData>(data);
                integer != nullptr) {
                return integer->data() < 1;
            }
            const auto integer = std::dynamic_pointer_cast<IntData>(data);
            return integer != nullptr && integer->data() < 1;
        };
        if (widthBelowOne(constantOfNode(withInputs[0].node))) {
            // The caret is under the width, the argument that says why the call can never be right.
            const GCT::node_ptr_t &widthExpr = withInputs[0].expr;
            const auto where                 = widthExpr != nullptr && widthExpr->origin() != 0
                                                   ? widthExpr->origin()
                                                   : gct->origin();
            diags_->of(SemanticDiag::TeeHintNotPositive)
                .atOrigin(where)
                .commit(sourceTextOf(withInputs[0].expr));
            throw BuildAbortException();
        }
    }

    // How an argument is passed. A function (a graph or a function value) and a write take
    // a `var` argument as the variable itself. Any other operator with a `var` parameter mutates
    // an object in place and takes the object; the call still counts as a write of the variable
    // the object was read from. Every other parameter takes the value.
    // A function, a write and a variable operator (`:var/take`, inPlaceRebindingOf) are
    // given the variable itself at a `var` position; any other operator its value.
    const bool takesVariables = targetOperator == nullptr || store.has_value() ||
                                targetOperator->name().starts_with("__var_");
    // Whether a node stands in the block the call is written in. A version of a variable that a
    // branch arm or another block wrote is not what this call reads: what the call reads there is
    // the join, which is not a cell.
    const auto inSameRegion = [&](node_handle_t a, node_handle_t b) {
        if (a == nullptr || b == nullptr || nodeGraphOf(a) != nodeGraphOf(b)) {
            return false;
        }
        auto *draft                   = nodeDraftOf(a);
        const draft_node_ref_t first  = nodeIdOf(a);
        const draft_node_ref_t second = nodeIdOf(b);
        if (!draft->alive(first) || !draft->alive(second)) {
            return false;
        }
        return draft->nodeRegion(first) == draft->nodeRegion(second);
    };
    // An argument as it is linked: the node the call reads, the variable the callee writes at a
    // `var` position (if any), and how it is passed.
    struct Passed {
        node_handle_t node;
        node_handle_t written;
        LinkType link;
        // The port carries the version the variable's nearest write made, so the call is ordered
        // after that write by the data edge itself and needs no control input for it.
        bool readsVersion = false;
        // The argument stands at a `var` position of a function that hands the parameter's final
        // value back (var_results.h): the value goes in, and the value that comes back with the
        // call's result is the name's -- or the place's -- value from the call on.
        bool varResult = false;
        GCT::node_ptr_t place;
    };
    // A path handed to a `var` parameter: the fresh cell the callee writes, and the place the
    // value it leaves there is written back into once the call is built (writeBackPath).
    struct PathWriteBack {
        node_handle_t cell;
        GCT::node_ptr_t place;
    };
    std::vector<PathWriteBack> pathWriteBacks;
    // Two `var` arguments of one call that name the same place are two write-backs into one
    // target, and which element a subscript names is known only at run time, so the name is
    // what is judged (design principles 3.5, 198).
    std::set<std::string> varArgumentRoots;
    // The node to link and, at a `var` position, the variable the callee writes (if any).
    const auto passArgument =
        [&](const Argument &arg, bool isVar, Type *param, const std::string &paramLabel) {
            if (!isVar) {
                return Passed{
                    arg.early != nullptr ? arg.early : valueOf(arg.node),
                    node_handle_t{},
                    LinkType::Norm};
            }
            // The write-back target is the name the argument path starts with, not the whole path:
            // (a[0], a[1]) writes back into  twice and (v.a, v.b) into  twice, and which
            // element a subscript names is known only at run time (design principles 3.5, 198).
            // The root of the path: the first name in it that is a name in the program. An index
            // expression carries the operator it applies (__idx__) beside the array it reads, so
            // the walk asks each name and takes the first one the program wrote.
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
            // ① first cut: the argument stands at a `var` position, where the callee writes the
            // caller's cell back. A name bound to a version has no cell for that write to land in,
            // so the cell the declaration would have made is made here, and the name takes the cell
            // path from this use on. Asked before the immutability check below: what that check
            // refuses is a `let`, and a `var` bound to a version is not one.
            if (arg.expr != nullptr && arg.expr->type() == GCT::NodeKind::DREF) {
                if (const std::string name = moduleLevelName(arg.expr->name());
                    nodeAt(name).has_value()) {
                    const node_handle_t bound = resolveNodeByRef(name);
                    if (versionBindingOf(bound) != nullptr) {
                        materializeCell(bound);
                    }
                }
            }
            // A name bound by `let` is refused with the reason that names it, and it is refused
            // here
            // -- before the write path below decides how to remember the argument, and before the
            // shape check -- because the specific reason must answer for a position where the
            // generic one could also apply. `let k = 0; k = 5` is answered with
            // `ImmutablePassedToVarParam` ("'k' is immutable ..."), not with
            // `AssignmentTargetNotVariable`
            // ("the target must be a variable"): a diagnostic that does not say what to change is
            // not the one to keep. A name a closure captured is answered by the capture rule.
            requireWritableRoot(arg.expr, calleeLabel);
            // A write is a `var` argument like any other, but the assignment operator is the write
            // itself: it does not exist after the call, so it cannot carry the cell away. It is
            // remembered apart from the real escapes (a closure capturing the variable, a user
            // function's `var` parameter) so that the fold that collapses a `var` which does not
            // escape can tell "kept a resource because it is written" from "kept a resource because
            // it leaves the body". Which operators are writes is `core::isAssignmentUri`, the
            // answer the table's family bit is set from.
            const bool writeOperator =
                targetOperator != nullptr && camel::core::isAssignmentUri(targetOperator->uri());
            if (writeOperator) {
                if (arg.expr != nullptr && arg.expr->type() == GCT::NodeKind::DREF) {
                    if (const std::string name = moduleLevelName(arg.expr->name());
                        nodeAt(name).has_value()) {
                        node_handle_t node = resolveNodeByRef(name);
                        // The name a closure captured is a PORT and not a variable once the capture
                        // is by value (design principles 3.5, 197): a value has nowhere to write,
                        // so the rule that answers the write is the capture's, and the general "the
                        // target must be a variable" would name neither the rule nor the way out.
                        // `requireCapturedNameWritable` answers it for a cell and a port alike
                        // (`captureOriginOf_`), and stays silent where the general rule governs.
                        if (node != nullptr && captureOriginOf_.contains(node)) {
                            requireCapturedNameWritable(node, name, false, arg.expr->origin());
                        }
                        if (isVariable(node)) {
                            // The assignment is the write itself (design principles 3.5, 192): a
                            // closure's own body may not write a name it captured (197), and the
                            // body that declares the name may not write one a closure of that body
                            // already holds the value of (198).
                            requireCapturedNameWritable(node, name, false, arg.expr->origin());
                            writeOnlyEscaping_.insert(node);
                        }
                    }
                }
            } else {
                requireMutableArgument(arg);
            }
            // A `var` parameter is two-way: the callee reads the caller's variable and writes into
            // it, so the argument is accepted only when each side's type accepts the other's values
            // (design principles 3.5). A shape one side leaves open is not such a pair: a
            // `var w: f32[..]` may write a two-dimensional array into a variable that holds an
            // `f32[]`, and the caller's type never said it could hold one.
            if (param != nullptr) {
                Type *have = valueTypeOf(nodeTypeOf(arg.node));
                // The type of a variable built as a value is the one it was declared with, not
                // that of the value it holds now.
                if (!varCells() && arg.expr != nullptr && arg.expr->type() == GCT::NodeKind::DREF) {
                    const SsaEnv::Entry *entry =
                        ssa_.find(nodeScope_, moduleLevelName(arg.expr->name()));
                    if (entry != nullptr && entry->type != nullptr) {
                        have = entry->type;
                    }
                }
                if (have == nullptr || !param->assignableFrom(have) ||
                    !have->assignableFrom(param)) {
                    if (!varCells() && targetFuncType != nullptr && have != nullptr &&
                        !param->assignableFrom(have)) {
                        // The variable has the type it was declared with, whatever value it holds:
                        // an argument that needs a conversion to reach the parameter is reported as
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
            if (!varCells() && targetOperator == nullptr) {
                // The value goes in; the callee's final value of the parameter comes back with the
                // call's result and is bound to the argument's name (or written into its place)
                // once the call is built.
                Passed byValue{
                    arg.early != nullptr ? arg.early : valueOf(arg.node),
                    node_handle_t{},
                    LinkType::Norm};
                byValue.varResult = true;
                byValue.place     = arg.expr;
                // The call writes the name when it returns (3.5, 198): a closure that holds the
                // value the name has now makes that write a refusal, like an assignment.
                if (arg.expr != nullptr && arg.expr->type() == GCT::NodeKind::DREF) {
                    const std::string name = moduleLevelName(arg.expr->name());
                    if (const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
                        entry != nullptr && ssa_.valueOf(entry) != nullptr) {
                        requireCapturedNameWritable(
                            ssa_.valueOf(entry),
                            name,
                            true,
                            arg.expr->origin());
                    }
                }
                return byValue;
            }
            const bool named = isVariable(arg.node);
            // The cell the port states: a cell of the parameter's type. Two cell types whose
            // content types accept each other are one box (type/composite/tuple: the conversion
            // moves nothing), so the callee still writes the one cell the caller's variable is, and
            // the edge carries the type the callee's port says.
            const auto asParameterCell = [&](node_handle_t cell) {
                if (param == nullptr || nodeTypeOf(cell) == nullptr) {
                    return cell;
                }
                Type *wanted = TupleType::cell(param);
                if (nodeTypeOf(cell)->equals(wanted)) {
                    return cell;
                }
                // The cell's type is the callee's: the step is the compiler's own (nothing the
                // program wrote asks for it), and two cell types whose contents accept each other
                // are one box, so it always succeeds. When the node already *is* a cell, the step
                // is asked of the cells themselves -- `castNodeTo` reads the value a node gives,
                // and a cell's value is the value it holds, not the box (design principles 3.5).
                Type *own = nodeTypeOf(cell);
                if (own->code() == TypeCode::Tuple && static_cast<TupleType *>(own)->isCell() &&
                    wanted->castEntersFrom(own)) {
                    return enterNodeOf(cell, wanted, arg.expr, own);
                }
                node_handle_t converted = castNodeTo(cell, wanted, arg.expr);
                return converted;
            };
            if (takesVariables) {
                // `s.x = e`, `arr[0] = e`, `f() = e`: the target is a temporary, and the store
                // would be lost without a trace.
                if (!named && targetOperator != nullptr) {
                    diags_->of(SemanticDiag::AssignmentTargetNotVariable)
                        .atOrigin(arg.expr->origin())
                        .commit();
                    throw BuildAbortException();
                }
                // An expression that is not a name, passed to a function, is a fresh object
                // nobody else refers to.
                node_handle_t variable = named ? arg.node : newVariable(arg.node);
                // A path that starts at a name the program may write (`xs[i]`, `p.a`) is passed in
                // as that fresh object, and what the callee leaves in it is written back into the
                // place once the call is built (design principles 3.5, 198; writeBackPath).
                if (const GCT::Node *root = placeRootOf(arg.expr);
                    !named && root != nullptr && root != arg.expr &&
                    isWritableNameRoot(moduleLevelName(root->name()))) {
                    pathWriteBacks.push_back({variable, arg.expr});
                }
                // A `var` handed to another graph is read before the callee writes it, and what
                // that read takes is the version the variable's nearest write made, not the cell
                // the first write made: the port carries that version as a data edge, and the
                // control input the writer would stand in for it is not needed
                // (a capture of a cell is linked the same way, Builder::captureValueOf;
                // Builder::valueVersionOf says what a version is). The version is the cell the
                // write stored into -- `:op/assn` gives that cell back as its own value -- so the
                // callee still writes the variable's one cell, and the write the callee does is
                // recorded where the call is built (recordWrite). The `var` position of an
                // assignment or of a variable operator is the write itself rather than a read of
                // the cell, so it keeps the cell (docs/design/effects/edges.cn.md 5.6).
                //
                // A version that is not cell-typed is a version of the *value*, not of the box:
                // `var s = { x: 1, y: 2 }` writes the literal, and `:op/assn` then gives the
                // literal's value back (`valueVersionOf` says so). A cell is not made from a value
                // -- no conversion takes a value to the box it is not in -- so such a version is
                // not what the port carries: the argument's own cell is, and the step below is then
                // from the cell of the argument's type to the cell of the parameter's type, which
                // is the pair two cell types whose contents accept each other state (design
                // principles 3.5, 5.1).
                const auto isCellTyped = [&](node_handle_t node) {
                    Type *type = node == nullptr ? nullptr : nodeTypeOf(node);
                    return type != nullptr && type->code() == TypeCode::Tuple &&
                           static_cast<TupleType *>(type)->isCell();
                };
                if (named && targetOperator == nullptr) {
                    if (node_handle_t version = valueVersionOf(variable);
                        version != nullptr && inSameRegion(version, targetNode) &&
                        isCellTyped(version)) {
                        return Passed{asParameterCell(version), variable, LinkType::Norm, true};
                    }
                }
                return Passed{asParameterCell(variable), variable, LinkType::Norm};
            }
            return Passed{
                arg.early != nullptr ? arg.early : valueOf(arg.node),
                named ? arg.node : node_handle_t{},
                LinkType::Norm};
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
        tryRemoveCtrlLink(arg.node, targetNode);
        linkNodes(arg.link, arg.node, targetNode);
        if (arg.readsVersion) {
            // The port carries the nearest write's version, and that data edge is what runs the
            // write this read uses and orders the call after it (design principles 3.5, F3): the
            // control input is not written for the writer.
            continue;
        }
        if (auto modifierNode = modifierOf(arg.node); modifierNode.has_value()) {
            // In a sync block the statement before this call is linked to it below, and when it
            // already comes after the modifier the modifier's edge says nothing more: the edge
            // would be a transitive one, which the contract of the control edges leaves out.
            const bool chainedAfterModifier = synced_ && lastSyncedNode_ != nullptr &&
                                              sameGraph(lastSyncedNode_, currGraph_) &&
                                              runtime::hasControlDependency(
                                                  *nodeTransactionOf(lastSyncedNode_),
                                                  nodeIdOf(*modifierNode),
                                                  nodeIdOf(lastSyncedNode_));
            if (sameGraph(*modifierNode, currGraph_) && !chainedAfterModifier &&
                shouldAddSyncCtrlLink(*modifierNode, targetNode)) {
                writeControlLink(*modifierNode, targetNode);
            }
        }
    }
    // A function called directly brings its captured variables with it: the call uses each of
    // them, and writes those the function writes, exactly as if they were `var` arguments.
    std::vector<CapturedUse> captured;
    if (targetGraph) {
        captured = capturedUsesOf(targetGraph);
    }
    // A function value handed to a parameter of function type that writes no resource clause is
    // the instantiation's: the parameter's resources are the argument's (design principles 3.3),
    // so the call uses the variables that value's body captured and writes those it writes, just
    // as a direct call writes the captures of its callee. Without this, a callback writing a
    // captured `var` left the write out of the call site: a read written before the call was not
    // ordered before it, and a read written after it did not take the version the call made.
    std::vector<compile_graph_ptr_t> argumentFunctions;
    const auto addArgumentCaptures = [&](node_handle_t argument, Type *declared) {
        if (declared == nullptr || declared->code() != TypeCode::Function) {
            return;
        }
        const auto *parameterType = tt::as_ptr<FunctionType>(declared);
        if (parameterType == nullptr ||
            parameterType->resources().mode != camel::core::sem::ResourceSignature::Mode::Generic) {
            return; // a clause names what the value may reach: nothing is left to the value
        }
        compile_graph_ptr_t value = functionValueGraphOf(argument);
        if (value == nullptr || value == targetGraph ||
            std::ranges::find(argumentFunctions, value) != argumentFunctions.end()) {
            return;
        }
        // The captures of a value made in another function are that function's cells, handed over
        // inside the value: this graph cannot name them, so what is read here is the call's
        // conservative set alone.
        const auto summary = captures_.find(value.get());
        if (summary == captures_.end()) {
            return;
        }
        for (node_handle_t origin : summary->second.variables) {
            bool enclosed = false;
            for (DraftGraphBuilder *outer = currGraph_.get(); outer != nullptr;
                 outer                    = outer->outerGraph().get()) {
                if (nodeGraphOf(origin) == outer) {
                    enclosed = true;
                    break;
                }
            }
            if (!enclosed) {
                return;
            }
        }
        for (CapturedUse &use : capturedUsesOf(value)) {
            captured.push_back(std::move(use));
        }
        argumentFunctions.push_back(std::move(value));
    };
    if (targetFuncType != nullptr) {
        const size_t withCount = targetFuncType->withTypesCount();
        for (size_t i = 0; i < passed.size(); ++i) {
            Type *declared = nullptr;
            if (i < withCount) {
                declared = targetFuncType->withTypeAt(i);
            } else if (i - withCount < targetFuncType->normTypesCount()) {
                declared = targetFuncType->normTypeAt(i - withCount);
            }
            addArgumentCaptures(passed[i].node, declared);
        }
    }
    // What the call hands on beside its return value: the new version of each captured variable
    // it writes, in the callee's capture order. The mask was decided when the node was made and
    // is in its payload; here it says which of the call's With inputs are those versions, and
    // each is recorded against the variable it is of, so a read of that variable after the call
    // takes the access node of the part (Builder::valueVersionOf) instead of the cell and a
    // control input.
    uint32_t writtenMask = 0;
    if (targetGraph) {
        if (auto mask = callWriteMasks_.find(targetNode); mask != callWriteMasks_.end()) {
            writtenMask = mask->second;
        }
    }
    // A function with `var` parameters hands their final values back with its result: the call's
    // value is the pack (var_results.h), and the result the position takes is its first part.
    const bool packedCall = !varCells() && targetOperator == nullptr && targetFuncType != nullptr &&
                            camel::compile::hasPackedResult(targetFuncType);
    const bool callReturnsValue =
        packedCall ? camel::compile::packHoldsResult(targetFuncType)
                   : targetFuncType != nullptr && targetFuncType->hasExitType() &&
                         !isVoidGraphExitType(targetFuncType->exitType());
    if (writtenMask != 0) {
        CallValue value;
        value.hasReturn  = callReturnsValue;
        const auto table = capturedValues_.find(targetGraph.get());
        for (size_t k = 0; table != capturedValues_.end() && k < table->second.size(); ++k) {
            if ((writtenMask & (uint32_t{1} << k)) == 0) {
                continue;
            }
            // The slot this version sits in: the set bits of the mask, in the callee's capture
            // order, are the versions in the order the call's value hands them on, after the return
            // value when it has one (callValueTypeOf).
            const uint32_t position = value.versionCount++;
            // The version the call hands back is this graph's capture of that variable, and it
            // exists only when the variable lives here or inside this graph: a callee reached
            // through a value was made elsewhere and the value carries its captures. The mask keeps
            // naming the slot -- the positions are counted over it, and the run time packs the
            // value from it -- and this graph has no entry for a version it cannot make.
            if (!enclosesOrigin(table->second[k].origin)) {
                continue;
            }
            value.versions.push_back(
                {captureInto(currGraph_, table->second[k].origin, table->second[k].name),
                 position});
        }
        callValues_[targetNode] = std::move(value);
    }
    for (const CapturedUse &use : captured) {
        orderAfterLastWriter(use.variable, targetNode);
    }
    for (const Passed &arg : passed) {
        if (arg.written != nullptr) {
            recordWrite(arg.written, targetNode);
        }
    }
    if (targetGraph == nullptr && targetOperator == nullptr) {
        if (synced_) {
            lastIndirectCall_ = targetNode;
            // A call through a function value may write any variable the value captured, and which
            // ones is not known here: every read written before it is ordered before it, as a read
            // is before the write it precedes (the reads of a variable nothing else touches are
            // folded away, with these edges). A read whose value the call already takes is ordered
            // by that data edge, and is not given a second one.
            for (const auto &[variable, uses] : pendingUses_) {
                for (const VariableUse &use : uses) {
                    if (use.isRead && sameGraph(use.node, currGraph_) &&
                        linkCheek(use.node, targetNode) && nodeTakesAnOrder(use.node) &&
                        nodeTakesAnOrder(targetNode) &&
                        !hasDirectDataDependency(use.node, targetNode) &&
                        !dataPathReaches(use.node, targetNode)) {
                        linkNodes(LinkType::Order, use.node, targetNode);
                    }
                }
            }
        }
        // The conservative writer set (design principles 3.1, 3.5): the callee of a call through a
        // function value is not known here, so every variable visible at the call that some
        // function of the program writes is a possible write of it (scanProgramWriters). The call
        // becomes that variable's version (`:var/after`, valueVersionOf), so the read written after
        // it takes the value the call made, and the call runs even where no sync block orders it.
        // Counting a writer the call does not reach costs the call having to run and the reads
        // after it being ordered after it; it cannot change a value, because what the read takes is
        // the variable as it stands after the call.
        if (!programWriters_.empty()) {
            for (const auto &[name, variable] : visibleVariables()) {
                if (!programWrites(name)) {
                    continue;
                }
                // The variable as this graph holds it: its own cell, or the capture port a read
                // here would take. A variable this graph has not captured yet is counted where it
                // is captured, so that a read written after this call takes the call (`:var/after`,
                // readVariableThrough) -- the write happens before the graph needed the cell.
                const node_handle_t cell = sameGraph(variable, currGraph_)
                                               ? variable
                                               : capturedCellIn(currGraph_.get(), variable);
                if (cell != nullptr) {
                    recordWrite(cell, targetNode, true);
                } else {
                    claimedWriters_[currGraph_.get()][variable] = targetNode;
                }
            }
        }
    }
    for (const CapturedUse &use : captured) {
        if (use.written) {
            recordWrite(use.variable, targetNode, true);
        } else {
            pendingUsesOf(use.variable).push_back({targetNode, false});
        }
    }
    if (isWritten) {
        // The node this store built, with the form it is: the report of a dropped value and the
        // walk after the body is built ask this record which nodes are writes rather than the
        // spelling of the operator they call.
        writeNodes_[targetNode] = *store;
    }

    // Outside a `sync` block there is no chain to be a statement of. Inside one, a call is a
    // statement by what its callee turns out to be (design principles 3.4): a call of a body that
    // reaches no resource, holds nothing that may fault and is not recursive is one of the
    // computations the compiler arranges freely, so the chain passes it by and the statement before
    // this one keeps its place.
    const bool chainStatement = synced_ && callIsChainStatement(targetNode);
    if (synced_ && chainStatement) {
        linkSyncStatement(lastSyncedNode_, targetNode);
        lastSyncedNode_ = targetNode;
        chainedNodes_.insert(targetNode);
    }
    // The call hands each `var` parameter's final value back (design principles 3.5, 198): a path
    // argument's is the cell it was passed in, and it is assigned to the place now, after the call
    // and in the order the arguments are written.
    for (const PathWriteBack &back : pathWriteBacks) {
        writeBackPath(back.cell, back.place);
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
            if (arg.place == nullptr) {
                continue;
            }
            if (arg.place->type() == GCT::NodeKind::DREF) {
                const std::string name = moduleLevelName(arg.place->name());
                if (ssa_.find(nodeScope_, name) != nullptr) {
                    ssa_.rebind(nodeScope_, name, returned);
                    noteLoopStateWrite(name, returned);
                }
            } else if (const GCT::Node *root = placeRootOf(arg.place);
                       root != nullptr && root != arg.place &&
                       isWritableNameRoot(moduleLevelName(root->name()))) {
                writePathValue(returned, arg.place);
            }
        }
    }
    if (targetOperator == nullptr && (!dimValues.empty() || !dimPacks.empty()) &&
        targetFuncType != nullptr && targetFuncType->hasExitType()) {
        // The return type may speak about the names the parameters bound (`: f32[n, k]`).
        // The function still has one graph: what varies with the call is only the static type,
        // and the value is passed through the language's shape check to it (the same check `as`
        // makes, as its own operator and not as a conversion the program wrote; design principles
        // 5.4, `Builder::refineExtentNodeOf`), so a body that breaks the relation is caught where
        // the call runs.
        Type *namedExit = targetFuncType->exitType();
        std::vector<ExtentForm> forms;
        if (namedExit != nullptr && namedExit->extentForms(forms)) {
            bool hasNames = !namedExit->packName().empty();
            for (const ExtentForm &form : forms) {
                hasNames |= form.hasNames();
            }
            // An extent the call's constants make negative is no dimension: the call is refused
            // where it is written, not left to fault when the kernel runs.
            for (const ExtentForm &form : forms) {
                if (!form.hasNames()) {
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
            // (design principles 5.4). Making it a compile-time type error instead is the rule's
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
        node_handle_t negation = applyTagOperator("__not__", bindTemporary(targetNode), gct);
        LEAVE("LINK");
        return negation;
    }
    // What an assignment gives where a value is wanted is the value it wrote: the write's second
    // operand, one data edge, and no `:var/get` (design principles 2.1: the value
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
        node_handle_t value = valueOf(normInputs[1].node);
        node_handle_t gate  = currGraph_->addGateNode(nodeTypeOf(value));
        linkNodes(LinkType::Norm, value, gate);
        // The write is what the gate waits on. In a `sync` block that wait is a chain link
        // (docs/design/effects/edges.cn.md 5.3). Outside one there is no chain to be a link of,
        // and the control edge the kind still gives is what makes the write run where the value it
        // wrote has no reader of its own.
        if (synced_) {
            writeSyncLink(lastSyncedNode_, gate);
        } else {
            writeControlLink(targetNode, gate);
        }
        LEAVE("LINK");
        return gate;
    }
    LEAVE("LINK");
    if ((writtenMask != 0 || packedCall) && callReturnsValue && valueWanted) {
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
        if (synced_) {
            writeSyncLink(lastSyncedNode_, gate);
        } else {
            writeControlLink(targetNode, gate);
        }
        return gate;
    }
    if (writtenMask != 0 && !valueWanted && !unusedStatement && expectedResult != nullptr &&
        isVoidGraphExitType(expectedResult)) {
        // A position that expects `void` takes no value, and a branch joins the value that
        // stands here with the values of its other arms: what the call hands on beside its
        // return value is the new version of each captured variable it writes, and a version is
        // a `var` cell -- a place, not a value a position takes. It is taken only where a
        // reader takes it, through the access node of the call (Builder::valueVersionOf). What
        // stands here is the callee's own value -- nothing -- after the call, so an arm joining
        // this call with a `void` one stays `void` and not a `var T?` (design principles 190,
        // 189: the join of such arms takes no value). The value is handed on behind a gate whose
        // other input is the call, which is what the position does (`setArmResult`).
        node_handle_t empty = currGraph_->addStaticDataNode(Data::null());
        node_handle_t gate  = currGraph_->addGateNode(nodeTypeOf(empty));
        linkNodes(LinkType::Norm, empty, gate);
        // The call is what the gate waits on: a chain link inside a `sync` block; outside one the
        // control edge the kind still gives stands.
        if (synced_) {
            writeSyncLink(lastSyncedNode_, gate);
        } else {
            writeControlLink(targetNode, gate);
        }
        LEAVE("LINK");
        return gate;
    }
    return targetNode;
}

} // namespace camel::compile::gir