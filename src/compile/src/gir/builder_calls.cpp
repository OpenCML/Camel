// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Calls: the argument list of a call, its partial application and the nodes a function value
 * is made of.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "typecheck/overload.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/other.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;
namespace sem = camel::core::sem;

namespace camel::compile::gir {

/// One declaration a name stands for: the names of its parameters -- `with` ones first, then
/// the ordinary ones -- and the owner its parameter defaults are kept under (a graph, a
/// generic template, or a native declaration's signature).
struct CalleeDeclaration {
    const void *owner = nullptr;
    /// A native rule's URI, for a report that names its rule.
    std::string uri;
    std::vector<std::string> withNames;
    std::vector<std::string> normNames;
    /// Whether the declaration gives every parameter a name: one that does not is one a named
    /// argument cannot reach, and the call is refused rather than bound to a guess.
    bool readable = false;
};
/// The declarations a callee stands for and the name they are written under: a generic
/// function's templates, the graphs of a name with several functions, or the rules of an
/// operator group. Null for a value and for a name with one Camel declaration (whose call
/// reads its signature).
struct CalleeSet {
    std::string label;
    std::vector<CalleeDeclaration> declarations;
};

// Create a function-producing node for `graph` in the current owner graph.
//
// This helper is the canonical point where compile-time graph references become IR-level
// dependencies. Every emitted FUNC node or static Function object must be backed by an explicit
// dependency edge; a self-recursive graph lists itself as a dependency.
//
// The capture ports of a graph never change shape: a direct call hands their values as its
// trailing context arguments, and a function value is their BIND (`createFuncDataNode`).
node_handle_t Builder::valueNodeOf(const std::any &res) {
    if (res.type() == typeid(graph_ptr_t)) {
        return createFuncDataNode(any_cast<graph_ptr_t>(res), true, false);
    }
    if (res.type() == typeid(StaticTuple)) {
        // A build-time tuple used where a runtime value is needed. A comprehension becomes one
        // FILL here, at its first such use; a rest parameter's `ts` is not a value at all.
        const StaticTuple &tuple = any_cast<const StaticTuple &>(res);
        if (!tuple.materializable) {
            const GCT::node_ptr_t at = tuple.origin;
            diags_->of(SemanticDiag::StaticTupleEscapes)
                .atOrigin(at != nullptr ? at->origin() : 0)
                .commit(tuple.name.empty() ? std::string("a build-time tuple") : tuple.name);
            throw BuildAbortException();
        }
        return materializeStaticTuple(tuple, tuple.origin);
    }
    GUARD(res.type() == typeid(node_handle_t), "Expression did not produce a value node.");
    return any_cast<node_handle_t>(res);
}

node_handle_t Builder::elementNodeOf(
    const std::string &name, const GCT::node_ptr_t &literal, bool keepGenericValue) {
    node_handle_t node{};
    refOrigin_ = literal->origin();
    if (const std::string own = moduleLevelName(name); nodeAt(own).has_value()) {
        node = resolveNodeByRef(own);
    } else {
        // Not a value that was bound: the name of a function (`[inc, dec]`), looked up as
        // the name is anywhere else. An unknown name is reported at the literal.
        const GCT::node_ptr_t dref = tree_->makeDRef(name);
        dref->setOrigin(literal->origin());
        node = valueNodeOf(visitDRefNode(dref));
    }
    return namedValueOf(node, name, literal, keepGenericValue);
}

node_handle_t Builder::namedValueOf(
    node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin,
    bool keepGenericValue) {
    node = functionValueOf(node, origin);
    if (keepGenericValue && genericDrefs_.contains(node)) {
        // An element of an array literal: the generic function value stays the template it is,
        // with its type parameters open; the literal is a container of templates (design
        // principles 7.5; generics 5.4).
        return genericValueFor(node, nullptr, origin, true);
    }
    rejectNameWithoutValue(node, name, origin);
    return node;
}

compile_graph_ptr_t Builder::functionValueGraphOf(node_handle_t node) const {
    if (node == nullptr) {
        return nullptr;
    }
    // A closure is a bind: it names the graph it closes over.
    node = throughCopy(node);
    if (nodeIsKind(node, runtime::GCNodeKind::Bind)) {
        return nodeGraphOf(node)->funcTarget(node);
    }
    // A static slot holds a pointer only when the node's type says it is a function value: a
    // literal's slot carries the literal itself, and reading it as an object would be a value of
    // another kind reinterpreted as an address.
    const core::type::Type *type = nodeTypeOf(node);
    if (type == nullptr || type->code() != core::type::TypeCode::Function) {
        return nullptr;
    }
    const std::optional<slot_t> value = staticValueOf(node);
    if (!value.has_value()) {
        return nullptr;
    }
    // Only a value of a compile graph answers a compile graph: a transform's value names a graph of
    // its own program, which this program does not hold (StaticProgramFunction, static_function.h).
    auto *held = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(*value);
    if (!isStaticFunction(held)) {
        return nullptr;
    }
    auto *function = camel::core::rtdata::fromSlot<StaticFunction *>(*value);
    return function != nullptr ? function->graph() : nullptr;
}

node_handle_t Builder::functionValueOf(node_handle_t node, const GCT::node_ptr_t &origin) {
    if (boundWithArgs_.contains(node)) {
        if (genericDrefs_.contains(node)) {
            // A generic function with its `with` arguments bound is still a generic function
            // value, with those arguments carried until a use gives it a call or a type position.
            // The position takes it (genericValueFor), or a receiver call passes the template on
            // with those `with` values packed in the tuple of its instance.
            return node;
        }
        // `f<w>` as a value is a partial application (design principles 6.4). The binding
        // is reported here, not dropped without a word. It is located at `f<w>` itself, not at the
        // statement the binding is written in (1.6).
        const auto withIt        = boundWithOrigin_.find(node);
        const GCT::node_ptr_t at = withIt != boundWithOrigin_.end() ? withIt->second : origin;
        if (node_handle_t applied = partialApplicationOf(node, at)) {
            return applied;
        }
        // Not one function for these arguments. A name may still be settled by the position
        // it stands in (a parameter of function type); a value cannot.
        if (!isDrefNode(node)) {
            rejectUnappliedBinding(node, at);
        }
        return node;
    }
    if (!isDrefNode(node)) {
        return node;
    }
    // A function named as a value: a decorated function yields what its decorators return, a
    // plain one its function value.
    const auto &target = nodeGraphOf(node)->drefTarget(node);
    if (std::holds_alternative<graph_ptr_t>(target)) {
        return lowerDecoratedGraphValue(std::get<graph_ptr_t>(target), origin);
    }
    if (std::holds_alternative<graph_vec_ptr_t>(target)) {
        auto graphs = asCompileGraphVec(target);
        if (graphs && graphs->size() == 1) {
            return createFuncDataNode(graphs->front(), true, false);
        }
    }
    if (std::holds_alternative<oper_group_ptr_t>(target)) {
        // A rule whose call is already its own answer (`extent_of::<float[2, 3]>`) is a function
        // that gives that answer, not a call of the operator: the answer is a fact of the type
        // arguments written with this name, and no graph and no run reads them back. Which rule
        // answers, and what it answers, is `settledAnswerOf`'s question; nothing here knows the
        // name of one.
        const auto &ops = std::get<oper_group_ptr_t>(target);
        if (const auto typed = explicitOperatorTypes_.find(node);
            typed != explicitOperatorTypes_.end()) {
            if (const auto settled = settledAnswerOf(ops, "", typed->second)) {
                explicitOperatorTypes_.erase(node);
                if (compile_graph_ptr_t graph =
                        answerValueGraphOf(settled->type, settled->value, origin)) {
                    return createFuncDataNode(graph, true, false);
                }
            }
        }
        // A library operator with one signature that does not depend on its arguments
        // (`trim: (s: string) => string`) is one function, like a user function of that
        // name: its value is a function that calls it.
        if (ops->resolvers().size() == 1) {
            const auto resolver = ops->resolvers().front().second;
            if (FunctionType *fixed = resolver->fixedSignature()) {
                auto op = std::make_shared<OperatorIndex>(
                    ops->name(), fixed, ops->resolvers().front().first, ops->operAt(0));
                if (compile_graph_ptr_t graph = operatorValueGraphOf(op, origin)) {
                    return createFuncDataNode(graph, true, false);
                }
            }
        }
    }
    return node;
}

Type *Builder::callExitTypeOf(const compile_graph_ptr_t &callee, bool &terminalSealed) {
    terminalSealed = false;
    // The value a call hands on is its callee's lowered exit: the result, and the final values of
    // the `var` parameters after it.
    Type *exitType = callee->funcType()->loweredExitType();
    auto *declared = asStreamType(exitType);
    if (declared == nullptr) {
        return exitType;
    }
    terminalSealed             = declared->terminalType() == nullptr;
    const auto &view           = callee->view();
    const StreamType *returned = nullptr;
    for (const runtime::gc_node_ref_t id :
         {view.returnNode(), view.exitNode(), view.outputNode()}) {
        if (id == runtime::kInvalidNodeRef) {
            continue;
        }
        node_handle_t node = view.ref(id);
        if (node == nullptr) {
            continue;
        }
        auto *stream = asStreamType(nodeTypeOf(node));
        if (stream == nullptr) {
            continue;
        }
        if (returned == nullptr ||
            (returned->terminalType() == nullptr && stream->terminalType() != nullptr)) {
            returned = stream;
        }
        if (stream->terminalType() != nullptr) {
            break;
        }
    }
    if (returned != nullptr) {
        exitType = narrowStreamByDeclaration(declared, returned);
    }
    if (callee->view().exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
        // A stream body's boundary is on its elements: the body's graph states `T..`, and the
        // call the boundary stands for hands on `T!..`. A value that already is fallible keeps
        // its type, as it does for every other result.
        exitType = camel::execute::faultIsolationResultType(exitType);
    }
    return exitType;
}

node_handle_t Builder::addCallNodeOf(const compile_graph_ptr_t &callee) {
    bool terminalSealed = false;
    Type *exitType      = callExitTypeOf(callee, terminalSealed);
    node_handle_t call  = currGraph_->addFuncNode(callee, exitType);
    if (terminalSealed) {
        terminalSealedValues_.insert(call);
    }
    return call;
}

node_handle_t Builder::addCallSite(const compile_graph_ptr_t &graph, Type *exitType) {
    // The construction and nothing else: the type is the caller's, exactly as that site stated it
    // before this became a function (see the declaration in builder.h). The FUNC node of a direct
    // call is the other half, and `addCallNodeOf` above was already its one place.
    return graph->addCallNode(exitType);
}

node_handle_t
Builder::staticFunctionValue(const compile_graph_ptr_t &owner, const compile_graph_ptr_t &graph) {
    // The one place a function value is made: the caller that makes one over a top-level function
    // or generic instance (`createFuncDataNode`) and the one that turns a body-built BIND into the
    // constant it would have been (`linkCaptureSites`) both come here. Whether the value is written
    // by name or by value is the encoder's to say: a value's key carries the target function's
    // signature, which is closed only once its body is built, so the name is read off the
    // program's final environment rows when the graph is encoded (`graph_encode.cpp`,
    // `functionValueName`) -- the same rows a by-name direct call takes its key from.
    auto *staticFunc   = createStaticFunction(owner, graph);
    const auto dataRef = owner->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<StaticFunction *>(staticFunc),
        graph->funcType());
    return owner->view().ref(dataRef);
}

