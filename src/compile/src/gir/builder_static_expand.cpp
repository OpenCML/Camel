// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// A `static` call that is not a value the build knows is the callee's body built at the call
/// (design principles 6.5): "a call is expanded -- the arguments the build does not know stay
/// code, and the parts it does know are computed beside them". The expansion is the ordinary
/// body build, into the caller's graph, with the parameters bound to the arguments: there is no
/// call node and no second implementation of expansion. The same body is expanded for a function
/// declared by name, an instance of a generic function and a function value or literal; the
/// rewrite engine's right-side expansion (`writings`) is the same rule applied where a rule has
/// the values the match gave.
#include "builder.h"
#include "builder_helpers.h"

#include <algorithm>

namespace camel::compile::gir {

using namespace camel::core::type;

namespace {
/// Whether a body declares a named function of its own. Such a declaration is made once, where
/// the body is written; expanding the body again would have to declare it a second time, which
/// the language refuses.
bool declaresFunction(const GCT::node_ptr_t &node) {
    if (node == nullptr) {
        return false;
    }
    if (node->type() == GCT::NodeKind::FUNC && !node->name().empty() &&
        !node->nativeDeclaration()) {
        return true;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (declaresFunction(node->at(i))) {
            return true;
        }
    }
    return false;
}
} // namespace

bool Builder::isRuleRightSideName(const std::string &name) {
    // `name__rhs` and its instances `name__rhs<T>`, whichever module names it.
    std::string base = name;
    if (const auto instance = base.find('<'); instance != std::string::npos) {
        base.erase(instance);
    }
    if (const auto scope = base.rfind("::"); scope != std::string::npos) {
        base.erase(0, scope + 2);
    }
    return base.size() > 5 && base.compare(base.size() - 5, 5, "__rhs") == 0;
}

void Builder::rememberStaticBody(const compile_graph_ptr_t &graph, const GCT::node_ptr_t &func) {
    if (graph == nullptr || func == nullptr) {
        return;
    }
    StaticBody body;
    body.func                  = func;
    body.module                = module_;
    body.namespacePath         = namespacePath_;
    body.usingFrames           = usingFrames_;
    body.bodyScope             = nodeScope_;
    body.graphScope            = graphScope_;
    body.decoratedScope        = decoratedScope_;
    body.templateScope         = templateScope_;
    body.typeBindings          = typeBindings_;
    body.constas               = constasBindings_;
    body.extents               = extentBindings_;
    body.attrs                 = currentAttrs_;
    body.permissions           = numericPermissions_;
    staticBodies_[graph.get()] = std::move(body);
}

[[noreturn]] void Builder::reportStaticCallFailure(
    const GCT::node_ptr_t &call, const std::string &callee, const std::string &reason) {
    FoldedCall folded;
    folded.call = writtenCallName(call);
    if (folded.call.empty()) {
        folded.call = callee.empty() ? std::string("the call") : callee;
    }
    folded.refusal = FoldRefusal::NotEvaluable;
    folded.reason  = reason;
    reportFoldRefusal(folded, call);
}

node_handle_t Builder::expandStaticCall(
    const GCT::node_ptr_t &call, node_handle_t callNode, node_handle_t calleeValue,
    const compile_graph_ptr_t &targetGraph, const oper_idx_ptr_t &targetOperator,
    const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
    FunctionType *calleeType, Type *expectedResult, bool negated) {
    (void)negated; // the caller negates the expanded value, as it negates an ordinary call's
    // A rule's right side is expanded by the rewrite engine when the rule is applied: it has the
    // values the match gave, and a marked step of a pattern is not done while the pattern is
    // built. The call stays the CALL the engine reads.
    if (buildingRuleRightSide()) {
        return nullptr;
    }
    const std::string shown  = writtenCallName(call);
    const std::string callee = !shown.empty()           ? shown
                               : targetGraph != nullptr ? targetGraph->name()
                               : calleeType != nullptr  ? calleeType->toString()
                                                        : std::string("the call");
    // The depth the call is expanded at: the expansion enters the declaring module's state
    // (`inModule`), which starts the depth at zero, so it is kept here and handed on.
    const size_t outerDepth = instantiationDepth_;
    if (outerDepth >= kMaxInstantiationDepth) {
        // A `static` call whose argument the build does not know expands its body, and a body
        // that marks a call of itself expands for ever: the build stops it here, as the
        // evaluator stops a recursion over constants that never reaches a value (design
        // principles 6.5: a step marked `static` that cannot be done is a compile-time error).
        FoldedCall folded;
        folded.call    = callee;
        folded.refusal = FoldRefusal::TooDeep;
        folded.reason  = std::format(
            "the calls of '{}' nest more than {} deep while the graph is built, with arguments "
            "the build does not know at the deepest ones; a recursion the build cannot reach a "
            "value for has no end here",
            callee,
            kMaxInstantiationDepth);
        reportFoldRefusal(folded, call);
    }
    if (targetOperator != nullptr) {
        // A call that resolved to an operator has no body a `static` call could expand: what
        // runs is the operator's own kernel (a built-in, a native declaration, or the
        // implementation its record names). The step is therefore done only when the build
        // computes its value, which `foldStaticCall` tried before this ordinary call was built;
        // a value the build does not know, or one the build cannot compute, leaves the marked
        // step undone, which is an error in ordinary code (design principles 6.5).
        for (const std::vector<Argument> *inputs : {&withInputs, &normInputs}) {
            for (const Argument &argument : *inputs) {
                if (argument.node == nullptr || constantOfNode(argument.node) != nullptr) {
                    continue;
                }
                std::string written = "the argument";
                if (argument.expr != nullptr) {
                    if (argument.expr->type() == GCT::NodeKind::DREF &&
                        !argument.expr->name().empty()) {
                        written = "'" + argument.expr->name() + "'";
                    } else if (std::string text = sourceTextOf(argument.expr); !text.empty()) {
                        written = "'" + text + "'";
                    }
                }
                FoldedCall folded;
                folded.call    = callee;
                folded.refusal = FoldRefusal::ArgumentNotConstant;
                folded.reason  = std::format(
                    "it reads {}, which the build does not know here, and an operator (or a "
                    "declaration with no body) has no body the expansion of the call could keep "
                    "that argument as code in",
                    written);
                reportFoldRefusal(folded, call);
            }
        }
        FoldedCall folded;
        folded.call    = callee;
        folded.refusal = FoldRefusal::NotEvaluable;
        folded.reason  = "its callee has no body the build could expand (it is an operator or a "
                         "declaration with no body), and its value is not one the build computes "
                         "from the values it is given";
        reportFoldRefusal(folded, call);
    }
    if (calleeType == nullptr) {
        // The ordinary build reports what is wrong with the callee; it is not a marked step the
        // expansion can answer.
        return nullptr;
    }
    compile_graph_ptr_t calleeGraph = targetGraph;
    if (calleeGraph == nullptr) {
        if (calleeValue == nullptr) {
            // A call of a name that resolves to no plain graph: a decorated function runs what
            // its decorations made of it, which is code the call runs, not a body to expand.
            reportStaticCallFailure(
                call,
                callee,
                "the call runs what the callee's decorations made of it, which the build has no "
                "body of to expand here");
        }
        // A call through a value: the value holds the function it was made from (a named function,
        // a literal, a closure), and that function's body is what the call specializes to.
        calleeGraph = functionValueGraphOf(calleeValue);
        if (calleeGraph == nullptr) {
            reportStaticCallFailure(
                call,
                callee,
                "the value it calls is not a function the build knows here: its body is decided at "
                "run time (a parameter, or a value built elsewhere), so the call has nothing to "
                "expand");
        }
    }
    const auto known = staticBodies_.find(calleeGraph.get());
    if (known == staticBodies_.end() || known->second.func == nullptr ||
        known->second.func->size() < 2) {
        reportStaticCallFailure(
            call,
            callee,
            "its body is not one the build can expand (a declaration with no body, a function "
            "built by its decorators, or one the build did not compile here)");
    }
    if (failedBodies_.contains(calleeGraph.get())) {
        // Its own body did not build and said why: the ordinary call stands, so the report is the
        // body's and not a second one from building the same body here.
        return nullptr;
    }
    const StaticBody &body = known->second;
    // The body this call expands may be a generic instance's checked copy: the reads of its nodes
    // during the expansion go through the instance table's record for the copy.
    std::string bodyKey;
    if (body.func != nullptr) {
        if (const GCT::Tree *bodyTree = GCT::Tree::of(body.func); bodyTree != nullptr) {
            if (camel::compile::typecheck::GenericsState *state = generics(); state != nullptr) {
                if (const auto *record =
                        state->table.findByBody(bodyTree, bodyTree->idOf(body.func));
                    record != nullptr) {
                    bodyKey = record->key.text;
                }
            }
        }
    }
    InstanceReadScope instanceRead(*this, bodyKey);
    if (declaresFunction(body.func->at(1))) {
        reportStaticCallFailure(
            call,
            callee,
            "its body declares a function of its own, which an expansion at the call would have "
            "to declare a second time");
    }
    // The values a closed-over body reads are not its parameters: a function value carries them
    // (a bind holds the values it captured), and a nested function called by name captures them
    // from the graph the call is written in. The expansion binds those names to the values the
    // call gives them, as a direct call passes its captures.
    std::vector<std::pair<std::string, node_handle_t>> captures;
    // A callee taken from the cache keeps its captures by the names its body recorded until their
    // values are built; the expansion binds the same values.
    restoreCachedCaptures(calleeGraph.get());
    if (calleeValue != nullptr) {
        const node_handle_t value = throughCopy(calleeValue);
        const auto found          = capturedValues_.find(calleeGraph.get());
        if (value != nullptr && nodeKindOf(value) == runtime::GCNodeKind::Bind &&
            found != capturedValues_.end() && withInputsOf(value).size() == found->second.size()) {
            const auto refs = withInputsOf(value);
            for (size_t i = 0; i < refs.size(); ++i) {
                captures.emplace_back(
                    found->second[i].name,
                    nodeGraphOf(value)->view().ref(refs[i]));
            }
        }
    } else if (
        const auto found = capturedValues_.find(calleeGraph.get());
        found != capturedValues_.end() && !found->second.empty()) {
        for (const CapturedValue &value : found->second) {
            captures.emplace_back(value.name, captureInto(currGraph_, value.origin, value.name));
        }
    }
    if (calleeType->hasRest() || calleeType->hasWithRest()) {
        reportStaticCallFailure(
            call,
            callee,
            "a rest parameter takes its arguments as a pack the call has to build its body around, "
            "which an expansion of the call does not bind");
    }
    for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
        if (calleeType->withIsVarAt(i)) {
            reportStaticCallFailure(
                call,
                callee,
                "a 'with' parameter it writes back (var) has no value to hand back through a call "
                "expanded at build time");
        }
    }
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        if (calleeType->normIsVarAt(i)) {
            reportStaticCallFailure(
                call,
                callee,
                "a parameter it writes back (var) has no place to write back to through a call "
                "expanded at build time");
        }
    }
    if (const auto *tuples = GCT::Tree::of(body.func)->tupleParamsOf(body.func);
        tuples != nullptr && !tuples->empty()) {
        reportStaticCallFailure(
            call,
            callee,
            "a parameter it unpacks into names has no port an expansion of the call would bind "
            "those names to");
    }
    // The runtime parameters: the `constas` ones are compile-time values with neither a port nor
    // an argument (design principles 5.4).
    const size_t runtimeWith = calleeType->withTypesCount() - calleeType->withConstasCount();
    const size_t runtimeNorm = calleeType->normTypesCount() - calleeType->normConstasCount();
    if (withInputs.size() != runtimeWith || normInputs.size() != runtimeNorm) {
        // The ordinary build says what does not fit; it is not a step to expand.
        return nullptr;
    }
    Type *exitType = calleeType->hasExitType() ? calleeType->exitType() : nullptr;
    const compile_graph_ptr_t callerGraph = currGraph_;
    node_handle_t expanded                = nullptr;
    // Where the caller's `sync` chain stands when the expanded body's statements have chained on
    // from it: the body is built as a block of the caller's chain, not as a body that runs beside
    // it (the same reading a sync block written inside a sync block has).
    node_handle_t bodyTail = nullptr;
    const auto run         = [&] {
        // Everything the caller's build reads while an argument is built is put back when the
        // expansion ends: the same state a rest call expansion saves (`inlineRestCall`).
        struct ExpansionState {
            Builder &self;
            compile_graph_ptr_t graph;
            node_scope_ptr_t nodeScope;
            graph_scope_ptr_t graphScope;
            decorated_scope_ptr_t decoratedScope;
            template_scope_ptr_t templateScope;
            type_bindings_t bindings;
            ConstasValues constas;
            camel::core::type::ExtentValues extents;
            camel::core::sem::PermissionMask permissions;
            bool synced, varied, declaresVariable, calleeAllowed;
            node_handle_t lastSynced;
            const GCT::Node *syncedOverride, *unused;
            std::pair<GCT::node_ptr_t, node_handle_t> lastBlock;
            Type *expected;
            camel::core::module::module_ptr_t module;
            std::vector<std::string> namespacePath;
            std::vector<const std::vector<Reference> *> usingFrames;
            StaticBodyScope *staticBody;
            size_t staticDepth;
            RestBody *restBody;
            std::vector<RestBinding> restBindings;
            std::vector<std::vector<StaticValueBinding>> staticValues;
            explicit ExpansionState(Builder &b)
                : self(b), graph(b.currGraph_), nodeScope(b.nodeScope_), graphScope(b.graphScope_),
                  decoratedScope(b.decoratedScope_), templateScope(b.templateScope_),
                  bindings(b.typeBindings_), constas(b.constasBindings_),
                  extents(b.extentBindings_), permissions(b.numericPermissions_), synced(b.synced_),
                  varied(b.varied_), declaresVariable(b.declaresVariable_),
                  calleeAllowed(b.genericCalleeAllowed_), lastSynced(b.lastSyncedNode_),
                  syncedOverride(b.syncedBlockOverride_), unused(b.unusedStatement_),
                  lastBlock(b.lastBlockStatement_), expected(b.expectedValueType_),
                  module(b.module_), namespacePath(b.namespacePath_), usingFrames(b.usingFrames_),
                  staticBody(std::exchange(b.activeStaticBody_, nullptr)),
                  staticDepth(std::exchange(b.staticDepth_, 0)),
                  restBody(std::exchange(b.activeRestBody_, nullptr)),
                  restBindings(std::move(b.restBindings_)),
                  staticValues(std::move(b.staticValueScopes_)) {
                // A nested body does not read the enclosing expansion's compile-time names or its
                // rest parameters (`buildFuncBody` says the same for a function); its own are
                // bound below.
                b.restBindings_.clear();
                b.staticValueScopes_.clear();
            }
            ~ExpansionState() {
                self.currGraph_            = graph;
                self.nodeScope_            = nodeScope;
                self.graphScope_           = graphScope;
                self.decoratedScope_       = decoratedScope;
                self.templateScope_        = templateScope;
                self.typeBindings_         = std::move(bindings);
                self.constasBindings_      = std::move(constas);
                self.extentBindings_       = std::move(extents);
                self.numericPermissions_   = permissions;
                self.synced_               = synced;
                self.varied_               = varied;
                self.declaresVariable_     = declaresVariable;
                self.genericCalleeAllowed_ = calleeAllowed;
                self.lastSyncedNode_       = lastSynced;
                self.syncedBlockOverride_  = syncedOverride;
                self.unusedStatement_      = unused;
                self.lastBlockStatement_   = lastBlock;
                self.expectedValueType_    = expected;
                self.module_               = module;
                self.namespacePath_        = std::move(namespacePath);
                self.usingFrames_          = std::move(usingFrames);
                self.activeStaticBody_     = staticBody;
                self.staticDepth_          = staticDepth;
                self.activeRestBody_       = restBody;
                self.restBindings_         = std::move(restBindings);
                self.staticValueScopes_    = std::move(staticValues);
            }
        } state(*this);
        // The body is built where the marked call stands: the known parts of the body are the
        // marked call's own computations (design principles 6.5). The scope gives this expansion
        // its call and restores the enclosing expansion, if there is one, on every exit.
        StaticExpansionScope expansionScope(*this, call);
        instantiationDepth_ = outerDepth + 1;
        AttrScope attrs(currentAttrs_, body.attrs);
        currGraph_ = callerGraph;
        module_               = body.module;
        namespacePath_        = body.namespacePath;
        usingFrames_          = body.usingFrames;
        nodeScope_            = body.bodyScope;
        graphScope_           = body.graphScope;
        decoratedScope_       = body.decoratedScope;
        templateScope_        = body.templateScope;
        typeBindings_         = body.typeBindings;
        constasBindings_      = body.constas;
        extentBindings_       = body.extents;
        numericPermissions_   = body.permissions;
        synced_               = state.synced;
        varied_               = false;
        declaresVariable_     = false;
        genericCalleeAllowed_ = false;
        expectedValueType_    = exitType != nullptr ? exitType : expectedResult;
        activeRestBody_       = nullptr;
        RestBody bodyScope;
        bodyScope.exitType = exitType;
        activeRestBody_    = &bodyScope;
        enterBlockScope();
        try {
            // The `constas` values the body reads are static values, as they are when the body is
            // built for an instance (design principles 5.4).
            staticValueScopes_.emplace_back();
            for (const auto &[constasName, constasValue] : body.constas) {
                node_handle_t constant = callerGraph->addStaticDataNode(constasValue.data);
                rememberConstant(constant, constasValue.data);
                registerNodeOrigin(context_, constant, body.func, "gir.data.static.constas");
                staticValueScopes_.back().push_back(
                    {constasName, constasKeyOf(constasValue.data), constant});
            }
            // The parameters are bound by name, as the body build binds its ports; a `with`
            // parameter of the call takes the value the call gave it, in the declaration's order.
            const auto nameOf = [&](size_t index, size_t positional) -> std::string {
                if (calleeType->hasArgNames() && index < calleeType->argNamesCount()) {
                    std::string name(calleeType->argNameAt(index));
                    if (!name.empty()) {
                        return name;
                    }
                }
                return std::format("arg{}", positional);
            };
            const auto bind = [&](const std::string &name, node_handle_t value) {
                if (!insertNode(name, value)) {
                    diags_->of(SemanticDiag::DuplicateParameter)
                        .atOrigin(call->origin())
                        .commit(name);
                    throw BuildAbortException();
                }
            };
            size_t with = 0;
            for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
                if (calleeType->withIsConstasAt(i)) {
                    continue;
                }
                bind(nameOf(i, i), withInputs[with++].node);
            }
            size_t norm = 0;
            for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
                if (calleeType->normIsConstasAt(i)) {
                    continue;
                }
                const size_t index = calleeType->withTypesCount() + i;
                bind(nameOf(index, index), normInputs[norm++].node);
            }
            for (const auto &[name, value] : captures) {
                bind(name, value);
            }
            if (state.synced) {
                // A `static` call written in a `sync` block stands in its chain: the body's
                // statements chain on from the statements before the call.
                syncedBlockOverride_ = body.func->at(1);
            }
            node_handle_t bodyResult =
                visitExecNode(body.func->at(1), exitType != nullptr ? exitType : expectedResult);
            bodyTail = lastSyncedNode_;
            if (bodyScope.returned) {
                bodyResult = bodyScope.value;
            }
            if (exitType != nullptr && exitType->code() != TypeCode::Void &&
                bodyResult != nullptr) {
                node_handle_t entered = checkValue(bodyResult, exitType, call);
                if (entered == nullptr) {
                    diags_->of(SemanticDiag::ReturnTypeMismatch)
                        .atOrigin(call->origin())
                        .commit(
                            valueTypeOf(nodeTypeOf(bodyResult))->toString(),
                            exitType->toString(),
                            calleeGraph->name() + ": " + calleeType->toString());
                    throw BuildAbortException();
                }
                bodyResult = entered;
            }
            // A body of no value hands on the node its last statement stands at (an effect node),
            // as a call of it does: that node is what the caller's chain continues from. Only a
            // `return` with no value leaves nothing, and that is the ordinary call's nothing too.
            leaveBlockScope();
            expanded = bodyResult;
        } catch (...) {
            leaveBlockScope();
            throw;
        }
    };
    // The body is built in the module that declares it, as the rest expansion builds one: its
    // names are that module's and its top-level constants are read there.
    if (body.module == nullptr || !inModule(body.module, [&](Builder &) { run(); })) {
        run();
    }
    instantiationDepth_ = outerDepth;
    // The call is the body now: the call node the ordinary build made is not the call. Its
    // capture sites go with it, and the name of the function is the body's own.
    const bool chained = synced_ && callIsChainStatement(callNode);
    auto &draft        = callerGraph->transaction().edit();
    if (callNode != nullptr && draft.containsNode(nodeIdOf(callNode))) {
        draft.eraseNode(nodeIdOf(callNode));
    }
    std::erase_if(captureSites_, [&](const CaptureSite &site) { return site.call == callNode; });
    typeFoldedValues_.erase(callNode);
    terminalSealedValues_.erase(callNode);
    handedBackPlaces_.erase(callNode);
    if (chained && bodyTail != nullptr) {
        // A statement of the caller's sync chain: the body's statements were linked into the
        // chain as they were built, and the chain goes on from the last of them.
        lastSyncedNode_ = bodyTail;
    }
    return expanded;
}

} // namespace camel::compile::gir