node_handle_t
Builder::bindFunctionValue(const compile_graph_ptr_t &owner, const compile_graph_ptr_t &graph) {
    // The closure: the captured values, as `owner` sees them, in the order of the closure ports.
    node_vec_t refNodes;
    const std::vector<CapturedValue> captured = capturedValues_[graph.get()];
    for (const CapturedValue &value : captured) {
        refNodes.push_back(captureInto(owner, value.origin, value.name));
    }
    return owner->addBindNode(graph, graph->funcType(), refNodes);
}

node_handle_t
Builder::createFuncDataNode(const graph_ptr_t &graph, bool callableAsResult, bool directCall) {
    GUARD(
        !(callableAsResult && directCall),
        "Cannot enable both callableAsResult and directCall options.");
    GUARD(currGraph_ != nullptr, "Current owner graph is null when creating a function node.");
    GUARD(graph != nullptr, "Target graph is null when creating a function node.");
    // Its captures are known once its body is built: a function of the top level is built
    // here unless it is (or it is being built: a recursive use). A callee taken from the cache
    // has them by the names its body recorded, and their values are built here.
    ensureFunctionBuilt(graph);
    restoreCachedCaptures(graph.get());

    // Centralize dependency bookkeeping here so every FUNC node and static Function value obeys
    // the same graph-reference invariant. Self-dependency is intentional: a recursive graph lists
    // itself as a dependency.
    currGraph_->addDependencyGraph(graph);

    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    auto graphOrigin   = sourceContext ? graphOriginOf(graph) : camel::source::kInvalidOriginId;
    const bool hasClosure = !graph->view().closureNodes().empty();
    // A graph a unit cache hit left as a placeholder has its captures restored by name before the
    // value is made: the placeholder carries the declared signature only, so the capture ports
    // come with the loaded body. The restored captures are the ones the value closes over.
    const auto captured = capturedValues_.find(graph.get());
    const bool hasCaptures =
        hasClosure || (captured != capturedValues_.end() && !captured->second.empty());

    if (directCall) {
        // A direct call: a FUNC node. The callee's captures are its capture ports; the call hands
        // their values as its trailing context arguments, after the declared `with` arguments:
        // linked as edges where the call is built (addCaptureSite) and placed there by the link
        // step (linkCaptureSites).
        node_handle_t funcNode = addCallNodeOf(graph);
        addCaptureSite(funcNode, graph);
        bindGraphScopedFuncNodeDebug(
            sourceContext,
            graphOrigin,
            unitIndexOf(graph),
            graph,
            funcNode);
        return funcNode;
    }

    // A function value. It carries the captures the graph has now, and the ones the graph takes
    // later: it is a site of the link step (linkCaptureSites), which appends those to its inputs.
    const bool bodyOpen = [&] {
        // A module function's body was built above (ensureFunctionBuilt), or came from the unit
        // cache as a finished body (BuildState::Built, with no bodyStates_ entry): its captures
        // are the ones it has. A function being built (a value of itself made in its own body)
        // is Building; a graph built outside the walk holds its state in bodyStates_.
        if (const auto known = program_->topLevelFunctions_.find(graph.get());
            known != program_->topLevelFunctions_.end() && known->second != nullptr) {
            return known->second->state != BuildState::Built;
        }
        const auto state = bodyStates_.find(graph.get());
        return state == bodyStates_.end() || state->second != BodyState::Built;
    }();
    node_handle_t valueNode = nullptr;
    if (bodyOpen || hasCaptures) {
        // A value of a graph with captures is their BIND. A value made while its body is still
        // being built (a value of itself in its own body, or a graph built outside the walk) is a
        // BIND from the start, even with none; one that still has none once linked is the static
        // function constant. A graph a unit cache hit left as a placeholder closes over the
        // captures its body records.
        valueNode = bindFunctionValue(currGraph_, graph);
    } else {
        valueNode = staticFunctionValue(currGraph_, graph);
    }
    ValueSite site;
    site.owner    = currGraph_;
    site.node     = valueNode;
    site.target   = graph;
    site.linked   = capturedValues_[graph.get()].size();
    site.constant = !bodyOpen && !hasCaptures;
    valueSites().push_back(std::move(site));
    bindGraphScopedFuncNodeDebug(sourceContext, graphOrigin, unitIndexOf(graph), graph, valueNode);
    return valueNode;
}

void Builder::recordMadeCallSelection(
    const GCT::node_ptr_t &call, const GCT::TypedTree::TypedNode *source,
    const camel::core::type::FunctionType *signature) {
    if (call == nullptr || tree_ == nullptr) {
        return;
    }
    const GCT::Tree::NodeId id = tree_->idOf(call);
    if (id == GCT::Tree::kInvalidNodeId) {
        return;
    }
    GCT::TypedTree::TypedNode &record = tree_->typed().entry(id);
    if (record.resolution != nullptr ||
        record.selected.kind != GCT::TypedTree::SelectedDecl::Kind::None) {
        return;
    }
    auto resolution            = std::make_shared<GCT::TypedTree::ResolutionRecord>();
    resolution->status         = GCT::TypedTree::ResolutionRecord::Status::Selected;
    resolution->candidateCount = 1;
    record.resolution          = std::move(resolution);
    record.selected.kind       = GCT::TypedTree::SelectedDecl::Kind::Function;
    record.selected.signature  = signature;
    if (source != nullptr && source->resolution != nullptr &&
        source->selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function) {
        record.selected.declaration                = source->selected.declaration;
        record.selected.nativeUri                  = source->selected.nativeUri;
        record.resolution->selectedNode            = source->resolution->selectedNode;
        record.resolution->selectedTemplate        = source->resolution->selectedTemplate;
        record.resolution->selectedSourceSignature = source->resolution->selectedSourceSignature;
        record.resolution->selectedModule          = source->resolution->selectedModule;
        record.resolution->selectedDeclarationOrdinal =
            source->resolution->selectedDeclarationOrdinal;
    }
}

node_handle_t Builder::partialApplicationOf(node_handle_t target, const GCT::node_ptr_t &origin) {
    const auto boundIt = boundWithArgs_.find(target);
    if (boundIt == boundWithArgs_.end() || genericDrefs_.contains(target)) {
        return nullptr;
    }
    // Where the whole binding is: the `f<w>` expression (boundWithOrigin_), otherwise the position
    // the caller gives (a value passed where a function of a type is expected).
    const auto originIt         = boundWithOrigin_.find(target);
    const GCT::node_ptr_t where = originIt != boundWithOrigin_.end() ? originIt->second : origin;
    const auto exprSpan         = callExpressionSpan(context_, where);
    const auto exprOrigin       = deriveGirOrigin(
        context_,
        where,
        camel::source::OriginKind::GirNode,
        "gir.with.expr",
        {},
        exprSpan);
    const camel::source::origin_id_t at =
        exprOrigin != camel::source::kInvalidOriginId ? exprOrigin : where->origin();
    for (const Argument &arg : boundIt->second) {
        if (arg.name) {
            // A function value has no parameter names to bind a name to, and the binding it
            // would make is not the prefix of parameters a value carries: name a parameter
            // only in a call (design principles 6.4). This binding is refused before the record
            // is read: an ordinary function value names no `with` parameter, whether or not the
            // checker could select the function.
            diags_->of(SemanticDiag::WithArgumentInValue)
                .atOrigin(arg.expr != nullptr ? arg.expr->origin() : at)
                .commit(*arg.name);
            throw BuildAbortException();
        }
    }
    // A name's binding is chosen by the checker: it selected the one declaration whose signature
    // takes these `with` arguments, with the position's expected type applied (design principles
    // 6.4, 7.1), and the graph builder reads that choice here rather than fitting candidates of
    // its own.
    const GCT::TypedTree::TypedNode *typed = typedRecordOf(where);
    const GCT::TypedTree::ResolutionRecord *resolution =
        typed != nullptr ? typed->resolution.get() : nullptr;
    const FunctionType *selected =
        resolution != nullptr &&
                resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
                typed->selected.kind == GCT::TypedTree::SelectedDecl::Kind::Function
            ? typed->selected.signature
            : nullptr;
    if (selected == nullptr) {
        // A binding of a computed function value (`grad(f)<3.0>`): the target is a call's result or
        // another value of function type, not a name, so the checker names no declaration for it.
        // The signature is the one a call through a computed value reads for the same target
        // (`signatureForArgumentContext`), the value's own function type; a name the checker could
        // not choose among is still refused.
        if (isDrefNode(target)) {
            return nullptr;
        }
        FunctionType *valueSignature = signatureForArgumentContext(target);
        if (valueSignature == nullptr ||
            valueSignature->withTypesCount() < boundIt->second.size()) {
            return nullptr;
        }
        return partialApplicationValue(target, valueSignature, boundIt->second, where);
    }
    if (resolution->filledDefaults.empty()) {
        return partialApplicationValue(
            target,
            const_cast<FunctionType *>(selected),
            boundIt->second,
            where);
    }
    // The position states a type shorter than the declaration's: the parameters left out are
    // filled from the declaration's written defaults, after the ones the binding gives
    // (expressions 6.1). The defaults are kept under the declaration's graph or its published
    // signature, the same keys `defaultsOfCallee` reads.
    const compile_graph_ptr_t calleeGraph =
        singleGraphOfDref(nodeGraphOf(target)->drefTarget(target));
    const DeclarationDefaults *defaults = defaultsOfDeclaration(
        calleeGraph != nullptr ? calleeGraph.get() : nullptr,
        const_cast<FunctionType *>(selected));
    return filledValue(
        target,
        0,
        const_cast<FunctionType *>(selected),
        defaults,
        resolution->filledDefaults,
        where,
        boundIt->second);
}

node_handle_t Builder::partialApplicationValue(
    node_handle_t target, FunctionType *calleeType, const std::vector<Argument> &boundArgs,
    const GCT::node_ptr_t &where, node_handle_t instance, const std::vector<Argument> &filledWith,
    const std::vector<Argument> &filledNorm) {
    // The expression is the union of the node's own span (`<w>`) and its operands, as for a call
    // (design principles 7.1): the callee and the angled arguments together.
    const auto exprSpan   = callExpressionSpan(context_, where);
    const auto exprOrigin = deriveGirOrigin(
        context_,
        where,
        camel::source::OriginKind::GirNode,
        "gir.with.expr",
        {},
        exprSpan);
    const camel::source::origin_id_t at =
        exprOrigin != camel::source::kInvalidOriginId ? exprOrigin : where->origin();
    std::vector<Argument> bound = boundArgs;
    type_vec_t boundTypes;
    for (Argument &arg : bound) {
        arg.node = functionValueOf(arg.node, arg.expr);
        if (isDrefNode(arg.node)) {
            return nullptr; // a name without a function value among the arguments
        }
        boundTypes.push_back(valueTypeOf(nodeTypeOf(arg.node)));
    }
    // A `with` parameter declared `var` is a variable the function writes: the call passes it in,
    // the body writes it, and the call hands the new value back (design principles 3.5). The
    // function value a partial application makes has no call of its own to write it back to, so
    // binding one here is a compile error (design principles 3.5):
    // a partial application cannot bind a `var` context parameter.
    //
    // It is refused here, at the binding, because the binding is what the rule is about. Until
    // this check existed the rule had no report of its own and the closure rule refused the
    // program second-hand, one graph later: the forwarder body hands the bound cell to a `var`
    // parameter, so `Builder::requireCapturedNameWritable` met a captured name and reported
    // `ClosureAssignsCapturedName` -- a rule about what a closure may assign, whose help names
    // three repairs that all keep the partial application. The name in that report came from
    // `Builder::originNames_`, which keeps the first name recorded for a value: a local cell keeps
    // the name its `var` declaration gave it, while the value this body captured for a cell of an
    // enclosing scope has only the synthetic `$taggedN` `Builder::bindTemporary` gave the bound
    // argument, so a module cell was reported by a name the program never wrote.
    //
    // The report names the argument as the program wrote it: what can be found in the source at
    // the binding, and the parameter it was handed to.
    for (size_t i = 0; i < bound.size(); ++i) {
        if (!calleeType->withIsVarAt(i)) {
            continue;
        }
        // The argument as the program wrote it, not the name the graph made for it: the binding is
        // what the reader has to find in the source (`let g = add<t>` names `t`).
        std::string shown = bound[i].expr != nullptr ? sourceTextOf(bound[i].expr) : std::string{};
        if (shown.empty() && bound[i].node != nullptr) {
            const auto known = originNames_.find(bound[i].node);
            if (known != originNames_.end()) {
                shown = known->second;
            }
        }
        if (shown.empty()) {
            shown = "the argument";
        }
        // The parameter the function declared (`with <var total: int>`). A `var` parameter is
        // named -- its body writes it -- so the guard is for the type alone, which may carry
        // unnamed ones.
        std::string declared;
        if (i < calleeType->argNamesCount()) {
            declared = calleeType->argNameAt(i);
        }
        if (declared.empty()) {
            declared = std::format("__w{}", i);
        }
        diags_->of(SemanticDiag::VarContextParameterCannotBeBound)
            .atOrigin(at)
            .commit(shown, declared);
        throw BuildAbortException();
    }
    // A literal bound as a context argument takes the type of its `with` parameter here, now
    // that the callee is known, exactly as a literal argument does at a call (design principles
    // 7.1): the captured value is of the parameter's type, so the call the partial application
    // makes receives it as it is. A value the type cannot hold is reported by coerceTo — for a
    // composite literal, at the element. A name still does not convert.
    for (size_t i = 0; i < bound.size(); ++i) {
        Type *param = calleeType->withTypeAt(i);
        if (param == nullptr || entersImplicitly(param, boundTypes[i])) {
            continue;
        }
        node_handle_t entered = checkValue(bound[i].node, param, bound[i].expr);
        GUARD(entered != nullptr, "An argument the binding accepted is converted.");
        bound[i].node = entered;
    }

    // The bound values and, unless it is named, the callee: bound to names no program can
    // write, in the scope the expression stands in, so that the new graph captures them the
    // way any closure captures a name. Nothing refers to a node of another graph.
    //
    // What is bound is the argument as the call would take it, not its value: a variable bound
    // to a `var` context parameter is the cell, and the call the new graph makes takes the cell
    // (elsewhere the binding would hand it a read, and a read is immutable). Every other
    // position reads the variable at the call, which is the same value as before.
    std::vector<std::string> boundNames;
    for (const Argument &arg : bound) {
        boundNames.push_back(bindTemporary(arg.node != nullptr ? arg.node : arg.node));
    }
    // The values the position fills from the declaration's defaults are captured like the bound
    // ones: the call the function makes passes them at the trailing parameters the type leaves out.
    std::vector<std::string> fillWithNames;
    for (const Argument &arg : filledWith) {
        fillWithNames.push_back(bindTemporary(arg.node));
    }
    std::vector<std::string> fillNormNames;
    for (const Argument &arg : filledNorm) {
        fillNormNames.push_back(bindTemporary(arg.node));
    }
    const auto make = [&](GCT::node_ptr_t node) {
        node->setOrigin(at);
        return node;
    };
    const auto nameNode    = [&](const std::string &name) { return make(tree_->makeDRef(name)); };
    GCT::node_ptr_t callee = nullptr;
    if (instance != 0) {
        // The concrete instance the record selected is an ordinary function value; the partial
        // application binds it like any other function value.
        callee = nameNode(bindTemporary(instance));
    } else if (isDrefNode(target)) {
        const auto known = boundWithCallee_.find(target);
        if (known != boundWithCallee_.end()) {
            callee = tree_->clone(known->second);
        } else {
            // A name the position fills from the declaration's defaults is no bound `with`
            // expression: its own written expression calls the declaration, as the name does.
            GCT::node_ptr_t written = where;
            while (written != nullptr && written->type() == GCT::NodeKind::WITH &&
                   written->size() > 0) {
                written = written->at(0);
            }
            GUARD(
                written != nullptr && written->type() == GCT::NodeKind::DREF,
                "A filled callee is a name the program wrote.");
            callee = tree_->clone(written);
            callee->setOrigin(at);
        }
    } else {
        callee = nameNode(bindTemporary(target));
    }
    boundWithArgs_.erase(target);
    boundWithCallee_.erase(target);
    boundWithOrigin_.erase(target);

    // The function: the `with` parameters that are left, then the ordinary parameters. A value the
    // position fills from the declaration's defaults keeps the parameters the position states:
    // the trailing ones filled are the position's no longer, and the call passes the filled
    // values at them.
    FunctionTypeFactory factory;
    factory.setExitType(calleeType->exitType());
    const size_t withCount = calleeType->withTypesCount();
    const size_t normCount = calleeType->normTypesCount();
    if (filledWith.size() > withCount - bound.size() || filledNorm.size() > normCount) {
        return nullptr;
    }
    const size_t keptWith = withCount - bound.size() - filledWith.size();
    const size_t keptNorm = normCount - filledNorm.size();
    const auto nameAt     = [&](size_t argIndex, const char *prefix, size_t i) {
        return argIndex < calleeType->argNamesCount() && !calleeType->argNameAt(argIndex).empty()
                   ? std::string(calleeType->argNameAt(argIndex))
                   : std::format("{}{}", prefix, i);
    };
    for (size_t i = bound.size(); i < bound.size() + keptWith; ++i) {
        factory.addWithArg(
            nameAt(i, "__w", i),
            calleeType->withTypeAt(i),
            false,
            calleeType->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < keptNorm; ++i) {
        factory.addNormArg(
            nameAt(withCount + i, "__n", i),
            calleeType->normTypeAt(i),
            calleeType->normIsVarAt(i));
    }
    // The bound parameters are the new function's captures, not its parameters: each use moves
    // one place down. A bound parameter that was used, or any capture, cannot be published as a
    // Concrete signature here, so the type says Generic instead of promising too little. A filled
    // `with` parameter is a capture too: a resource use of one cannot be stated by the new value.
    {
        const sem::ResourceSignature &sig = calleeType->resources();
        if (sig.mode == sem::ResourceSignature::Mode::Concrete) {
            bool expressible                = sig.captures.empty();
            sem::ResourceSignature remapped = sig;
            remapped.params.clear();
            for (const auto &use : sig.params) {
                if (use.index < bound.size()) {
                    expressible = false;
                    break;
                }
                sem::ResourceSignature::ParamUse moved = use;
                if (use.index < withCount) {
                    if (use.index >= bound.size() + keptWith) {
                        expressible = false;
                        break;
                    }
                    moved.index = static_cast<uint8_t>(use.index - bound.size());
                } else {
                    moved.index = static_cast<uint8_t>(keptWith + (use.index - withCount));
                }
                remapped.params.push_back(std::move(moved));
            }
            if (expressible) {
                factory.setResources(remapped);
            }
        }
    }
    FunctionType *type = factory.build();

    compile_graph_ptr_t graph = enterScope(type);
    // The graph is the value `f<w>`: it is located at that expression, so the function value
    // made from it covers `f<w>` and not the statement it is written in (1.6).
    registerGraphOrigin(
        context_,
        graph,
        where,
        unitIndexOf(graph),
        "gir.partial.graph",
        {},
        {},
        false,
        "",
        exprSpan);
    const bool outerSynced        = synced_;
    const node_handle_t outerLast = lastSyncedNode_;
    const auto restore            = [&] {
        synced_                  = outerSynced;
        lastSyncedNode_          = outerLast;
        bodyStates_[graph.get()] = BodyState::Built;
    };
    try {
        bodyStates_[graph.get()] = BodyState::Open;
        // Its body is the one call `f<bound..., rest...>(args...)`, built as any call is.
        GCT::node_ptr_t with = make(tree_->makeWith(withCount));
        *with << callee;
        for (const std::string &name : boundNames) {
            *with << nameNode(name);
        }
        size_t index = 0;
        for (draft_node_ref_t port : graph->view().withPorts()) {
            const std::string name = "$with" + std::to_string(index++);
            nodeScope_->insert(name, graph->view().ref(port));
            *with << nameNode(name);
        }
        for (const std::string &name : fillWithNames) {
            *with << nameNode(name);
        }
        GCT::node_ptr_t call = make(tree_->makeLink(calleeType->normTypesCount()));
        *call << with;
        index = 0;
        for (draft_node_ref_t port : graph->view().normPorts()) {
            const std::string name = "$norm" + std::to_string(index++);
            nodeScope_->insert(name, graph->view().ref(port));
            *call << nameNode(name);
        }
        for (const std::string &name : fillNormNames) {
            *call << nameNode(name);
        }
        // The call is the value of the function, so it runs whenever the function is called.
        // The binding's own record selected the declaration this forwarder calls; the call is
        // the compiler's, so its record comes from that selection rather than a second fit.
        recordMadeCallSelection(call, typedRecordOf(where), calleeType);
        synced_             = true;
        lastSyncedNode_     = {};
        node_handle_t value = visitLinkNode(call);
        setGraphReturnFromResult(graph, nodeIdOf(value), nodeIdOf(value), nodeTypeOf(value));
        restore();
        registerBuiltBody(graph);
    } catch (...) {
        restore();
        leaveScope();
        throw;
    }
    leaveScope();
    return createFuncDataNode(graph, true, false);
}

const Builder::DeclarationDefaults *
Builder::defaultsOfDeclaration(const void *owner, FunctionType *signature) const {
    if (owner != nullptr) {
        if (const auto found = defaults_.find(owner); found != defaults_.end()) {
            return &found->second;
        }
    }
    if (signature != nullptr) {
        if (const auto found = defaults_.find(signature); found != defaults_.end()) {
            return &found->second;
        }
        if (const auto declared = declaredFuncTypes_.find(signature);
            declared != declaredFuncTypes_.end() && declared->second != nullptr) {
            if (const auto found = defaults_.find(declared->second); found != defaults_.end()) {
                return &found->second;
            }
        }
    }
    return nullptr;
}

node_handle_t Builder::filledValue(
    node_handle_t target, node_handle_t instance, FunctionType *calleeType,
    const DeclarationDefaults *defaults,
    const std::vector<GCT::TypedTree::ResolutionRecord::FilledDefault> &filled,
    const GCT::node_ptr_t &where, const std::vector<Argument> &bound) {
    if (calleeType == nullptr || defaults == nullptr || filled.empty()) {
        return nullptr;
    }
    std::vector<Argument> filledWith;
    std::vector<Argument> filledNorm;
    for (const auto &slot : filled) {
        const auto &list = slot.isWith ? defaults->with : defaults->norm;
        Argument arg;
        if (!defaultArgumentAt(&list, slot.index, arg)) {
            return nullptr;
        }
        (slot.isWith ? filledWith : filledNorm).push_back(std::move(arg));
    }
    // The value is the forwarding function a hand-written lambda would be: it calls the
    // declaration's value (or the instance the record selected) with the filled values at the
    // trailing parameters the position leaves out, and keeps the parameters the position states.
    return partialApplicationValue(
        target,
        calleeType,
        bound,
        where,
        instance,
        filledWith,
        filledNorm);
}

void Builder::rejectFillWithoutDefault(const GCT::node_ptr_t &at) const {
    const GCT::TypedTree::TypedNode *typed = typedRecordOf(at);
    if (typed == nullptr || typed->resolution == nullptr ||
        !typed->resolution->refusedFill.has_value()) {
        return;
    }
    const auto &refusal = *typed->resolution->refusedFill;
    reportFillMissingParameter(refusal.slot, refusal.declared, refusal.declaration, at);
}

void Builder::reportFillMissingParameter(
    const GCT::TypedTree::ResolutionRecord::FilledDefault &refusal, const FunctionType *declared,
    const std::string &declaration, const GCT::node_ptr_t &at) const {
    const size_t argIndex =
        refusal.isWith ? refusal.index : declared->withTypesCount() + refusal.index;
    std::string parameter = argIndex < declared->argNamesCount()
                                ? std::string(declared->argNameAt(argIndex))
                                : std::string{};
    if (parameter.empty()) {
        parameter = refusal.isWith ? std::format("__w{}", refusal.index)
                                   : std::format("__n{}", refusal.index);
    }
    diags_
        ->of(
            refusal.isWith ? SemanticDiag::WithArgumentMissing : SemanticDiag::ParamArgumentMissing)
        .atOrigin(at != nullptr ? at->origin() : 0)
        .commit(parameter, declaration);
    throw BuildAbortException();
}

node_handle_t Builder::fillValueFor(
    node_handle_t node, const std::vector<GCT::TypedTree::ResolutionRecord::FilledDefault> &fills,
    const FunctionType *selectedSourceSignature, const GCT::node_ptr_t &at) {
    if (node == nullptr || fills.empty() || selectedSourceSignature == nullptr) {
        return node_handle_t{};
    }
    // The node is the declaration's function value, built as its own written type
    // (`functionValueOf`), or the name the literal's computed part left standing, whose graph is
    // the declaration's own. A closure or a partial application has a type of its own, not the
    // declaration's: it is no declaration value to fill from.
    compile_graph_ptr_t graph = functionValueGraphOf(node);
    node_handle_t instance    = node;
    if (graph == nullptr) {
        const node_handle_t value = throughCopy(node);
        if (!isDrefNode(value)) {
            return node_handle_t{};
        }
        graph = singleGraphOfDref(nodeGraphOf(value)->drefTarget(value));
        if (graph == nullptr || graph->funcType() == nullptr) {
            return node_handle_t{};
        }
        instance = createFuncDataNode(graph, true, false);
        if (instance == nullptr) {
            return node_handle_t{};
        }
    }
    if (graph->funcType() == nullptr || graph->funcType() != selectedSourceSignature) {
        return node_handle_t{};
    }
    Type *own = nodeTypeOf(instance);
    if (own == nullptr || own->code() != TypeCode::Function) {
        own = graph->funcType();
    }
    if (own == nullptr || own->code() != TypeCode::Function) {
        return node_handle_t{};
    }
    FunctionType *declared = tt::as_ptr<FunctionType>(own);
    if (declared == nullptr || !declared->hasExitType()) {
        return node_handle_t{};
    }
    // The value's own type states the parameters it leaves to the position: a default the record
    // fills is one of them (a `with` parameter the value bound is no longer one of its type's).
    for (const auto &fill : fills) {
        const size_t count = fill.isWith ? declared->withTypesCount() : declared->normTypesCount();
        if (fill.index >= count) {
            return node_handle_t{};
        }
    }
    const DeclarationDefaults *defaults = defaultsOfDeclaration(graph.get(), graph->funcType());
    if (defaults == nullptr) {
        return node_handle_t{};
    }
    return filledValue(0, instance, declared, defaults, fills, at);
}

node_handle_t Builder::fillValueFromRecord(node_handle_t node, const GCT::node_ptr_t &at) {
    const GCT::TypedTree::TypedNode *typed = typedRecordOf(at);
    if (typed == nullptr || typed->resolution == nullptr) {
        return node_handle_t{};
    }
    const GCT::TypedTree::ResolutionRecord &record = *typed->resolution;
    if (record.status != GCT::TypedTree::ResolutionRecord::Status::Selected ||
        record.filledDefaults.empty()) {
        return node_handle_t{};
    }
    return fillValueFor(node, record.filledDefaults, record.selectedSourceSignature, at);
}

compile_graph_ptr_t Builder::singleGraphOfDref(const DraftGraphBuilder::DrefTarget &target) const {
    if (std::holds_alternative<graph_ptr_t>(target)) {
        return std::get<graph_ptr_t>(target);
    }
    // A name declared once in the module still comes back as the set of the graphs it has there
    // (a name may be declared once and hold several overloads): one is a declaration.
    if (std::holds_alternative<graph_vec_ptr_t>(target)) {
        auto graphs = asCompileGraphVec(target);
        if (graphs && graphs->size() == 1) {
            return graphs->front();
        }
    }
    return nullptr;
}

const Builder::TopLevelDeclaration *Builder::ruleBindingOf(const compile_graph_ptr_t &graph) const {
    if (graph == nullptr) {
        return nullptr;
    }
    const auto known = program_->topLevelFunctions_.find(graph.get());
    if (known == program_->topLevelFunctions_.end() || known->second == nullptr ||
        known->second->gct == nullptr || !known->second->gct->ruleBinding()) {
        return nullptr;
    }
    return known->second;
}

bool Builder::isRuleBindingTarget(node_handle_t node) const {
    if (node == nullptr || !isDrefNode(node)) {
        return false;
    }
    return ruleBindingOf(singleGraphOfDref(nodeGraphOf(node)->drefTarget(node))) != nullptr;
}

node_handle_t Builder::ruleBindingValueOf(node_handle_t target, const GCT::node_ptr_t &at) {
    const compile_graph_ptr_t graph = singleGraphOfDref(nodeGraphOf(target)->drefTarget(target));
    const TopLevelDeclaration *declaration = ruleBindingOf(graph);
    GUARD(declaration != nullptr, "A rule's binding function is declared at the top level.");
    FunctionType *calleeType = graph->funcType();

    // The values written beside the name (`name<value>`) are the `with` arguments, in the order
    // they were written: the nodes visitWithNode built, bound to names so the synthesised call
    // reads them once.
    std::vector<Argument> bound;
    GCT::node_ptr_t calleeGct = nullptr;
    if (const auto it = boundWithArgs_.find(target); it != boundWithArgs_.end()) {
        bound = std::move(it->second);
        if (const auto callee = boundWithCallee_.find(target); callee != boundWithCallee_.end()) {
            calleeGct = callee->second;
        }
        boundWithArgs_.erase(it);
        boundWithCallee_.erase(target);
        boundWithOrigin_.erase(target);
    }
    if (calleeGct == nullptr) {
        // `name` alone: the name is the DREF this was reached through, and it is the callee of
        // the call the value is.
        calleeGct = at;
    }
    // A parameter the value does not bind is filled from its default. A parameter that has none
    // leaves no `Rule` to write: the rule is a function of it, and the name is a call of that
    // function only when every parameter is bound (design principles 7.5).
    const std::vector<std::optional<ParameterDefaultValue>> *withDefaults = nullptr;
    if (const auto it = defaults_.find(graph.get());
        it != defaults_.end() && !it->second.with.empty()) {
        withDefaults = &it->second.with;
    }
    const std::string ruleName(declaration->names.front());
    // What the rule is bound to: one value per `with` parameter, in the order the declaration
    // writes them, written beside the name or given by the parameter's default. A rule value
    // carries them, and they are the value half of the instance key the engine makes the rule's
    // sides at, so each is a compile-time value of the parameter's type (design principles 7.4,
    // 7.5).
    std::vector<data_ptr_t> withValues;
    withValues.reserve(calleeType->withTypesCount());
    for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
        Type *declared = calleeType->withTypeAt(i);
        const std::string paramName(calleeType->argNameAt(i));
        if (i < bound.size()) {
            withValues.push_back(
                ruleWithArgumentValue(bound[i], declared, ruleName, paramName, at));
            continue;
        }
        const ParameterDefaultValue *fallback = nullptr;
        if (withDefaults != nullptr && i < withDefaults->size() && (*withDefaults)[i].has_value()) {
            fallback = &(*withDefaults)[i].value();
        }
        if (fallback == nullptr || fallback->data == nullptr) {
            if (fallback == nullptr) {
                diags_->of(SemanticDiag::RuleWithParameterUnbound)
                    .atOrigin(at->origin())
                    .commit(paramName, ruleName);
                throw BuildAbortException();
            }
            diags_->of(SemanticDiag::RuleWithArgumentNotConstant)
                .atOrigin(at->origin())
                .commit(paramName, ruleName, declared != nullptr ? declared->toString() : "?");
            throw BuildAbortException();
        }
        data_ptr_t value = fallback->data;
        if (declared != nullptr && !declared->equals(value->type())) {
            if (data_ptr_t converted = value->clone()->convertTo(declared); converted != nullptr) {
                value = std::move(converted);
            }
        }
        withValues.push_back(std::move(value));
    }

    const auto make = [&](GCT::node_ptr_t node) {
        node->setOrigin(at->origin());
        return node;
    };
    // The call is made with the values themselves, as the constants they are: the binding function
    // hands them to the maker, which is what the instance key is read from, so no other writing of
    // a value can stand in for them. A constant is a node of the graph being built, and the
    // parameters are bound to it as any other argument.
    std::vector<std::string> boundNames;
    boundNames.reserve(withValues.size());
    for (const data_ptr_t &value : withValues) {
        const node_handle_t constant = currGraph_->addStaticDataNode(value);
        rememberConstant(constant, value);
        registerNodeOrigin(context_, constant, at, "gir.rule.with");
        boundNames.push_back(bindTemporary(constant));
    }
    GCT::node_ptr_t with = make(tree_->makeWith(boundNames.size()));
    *with << tree_->clone(calleeGct);
    for (const std::string &name : boundNames) {
        *with << make(tree_->makeDRef(name));
    }
    GCT::node_ptr_t call = make(tree_->makeLink(0));
    *call << with;
    // The call is the one the binding makes, so the name inside it stays the name: the values
    // bound here are what the parameters take, and the parameters left over are filled from
    // their defaults by the call itself. The binding function is the one the rule's name
    // stands for; the call is the compiler's and is written with that selection.
    recordMadeCallSelection(call, typedRecordOf(at), calleeType);
    const bool outerRuleBindingCallee = std::exchange(ruleBindingCallee_, true);
    node_handle_t value               = visitLinkNode(call);
    ruleBindingCallee_                = outerRuleBindingCallee;
    return value;
}

node_handle_t Builder::argumentNodeOf(const std::any &res, const GCT::node_ptr_t &origin) {
    if (res.type() == typeid(graph_ptr_t)) {
        return createFuncDataNode(any_cast<graph_ptr_t>(res), true, false);
    }
    return functionValueOf(valueNodeOf(res), origin);
}

StaticArg Builder::staticArgOf(node_handle_t node) const {
    StaticArg arg(staticValueOf(node));
    node = throughCopy(node);
    if (!arg.value) {
        if (auto it = typeFoldedValues_.find(node); it != typeFoldedValues_.end()) {
            arg.value = it->second;
        }
    }
    if (auto it = arrayElementStatics_.find(node); it != arrayElementStatics_.end()) {
        arg.elements = it->second;
    }
    return arg;
}

// The part of a "no matching function" message for a call that wrote every argument in the
// parentheses although `name` takes all but the first `normCount` in angle brackets: the
// standard library's convention is that the value worked on is an ordinary argument and what
// configures the operation a with-argument (design principles 14.5). Names the misplaced
// arguments and gives the call as it should be written.
std::string Builder::withArgumentsHint(
    const std::string &name, const std::vector<Argument> &arguments, size_t normCount) const {
    std::vector<std::string> texts;
    texts.reserve(arguments.size());
    for (size_t i = 0; i < arguments.size(); ++i) {
        std::string text = sourceTextOf(arguments[i].expr);
        texts.push_back(text.empty() ? std::format("arg{}", i + 1) : std::move(text));
    }
    const auto joined = [&](size_t from, size_t to) {
        std::string out;
        for (size_t i = from; i < to; ++i) {
            out += (i == from ? "" : ", ") + texts[i];
        }
        return out;
    };
    const std::string withs = joined(normCount, texts.size());
    const std::string norms = joined(0, normCount);
    std::string hint        = std::format(
        "; '{}' takes {} in angle brackets, not in the parentheses: write {}<{}>({})",
        name,
        "'" + withs + "'",
        name,
        withs,
        norms);
    if (normCount == 1) {
        hint += std::format(" or {}->{}<{}>", norms, name, withs);
    }
    return hint;
}

node_handle_t Builder::visitOperand(const GCT::node_ptr_t &expr, const GCT::node_ptr_t &call) {
    if (expr->type() == GCT::NodeKind::DREF) {
        refOrigin_ = expr->origin();
    }
    return argumentNodeOf(visit(expr), call);
}

GCT::node_ptr_t Builder::argumentPlaceOf(
    const GCT::node_ptr_t &argument, const GCT::node_ptr_t &call, size_t at) {
    if (argument == nullptr || argument->type() == GCT::NodeKind::DREF ||
        placeRootOf(argument) == nullptr) {
        return argument;
    }
    // Only an element step names its place by a value: a field is named by the program's text.
    bool computedIndex = false;
    for (const GCT::Node *step = argument; step->type() != GCT::NodeKind::DREF;) {
        const bool element = step->type() == GCT::NodeKind::LINK;
        if (element && step->at(2)->type() != GCT::NodeKind::DATA) {
            computedIndex = true;
            break;
        }
        step = element ? step->at(1) : step->at(0);
    }
    // The scan's answer for this position (a callee it cannot name may write): asked of the call as
    // written, before the callee is chosen, so that the argument is built once.
    if (!computedIndex || !argumentMayWriteBack(call, at, {})) {
        return argument;
    }
    const auto make = [&](GCT::node_ptr_t node, const GCT::node_ptr_t &as) {
        node->setOrigin(as->origin());
        return node;
    };
    // The path rebuilt from its root, in the order it is written: each index is evaluated where it
    // stands, named, and the element step reads it by that name.
    const std::function<GCT::node_ptr_t(const GCT::node_ptr_t &)> place =
        [&](const GCT::node_ptr_t &node) -> GCT::node_ptr_t {
        if (node->type() == GCT::NodeKind::DREF) {
            return cloneWithRecords(node);
        }
        if (node->type() == GCT::NodeKind::ACCS) {
            GCT::node_ptr_t base = place(node->at(0));
            GCT::node_ptr_t step = node->accessByIndex()
                                       ? make(tree_->makeAccs(node->accessIndex()), node)
                                       : make(tree_->makeAccs(node->accessKey()), node);
            *step << base;
            return step;
        }
        GCT::node_ptr_t base  = place(node->at(1));
        GCT::node_ptr_t index = node->at(2);
        if (index->type() == GCT::NodeKind::DATA) {
            index = cloneWithRecords(index);
        } else {
            ExpectedValueScope indexScope(expectedValueType_, nullptr);
            node_handle_t value = visitOperand(index, node);
            if (isDrefNode(value) || boundWithArgs_.contains(value)) {
                rejectNameWithoutValue(value, "the index", index);
            }
            index = make(tree_->makeDRef(bindTemporary(value)), index);
        }
        GCT::node_ptr_t step = make(tree_->makeLink(2), node);
        *step << cloneWithRecords(node->at(0)) << base << index;
        return step;
    };
    return place(argument);
}

void Builder::writePathValue(node_handle_t result, const GCT::node_ptr_t &place) {
    const std::string value = bindTemporary(result);
    GCT::node_ptr_t assign  = tree_->makeAssign(GCT::AssignmentForm::Plain);
    assign->setOrigin(place->origin());
    GCT::node_ptr_t written = tree_->makeDRef(value);
    written->setOrigin(place->origin());
    *assign << cloneWithRecords(place) << written;
    visitAssignNode(assign);
}

void Builder::evaluateDefaults(
    const GCT::node_ptr_t &decl, FunctionType *funcType, const void *owner,
    bool parametersInScope) {
    if (defaults_.contains(owner)) {
        return;
    }
    const auto *written = GCT::Tree::of(decl)->parameterDefaultsOf(decl);
    if (written == nullptr || written->empty()) {
        return;
    }
    const size_t withCount = funcType->withTypesCount();
    const size_t normCount = funcType->normTypesCount();
    const size_t allCount  = withCount + normCount;
    // A default that reads a parameter of the same declaration is not a constant, and the
    // parameter is only a name where the declaration's own scope is in force. Elsewhere the
    // name is not looked up at all, so that a module-level value of the same name is not taken
    // for it. Both kinds of parameter are checked (design principles 6.4).
    const auto readsParameter = [&](const GCT::node_ptr_t &node, const auto &self) -> bool {
        if (node == nullptr) {
            return false;
        }
        if (node->type() == GCT::NodeKind::DREF) {
            for (size_t i = 0; i < allCount; ++i) {
                if (node->name() == funcType->argNameAt(i)) {
                    return true;
                }
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (self(node->at(i), self)) {
                return true;
            }
        }
        return false;
    };
    // Whether a type waits for a compile-time value a call gives (`Match<rules>`): such a type
    // has no value the declaration itself can make, because the value is not known until the
    // call. A literal `null` default of a parameter of that type stays the untyped null literal;
    // every nullable parameter takes it, and a call that passes the parameter fills it under the
    // call's own concrete type.
    const auto deferredValueType = [](camel::core::type::Type *type, const auto &self) -> bool {
        if (type == nullptr) {
            return false;
        }
        if (type->code() == camel::core::type::TypeCallType::typeCode()) {
            const auto *call = static_cast<const camel::core::type::TypeCallType *>(type);
            for (const camel::core::type::TypeValue &value : call->valuesSpan()) {
                if (value.isParam()) {
                    return true;
                }
            }
            for (camel::core::type::Type *argument : call->paramsSpan()) {
                if (self(argument, self)) {
                    return true;
                }
            }
            return false;
        }
        switch (type->code()) {
        case camel::core::type::TypeCode::Array:
            return self(static_cast<const camel::core::type::ArrayType *>(type)->elemType(), self);
        case camel::core::type::TypeCode::Stream:
            return self(static_cast<const camel::core::type::StreamType *>(type)->elemType(), self);
        case camel::core::type::TypeCode::Tuple: {
            const auto members = static_cast<const camel::core::type::TupleType *>(type)->types();
            return std::any_of(members.begin(), members.end(), [&](auto *member) {
                return self(member, self);
            });
        }
        case camel::core::type::TypeCode::Struct: {
            const auto *record = static_cast<const camel::core::type::StructType *>(type);
            const auto members = record->named() ? record->typeArgs() : record->types();
            return std::any_of(members.begin(), members.end(), [&](auto *member) {
                return self(member, self);
            });
        }
        case camel::core::type::TypeCode::Function: {
            const auto *function = static_cast<const camel::core::type::FunctionType *>(type);
            const auto with      = function->withTypesSpan();
            const auto norm      = function->normTypesSpan();
            return std::any_of(
                       with.begin(),
                       with.end(),
                       [&](auto *member) { return self(member, self); }) ||
                   std::any_of(
                       norm.begin(),
                       norm.end(),
                       [&](auto *member) { return self(member, self); }) ||
                   (function->hasExitType() && self(function->exitType(), self));
        }
        default:
            break;
        }
        if (type->isOtherType()) {
            const auto params =
                static_cast<const camel::core::type::OtherType *>(type)->paramsSpan();
            return std::any_of(params.begin(), params.end(), [&](auto *member) {
                return self(member, self);
            });
        }
        return false;
    };
    // Evaluated here, where the declaration is, once: the value is remembered and filled into
    // every call that leaves the parameter out (design principles 6.4). A `with` parameter and
    // an ordinary one follow the same rule; only the diagnostic and the parameter list differ.
    const auto evaluate = [&](const std::vector<GCT::Tree::ParameterDefault> &list,
                              size_t count,
                              bool isWith) -> std::vector<std::optional<ParameterDefaultValue>> {
        std::vector<std::optional<ParameterDefaultValue>> values(count);
        for (size_t i = 0; i < count && i < list.size(); ++i) {
            const GCT::Tree::ParameterDefault &defaultNode = list[i];
            if (defaultNode.expr == nullptr) {
                continue;
            }
            const std::string name(funcType->argNameAt(isWith ? i : withCount + i));
            Type *paramType = isWith ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
            if (defaultNode.expr->type() == GCT::NodeKind::DATA &&
                defaultNode.expr->data() != nullptr && defaultNode.expr->data()->isNull() &&
                deferredValueType(paramType, deferredValueType)) {
                // A dependent parameter's literal `null` stays untyped until the call gives the
                // parameter its concrete type (or leaves it out, which every nullable parameter
                // takes).
                values[i] = ParameterDefaultValue{Data::null(), defaultNode.expr};
                continue;
            }
            if (!parametersInScope && readsParameter(defaultNode.expr, readsParameter)) {
                diags_
                    ->of(
                        isWith ? SemanticDiag::WithDefaultNotConstant
                               : SemanticDiag::ParamDefaultNotConstant)
                    .atOrigin(defaultNode.expr->origin())
                    .commit(
                        name,
                        isWith ? "it reads a 'with' parameter of the same declaration"
                               : "it reads a parameter of the same declaration");
                throw BuildAbortException();
            }
            node_handle_t value = visitInPosition(defaultNode.expr, paramType);
            data_ptr_t data     = constantOfNode(value);
            if (data == nullptr) {
                const std::string text = sourceTextOf(defaultNode.expr);
                diags_
                    ->of(
                        isWith ? SemanticDiag::WithDefaultNotConstant
                               : SemanticDiag::ParamDefaultNotConstant)
                    .atOrigin(defaultNode.expr->origin())
                    .commit(
                        name,
                        text.empty() ? std::string("the value is computed at run time")
                                     : "the value of '" + text + "' is computed at run time");
                throw BuildAbortException();
            }
            if (!paramType->assignableFrom(data->type())) {
                data_ptr_t converted = data->convertTo(paramType);
                if (converted == nullptr) {
                    diags_
                        ->of(
                            isWith ? SemanticDiag::WithDefaultWrongType
                                   : SemanticDiag::ParamDefaultWrongType)
                        .atOrigin(defaultNode.expr->origin())
                        .commit(name, data->type()->toString(), paramType->toString());
                    throw BuildAbortException();
                }
                data = converted;
            }
            values[i] = ParameterDefaultValue{data, defaultNode.expr};
        }
        return values;
    };
    // A default's value is read once, where the declaration is, and every call materializes its
    // own node from it (design principles 6.4): the nodes the evaluation builds are part of no
    // emitted graph. A declaration's default is not evaluated at a declaration that is read from
    // a record, so building its nodes in the graph the declaration happens to stand in (the
    // root's shell, a function's body) would leave dead data nodes in an emitted graph and make
    // a cold build differ from a hit one. The evaluation therefore runs in a graph detached from
    // every emitted one, one per program. Its id is fixed and outside the program's numbering: a
    // number taken from the program's graphs would move every graph created after it, and the
    // names of the anonymous ones are the numbers they are given.
    compile_graph_ptr_t savedGraph;
    bool detached = false;
    if (program_ != nullptr && context_ != nullptr && context_->sourceContext() != nullptr) {
        if (program_->defaultsGraph_ == nullptr) {
            program_->defaultsGraph_ = createCompileGraph(
                draftOwners(),
                *context_->sourceContext(),
                static_cast<camel::runtime::GraphId>(kDefaultsGraphId),
                FunctionType::create(),
                nullptr,
                "__defaults__",
                {},
                false);
            program_->defaultsGraph_
                ->setExtra<camel::source::SourceContext, kSourceContextExtraIndex>(
                    context_->sourceContext().get());
        }
        savedGraph = currGraph_;
        currGraph_ = program_->defaultsGraph_;
        detached   = true;
    }
    struct RestoreGraph {
        Builder *builder;
        compile_graph_ptr_t graph;
        ~RestoreGraph() {
            if (builder != nullptr) {
                builder->currGraph_ = std::move(graph);
            }
        }
    } restore{detached ? this : nullptr, std::move(savedGraph)};
    defaults_[owner] = DeclarationDefaults{
        evaluate(written->with, withCount, true),
        evaluate(written->norm, normCount, false)};
}

const std::vector<std::optional<Builder::ParameterDefaultValue>> *
Builder::defaultsOfCallee(node_handle_t callee, bool isWith) const {
    if (callee == nullptr) {
        return nullptr;
    }
    const auto defaultsOf =
        [&](const void *owner) -> const std::vector<std::optional<ParameterDefaultValue>> * {
        const auto it = defaults_.find(owner);
        if (it == defaults_.end()) {
            return nullptr;
        }
        const auto &values = isWith ? it->second.with : it->second.norm;
        return values.empty() ? nullptr : &values;
    };
    // A function value made by explicit type arguments, applied right away: it was instantiated
    // where it was written, and its defaults were kept under the value (visitTypeApplication).
    if (const auto value = defaultsOfValue_.find(callee); value != defaultsOfValue_.end()) {
        const auto &values = isWith ? value->second.with : value->second.norm;
        return values.empty() ? nullptr : &values;
    }
    // A generic function: its declaration is the template, and every instance takes the same
    // defaults.
    if (const auto generic = genericDrefs_.find(callee); generic != genericDrefs_.end()) {
        return defaultsOf(generic->second.one().get());
    }
    if (!isDrefNode(callee)) {
        return nullptr;
    }
    const auto &target = nodeGraphOf(callee)->drefTarget(callee);
    if (!std::holds_alternative<graph_vec_ptr_t>(target)) {
        // A native operator: each rule is one declaration, and a declaration keeps its defaults
        // under its own signature -- the one statement of what its calls may leave out. The
        // first rule whose declaration writes a default answers; a rule that declares none says
        // nothing about the others.
        if (!std::holds_alternative<oper_group_ptr_t>(target)) {
            return nullptr;
        }
        for (const auto &[entryUri, resolver] : std::get<oper_group_ptr_t>(target)->resolvers()) {
            (void)entryUri;
            if (resolver == nullptr) {
                continue;
            }
            FunctionType *declared = resolver->fixedSignature() != nullptr
                                         ? resolver->fixedSignature()
                                         : resolver->declaredSignature();
            if (declared == nullptr) {
                continue;
            }
            if (const auto *values = defaultsOf(declared); values != nullptr) {
                return values;
            }
        }
        return nullptr;
    }
    const auto graphs = std::get<graph_vec_ptr_t>(target);
    // One declaration: an overload set has one signature per declaration, and a name is not
    // enough to say which one a default belongs to.
    if (!graphs || graphs->size() != 1) {
        return nullptr;
    }
    return defaultsOf(graphs->front().get());
}

std::optional<CalleeSet> Builder::declarationsOfCallee(node_handle_t callee) const {
    if (callee == nullptr) {
        return std::nullopt;
    }
    // The names of a declaration, filled from the signature it is: one that records none for some
    // position is not one a named argument can reach. A `constas` parameter has a position and a
    // name like any other parameter -- the call names the value it gives, and what the signature
    // leaves out of the instance's own call list is a fact about the instance, not about which
    // name reaches which position (design principles 6.4, 7.4) -- so a declaration that takes one
    // is readable by name; a rest parameter still is not, because it stands for however many
    // arguments a call writes.
    const auto withNamesOf = [](FunctionType *funcType, CalleeDeclaration &declaration) {
        if (funcType == nullptr || funcType->hasRest()) {
            return;
        }
        declaration.readable = camel::core::type::namesOfSignature(
            funcType,
            declaration.withNames,
            declaration.normNames);
    };
    CalleeSet set;
    if (const auto generic = genericDrefs_.find(callee); generic != genericDrefs_.end()) {
        for (const auto &candidate : genericOverloadsOf(callee)) {
            if (candidate == nullptr || candidate->funcType == nullptr) {
                return std::nullopt;
            }
            CalleeDeclaration declaration;
            declaration.owner = candidate.get();
            withNamesOf(candidate->funcType, declaration);
            set.label = candidate->name;
            set.declarations.push_back(std::move(declaration));
        }
    } else if (isDrefNode(callee)) {
        const auto &target = nodeGraphOf(callee)->drefTarget(callee);
        if (std::holds_alternative<oper_group_ptr_t>(target)) {
            // The rules of an operator group are the declarations of its name (design principles
            // 9.4): whether a call can give an argument by name does not depend on whether the
            // callee is a Camel declaration or a group of rules a C++ module registered. The name
            // has to mark the same position in every rule, exactly as it has to in every
            // declaration of a name, and a rule that cannot place a name (a signature that follows
            // its arguments and spells none, a variadic list, a `rest` parameter) makes the whole
            // call refuse one: the rule is one the name does not reach, and binding the others
            // would bind a position this rule means another thing at.
            const auto &ops = std::get<oper_group_ptr_t>(target);
            for (const auto &[uri, resolver] : ops->resolvers()) {
                CalleeDeclaration declaration;
                declaration.uri = uri;
                if (resolver != nullptr) {
                    // The declaration's defaults are kept under its signature (the published one,
                    // which fixedSignature/declaredSignature name); that signature is the owner a
                    // named call reads the default from.
                    FunctionType *declared = resolver->fixedSignature() != nullptr
                                                 ? resolver->fixedSignature()
                                                 : resolver->declaredSignature();
                    declaration.owner      = declared != nullptr
                                                 ? static_cast<const void *>(declared)
                                                 : static_cast<const void *>(resolver.get());
                    // A rule that fixes its signature answers from it; one whose result follows
                    // its arguments answers from the signature it writes, which is the text
                    // `inspect --ops` prints for it.
                    if (resolver->parameterNames(declaration.withNames, declaration.normNames)) {
                        declaration.readable = true;
                    }
                }
                set.declarations.push_back(std::move(declaration));
            }
            set.label = ops->name();
        } else if (std::holds_alternative<graph_vec_ptr_t>(target)) {
            const auto graphs = std::get<graph_vec_ptr_t>(target);
            if (!graphs) {
                return std::nullopt;
            }
            for (const auto &graph : *graphs) {
                // A decorated declaration is what its decorators return: the call is the decorated
                // one's, and this declaration's parameters are not the ones its arguments are given
                // to, so its names do not say where a named argument goes.
                if (graph == nullptr || graph->funcType() == nullptr ||
                    decoratedOf_.contains(graph.get())) {
                    return std::nullopt;
                }
                CalleeDeclaration declaration;
                declaration.owner = graph.get();
                withNamesOf(graph->funcType(), declaration);
                set.label = graph->name();
                set.declarations.push_back(std::move(declaration));
            }
        } else {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    // One declaration is not a set: a call of it reads its signature, and the signature path is the
    // one that fills a parameter the call leaves out from the default the declaration registers
    // (`p->run<rules, rounds: rounds, strict: strict>` leaves `explain` out, and `run` has one
    // declaration). A name with none is reported at the call like any other unresolved name. The
    // set path fills no default -- with one declaration it could, but the rule that a default is
    // written by one declaration is the very reason the two paths differ -- so a group with one
    // rule keeps the signature path too, and what a name reaches there is what that path can read.
    if (set.declarations.size() < 2) {
        return std::nullopt;
    }
    return set;
}

bool Builder::anyDeclarationDefaults(const CalleeSet &set, size_t position, bool isWith) const {
    for (const CalleeDeclaration &declaration : set.declarations) {
        const DeclarationDefaults *values = nullptr;
        if (declaration.owner != nullptr) {
            if (const auto defaults = defaults_.find(declaration.owner);
                defaults != defaults_.end()) {
                values = &defaults->second;
            }
        }
        if (values == nullptr) {
            continue;
        }
        const auto &list = isWith ? values->with : values->norm;
        if (position < list.size() && list[position].has_value()) {
            return true;
        }
    }
    return false;
}

void Builder::bindNamedArgumentsToDeclarations(
    std::vector<Argument> &inputs, const CalleeSet &set, const GCT::node_ptr_t &call, bool isWith) {
    const auto firstNamed = [&]() -> const Argument & {
        return *std::find_if(inputs.begin(), inputs.end(), [](const Argument &input) {
            return input.name.has_value();
        });
    };
    const std::string &label = set.label;
    const SemanticDiag calleeDiag =
        isWith ? SemanticDiag::WithArgumentCallee : SemanticDiag::ParamArgumentCallee;
    const auto countOf = [&](const CalleeDeclaration &declaration) {
        return isWith ? declaration.withNames.size() : declaration.normNames.size();
    };
    const auto nameOfPosition = [&](const CalleeDeclaration &declaration, size_t position) {
        return isWith ? declaration.withNames[position] : declaration.normNames[position];
    };
    // The name every declaration that has this position gives it; null when they do not agree.
    const auto agreedName = [&](size_t position) -> std::optional<std::string> {
        std::optional<std::string> agreed;
        for (const CalleeDeclaration &declaration : set.declarations) {
            if (position >= countOf(declaration)) {
                continue;
            }
            const std::string name = nameOfPosition(declaration, position);
            if (!agreed.has_value()) {
                agreed = name;
            } else if (*agreed != name) {
                return std::nullopt;
            }
        }
        return agreed;
    };
    // Where each written argument goes. A positional argument is at its own position (the named
    // ones come after the positional ones), and a name places the rest: it has to mean one
    // position in the declarations of the set.
    const size_t written = inputs.size();
    std::vector<size_t> position(written, 0);
    for (size_t at = 0; at < written; ++at) {
        const Argument &input = inputs[at];
        if (!input.name) {
            position[at] = at;
            continue;
        }
        const std::string &name = *input.name;
        std::optional<size_t> one;
        bool elsewhere = false;
        for (const CalleeDeclaration &declaration : set.declarations) {
            for (size_t p = 0; p < countOf(declaration); ++p) {
                if (nameOfPosition(declaration, p) != name) {
                    continue;
                }
                if (!one.has_value()) {
                    one = p;
                } else if (*one != p) {
                    // Two declarations give the name to two parameters: the call's name is not
                    // the name of one parameter of the set.
                    elsewhere = true;
                }
            }
        }
        if (!one.has_value()) {
            diags_
                ->of(
                    isWith ? SemanticDiag::WithArgumentUnknown : SemanticDiag::ParamArgumentUnknown)
                .atOrigin(input.expr->origin())
                .commit(name, label);
            throw BuildAbortException();
        }
        if (elsewhere) {
            diags_->of(SemanticDiag::OverloadParameterNames)
                .atOrigin(input.expr->origin())
                .commit(name, label);
            throw BuildAbortException();
        }
        // The parameter at that position carries the name in every declaration that has it: a
        // declaration that names it otherwise is one the call's name does not reach, and the
        // overloads of a name have to name each position the same way for a named argument to
        // hold for each of them.
        for (const CalleeDeclaration &declaration : set.declarations) {
            if (*one < countOf(declaration) && nameOfPosition(declaration, *one) != name) {
                diags_->of(SemanticDiag::OverloadParameterNames)
                    .atOrigin(input.expr->origin())
                    .commit(name, label);
                throw BuildAbortException();
            }
        }
        position[at] = *one;
    }
    // The positions the call reaches: a name it gives to a parameter past its own argument count
    // leaves a position below that one empty, and the call then gives no value for it.
    size_t slots = written;
    for (size_t at = 0; at < written; ++at) {
        slots = std::max(slots, position[at] + 1);
    }
    std::vector<bool> taken(slots, false);
    for (size_t at = 0; at < written; ++at) {
        if (taken[position[at]]) {
            const Argument &input = inputs[at];
            diags_
                ->of(
                    isWith ? SemanticDiag::WithArgumentDuplicate
                           : SemanticDiag::ParamArgumentDuplicate)
                .atOrigin(input.expr->origin())
                .commit(*input.name, label);
            throw BuildAbortException();
        }
        taken[position[at]] = true;
    }
    // A call fills the first positions or none of them: one left empty is a parameter it gives no
    // value for. The set cannot supply the value -- a default is written by one declaration, and
    // the call does not say which one it means -- so a parameter a declaration defaults is refused
    // here too. Nothing is reached past this loop with an empty position: fewer arguments than
    // positions leave one, so the loop either reports or every position is filled.
    for (size_t p = 0; p < slots; ++p) {
        if (taken[p]) {
            continue;
        }
        const std::optional<std::string> name = agreedName(p);
        if (name.has_value() && isWith && anyDeclarationDefaults(set, p, isWith)) {
            // A position a declaration of the set defaults: the call leaves it out, and the
            // declaration the arguments choose gives it its default (completeWithFor).
            continue;
        }
        if (!name.has_value() || anyDeclarationDefaults(set, p, isWith)) {
            const Argument &input = firstNamed();
            diags_->of(calleeDiag).atOrigin(input.expr->origin()).commit(*input.name, label);
            throw BuildAbortException();
        }
        diags_->of(isWith ? SemanticDiag::WithArgumentMissing : SemanticDiag::ParamArgumentMissing)
            .atOrigin(call->origin())
            .commit(*name, label);
        throw BuildAbortException();
    }
    std::vector<Argument> ordered(slots);
    for (size_t p = 0; p < slots; ++p) {
        if (!taken[p]) {
            // A stand-in of type void until the declaration is known (completeWithFor).
            node_handle_t none = currGraph_->addStaticDataNode(Data::null());
            registerNodeOrigin(context_, none, call, "gir.data.static.paramdefault");
            ordered[p] = Argument{none, call, std::nullopt, true};
        }
    }
    for (size_t at = 0; at < written; ++at) {
        ordered[position[at]] = inputs[at];
    }
    inputs = std::move(ordered);
}

bool Builder::completeWithFor(
    const void *owner, FunctionType *signature, std::vector<Argument> &inputs,
    camel::core::type::type_vec_t &types) {
    // A pack among the `with` parameters (`with <..ws>`) is not a parameter a call names or a
    // default fills: it stands for the `with` arguments a call writes beyond the fixed ones
    // (design principles 6.4, 7.6), so the parameters to complete end before its `void` slot.
    const size_t arity = signature->withTypesCount() - (signature->hasWithRest() ? 1 : 0);
    if (inputs.size() > arity) {
        return false;
    }
    const std::vector<std::optional<ParameterDefaultValue>> *defaults = nullptr;
    if (const auto found = defaults_.find(owner); found != defaults_.end()) {
        defaults = &found->second.with;
    }
    std::vector<Argument> completed(inputs);
    completed.resize(arity);
    for (size_t i = 0; i < arity; ++i) {
        const bool written = i < inputs.size() && !inputs[i].left;
        if (written) {
            continue;
        }
        if (defaults == nullptr || i >= defaults->size() || !(*defaults)[i].has_value()) {
            return false;
        }
        // The default is one constant of the declaration: a static node holding it, shared by the
        // calls of one graph that leave the parameter out (as bindArguments makes it).
        const ParameterDefaultValue &value = *(*defaults)[i];
        node_handle_t dataNode{};
        dataNode = recordedDefaultNode(value.expr);

        if (dataNode == nullptr) {
            dataNode = currGraph_->addStaticDataNode(value.data);
            rememberConstant(dataNode, value.data);
            registerNodeOrigin(context_, dataNode, value.expr, "gir.data.static.paramdefault");
            recordDefaultNode(value.expr, dataNode);
        }
        completed[i] = Argument{dataNode, value.expr, std::nullopt, false};
    }
    types.clear();
    for (const Argument &input : completed) {
        types.push_back(input.node == nullptr ? Type::Void() : valueTypeOf(nodeTypeOf(input.node)));
    }
    inputs = std::move(completed);
    return true;
}

bool Builder::defaultArgumentAt(
    const std::vector<std::optional<ParameterDefaultValue>> *defaults, size_t index,
    Argument &out) {
    if (defaults == nullptr || index >= defaults->size() || !(*defaults)[index].has_value()) {
        return false;
    }
    // The default is one constant of the declaration: a static node holding it, shared by the
    // calls of one graph that leave the parameter out (as bindArguments makes it).
    const ParameterDefaultValue &value = *(*defaults)[index];
    node_handle_t dataNode             = recordedDefaultNode(value.expr);
    if (dataNode == nullptr) {
        dataNode = currGraph_->addStaticDataNode(value.data);
        rememberConstant(dataNode, value.data);
        registerNodeOrigin(context_, dataNode, value.expr, "gir.data.static.paramdefault");
        recordDefaultNode(value.expr, dataNode);
    }
    out = Argument{dataNode, value.expr, std::nullopt, false};
    return true;
}

void Builder::completeConstasDefaults(
    FunctionType *signature, const std::vector<std::optional<ParameterDefaultValue>> *defaults,
    std::vector<Argument> &normInputs, camel::core::type::type_vec_t *normTypes) {
    // The ordinary parameters are read in the declaration's order, `constas` values at their own
    // positions: what the call did not write is what the declaration's defaults give, up to the
    // first position that is not a defaulted `constas` parameter. Past that the call is short of
    // arguments, which the call reports.
    const size_t declared = signature->normTypesCount();
    while (normInputs.size() < declared) {
        const size_t index = normInputs.size();
        Argument filled;
        if (!signature->normIsConstasAt(index) || !defaultArgumentAt(defaults, index, filled)) {
            return;
        }
        normInputs.push_back(std::move(filled));
        if (normTypes != nullptr) {
            normTypes->push_back(valueTypeOf(nodeTypeOf(normInputs.back().node)));
        }
    }
}

void Builder::bindArguments(
    std::vector<Argument> &inputs, node_handle_t callee, const GCT::node_ptr_t &call,
    FunctionType *signature, bool isWith) {
    const bool named = std::any_of(inputs.begin(), inputs.end(), [](const Argument &input) {
        return input.name.has_value();
    });
    // `signature` is the call's own reading of the callee (signatureForArgumentContext), so
    // the names below are resolved against exactly the signature the call resolves against.
    //
    // A callee that is several declarations is read as the declarations themselves, when they
    // record their names: the parameter at a position carries the same name in every one of them,
    // which is what lets one named argument mean the same parameter in each of them
    // The signature a
    // call of several declarations does have -- the one entry whose parameters are the same as the
    // others' -- answers for the types of the arguments, not for which parameter a name is.
    std::optional<CalleeSet> declarations = declarationsOfCallee(callee);
    // A call that wrote explicit type arguments names its declaration: the checker's record
    // selected one among the overloads of the name, or -- where a named argument left the record
    // undecided -- the names written beside the types reach the one declaration that has them.
    // A named argument is placed by that declaration's parameter names, exactly as in the call the
    // checker resolved.
    if (declarations.has_value() && declarations->declarations.size() > 1 && call != nullptr &&
        call->size() > 0 && writesExplicitTypeArguments(call->at(0))) {
        const generic_template_ptr_t chosen =
            selectedGenericTemplate(callee, typedRecordOf(call), call);
        if (chosen != nullptr) {
            declarations->declarations.erase(
                std::remove_if(
                    declarations->declarations.begin(),
                    declarations->declarations.end(),
                    [&](const CalleeDeclaration &declaration) {
                        return declaration.owner != static_cast<const void *>(chosen.get());
                    }),
                declarations->declarations.end());
            declarations->label = chosen->name;
        }
    }
    bool readable = declarations.has_value();
    if (readable) {
        for (const CalleeDeclaration &declaration : declarations->declarations) {
            // A `rest` parameter and a `constas` parameter are written at their own position, not
            // by name, and a declaration that records no name for a position answers nothing about
            // it: one such declaration is one the call's name does not reach.
            if (!declaration.readable) {
                readable = false;
                break;
            }
        }
    }
    if (named && readable) {
        bindNamedArgumentsToDeclarations(inputs, *declarations, call, isWith);
        return;
    }
    std::string label;
    if (signature == nullptr) {
        if (!named) {
            return;
        }
        const Argument &first =
            *std::find_if(inputs.begin(), inputs.end(), [](const Argument &input) {
                return input.name.has_value();
            });
        diags_->of(isWith ? SemanticDiag::WithArgumentCallee : SemanticDiag::ParamArgumentCallee)
            .atOrigin(first.expr->origin())
            .commit(*first.name, declarations ? declarations->label : call->at(0)->toString());
        throw BuildAbortException();
    }
    const size_t count = isWith ? signature->withTypesCount() : signature->normTypesCount();
    if (!named) {
        // Only a call that leaves a parameter out, or gives too many, has anything to bind
        // here; the arguments of a complete positional call are already in place.
        if (inputs.size() >= count) {
            // More arguments than parameters: the call reports the mismatch as it always has.
            return;
        }
    }
    if (isDrefNode(callee)) {
        const auto &target = nodeGraphOf(callee)->drefTarget(callee);
        if (std::holds_alternative<graph_vec_ptr_t>(target)) {
            const auto graphs = std::get<graph_vec_ptr_t>(target);
            if (graphs && graphs->size() == 1) {
                label = graphs->front()->name();
            }
        }
    }
    if (label.empty()) {
        label = signature->toString();
    }
    const auto *defaults = defaultsOfCallee(callee, isWith);
    // The name of the i-th parameter of the declaration, whichever list it is in: `with`
    // parameters first, then the ordinary ones, as the signature keeps them.
    const auto nameAt = [&](size_t i) {
        return std::string(signature->argNameAt(isWith ? i : signature->withTypesCount() + i));
    };
    if (named && !signature->hasArgNames()) {
        // A signature without names is not one a call can give arguments by name to: the
        // resolution reports the arguments instead.
        const Argument &first =
            *std::find_if(inputs.begin(), inputs.end(), [](const Argument &input) {
                return input.name.has_value();
            });
        diags_->of(isWith ? SemanticDiag::WithArgumentCallee : SemanticDiag::ParamArgumentCallee)
            .atOrigin(first.expr->origin())
            .commit(*first.name, label);
        throw BuildAbortException();
    }
    std::vector<Argument> ordered(count);
    std::vector<bool> filled(count, false);
    size_t positional = 0;
    for (const Argument &input : inputs) {
        size_t index = 0;
        if (input.name) {
            bool found = false;
            for (size_t i = 0; i < count; ++i) {
                if (*input.name == nameAt(i)) {
                    index = i;
                    found = true;
                    break;
                }
            }
            if (!found) {
                diags_
                    ->of(
                        isWith ? SemanticDiag::WithArgumentUnknown
                               : SemanticDiag::ParamArgumentUnknown)
                    .atOrigin(input.expr->origin())
                    .commit(*input.name, label);
                throw BuildAbortException();
            }
            if (filled[index]) {
                diags_
                    ->of(
                        isWith ? SemanticDiag::WithArgumentDuplicate
                               : SemanticDiag::ParamArgumentDuplicate)
                    .atOrigin(input.expr->origin())
                    .commit(*input.name, label);
                throw BuildAbortException();
            }
        } else {
            index = positional++;
            if (index >= count) {
                // A positional argument past the last parameter: the count mismatch below is
                // the older, more precise report for it, and a name can no longer be placed.
                return;
            }
        }
        ordered[index] = input;
        filled[index]  = true;
    }
    for (size_t i = 0; i < count; ++i) {
        if (filled[i]) {
            continue;
        }
        const bool hasDefault =
            defaults != nullptr && i < defaults->size() && (*defaults)[i].has_value();
        if (!hasDefault) {
            if (!named) {
                // A call written with too few positional arguments: the count mismatch the
                // call reports below is the older, more precise report for it.
                return;
            }
            diags_
                ->of(
                    isWith ? SemanticDiag::WithArgumentMissing : SemanticDiag::ParamArgumentMissing)
                .atOrigin(call->origin())
                .commit(nameAt(i), label);
            throw BuildAbortException();
        }
        // The default is one constant of the declaration: the call gets a static node holding
        // it, and no expression is evaluated here (design principles 6.4). Two calls in one
        // graph that leave the same parameter out share that node: the value was computed once.
        const ParameterDefaultValue &value = *(*defaults)[i];
        node_handle_t dataNode             = defaultArgumentNode(value);
        ordered[i] = Argument{dataNode, value.expr, std::nullopt};
        filled[i]  = true;
    }
    inputs = std::move(ordered);
    // The call reads its arguments by the declaration's parameter order, and the types are
    // built from the nodes in that order by the caller, once every deferred argument has been
    // built. Nothing here fills a type list: the two would diverge.
}

node_handle_t Builder::defaultArgumentNode(const ParameterDefaultValue &value) {
    // The default is one constant of the declaration: the call gets a static node holding
    // it, and no expression is evaluated here (design principles 6.4). Two calls in one
    // graph that leave the same parameter out share that node: the value was computed once.
    node_handle_t dataNode = recordedDefaultNode(value.expr);
    if (dataNode == nullptr) {
        dataNode = currGraph_->addStaticDataNode(value.data);
        rememberConstant(dataNode, value.data);
        registerNodeOrigin(context_, dataNode, value.expr, "gir.data.static.paramdefault");
        recordDefaultNode(value.expr, dataNode);
    }
    return dataNode;
}

node_handle_t Builder::recordedDefaultNode(const GCT::node_ptr_t &expr) const {
    if (!scratchLayers_.empty()) {
        const auto trial = scratchLayers_.back().defaultNodes.find(expr);
        if (trial != scratchLayers_.back().defaultNodes.end()) {
            return trial->second;
        }
    }
    const auto graph = defaultNodes_.find(currGraph_.get());
    if (graph == defaultNodes_.end()) {
        return nullptr;
    }
    const auto found = graph->second.find(expr);
    return found == graph->second.end() ? nullptr : found->second;
}

void Builder::recordDefaultNode(const GCT::node_ptr_t &expr, node_handle_t node) {
    if (!scratchLayers_.empty()) {
        scratchLayers_.back().defaultNodes[expr] = node;
        return;
    }
    defaultNodes_[currGraph_.get()][expr] = node;
}

} // namespace camel::compile::gir
