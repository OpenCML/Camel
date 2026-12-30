// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Decorators and tags: the graph a decorated block becomes and the value a decorator makes of a
 * function.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"

#include <atomic>
#include <cctype>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

node_handle_t
Builder::applyDecoratorAnno(const GCT::node_ptr_t &annoNode, node_handle_t funcValueNode) {
    GUARD(annoNode && annoNode->type() == GCT::NodeKind::ANNO, "Expected ANNO node.");
    GUARD(annoNode->size() == 1, "ANNO node should have exactly one lowered expression child.");
    GUARD(funcValueNode != nullptr, "Decorator input function value is null.");

    // `@name` or `@name<args>`: either way the expression is the decorator to call.
    const auto &decorator = annoNode->at(0);

    const std::string tmpScopeName = "__decorator_tmp_scope_" + std::to_string(syntheticRefIndex_);
    const std::string tmpRefName   = "__decorator_tmp_ref_" + std::to_string(syntheticRefIndex_++);
    nodeScope_                     = nodeScope_->enter(tmpScopeName);
    nodeScope_->insert(tmpRefName, funcValueNode);

    GCT::node_ptr_t linkNode = tree_->makeLink(1);
    *linkNode << tree_->clone(decorator);
    *linkNode << tree_->makeDRef(tmpRefName);
    // A call of the decorator is reported at the decorator.
    linkNode->setOrigin(decorator->origin());
    linkNode->at(1)->setOrigin(decorator->origin());
    // The call this builder makes is the application the checker resolved on the annotation the
    // program wrote: the link reads the annotation's record (`TypedTree::adopt`, same tree), so
    // the decorator's declaration is the one the checker chose, by its stable identity, and no
    // call site the program never wrote is resolved a second time here.
    if (GCT::Tree::of(annoNode) == tree_) {
        tree_->typed().adopt(tree_->idOf(annoNode), tree_->idOf(linkNode));
    }

    node_handle_t decoratedValue = visitLinkNode(linkNode);
    nodeScope_                   = nodeScope_->leave();
    return decoratedValue;
}

compile_graph_ptr_t Builder::buildDecoratedGraph(
    const std::string &funcName, const compile_graph_ptr_t &rawGraph,
    const std::vector<GCT::node_ptr_t> &annoNodes) {
    GUARD(rawGraph != nullptr, "Raw function graph is null.");
    if (annoNodes.empty()) {
        return rawGraph;
    }

    // The factory is a separate graph, not a statement in the enclosing sync chain.
    // Otherwise applying a local decorator overwrites lastSyncedNode_ with a node
    // belonging to this factory, and the next enclosing call links across graphs.
    struct RestoreSync {
        bool &synced;
        node_handle_t &last;
        bool outerSynced = false;
        node_handle_t outerLast;
        ~RestoreSync() {
            synced = outerSynced;
            last   = outerLast;
        }
    } restoreSync{synced_, lastSyncedNode_, synced_, lastSyncedNode_};
    synced_                    = false;
    lastSyncedNode_            = {};
    graph_ptr_t decoratedGraph = enterScope(
        FunctionType::create(param_vec_t{}, param_vec_t{}, nullptr),
        "__decorated__" + funcName + "_" + std::to_string(syntheticRefIndex_++));
    // `@d f` is `let f = d(f0)` and `d` is an ordinary function (design principles 9.1): the
    // shorthand writes the same semantics and carries no rule of its own. So the factory graph is
    // not macro here — the call of the decorator inside it is evaluated ahead of time exactly when
    // the decorator's own declaration says `#macro` (principles 9.8), which is what `#macro` means.
    registerGraphOrigin(
        context_,
        decoratedGraph,
        annoNodes.back(),
        unitIndexOf(decoratedGraph),
        "gir.func.decorated.graph",
        {},
        {},
        true);

    // Seed value is the original function object.
    node_handle_t decoratedValue = createFuncDataNode(rawGraph, true, false);
    for (auto it = annoNodes.rbegin(); it != annoNodes.rend(); ++it) {
        decoratedValue = applyDecoratorAnno(*it, decoratedValue);
    }

    // A decorated function *is* the function its decorators answered, and a call of it is a call
    // of that function (`visitLinkNode`). An answer of another type is a program that calls a
    // value holding no function: it is reported as that, at the decorator, and the call is
    // refused. Stopping the process would make the writer's decorator look like a broken
    // builder -- the report `visitLinkNode` gives for `T!` is this one (536999073).
    if (nodeTypeOf(decoratedValue)->code() != TypeCode::Function) {
        // Reported at the decorator the writer wrote (`@bad`), which is where the value that is
        // not a function came from; an ANNO node carries no position of its own.
        const GCT::node_ptr_t &decoratorExpr = annoNodes.front()->at(0);
        const std::string decoratorName      = writtenCalleeName(decoratorExpr);
        diags_->of(SemanticDiag::ArgumentsRejected)
            .atOrigin(decoratorExpr->origin())
            .commit(
                decoratorName.empty() ? std::string("the decorator") : "@" + decoratorName,
                "<" +
                    (rawGraph->funcType() != nullptr ? rawGraph->funcType()->toString()
                                                     : std::string("function")) +
                    "> ()",
                "the value the decorator answered has type '" +
                    nodeTypeOf(decoratedValue)->toString() +
                    "', and that is not a function: a decorated function is the function its "
                    "decorators answer, so this one has no function to be");
        throw BuildAbortException();
    }

    setGraphReturnFromResult(
        decoratedGraph,
        nodeIdOf(decoratedValue),
        nodeIdOf(decoratedValue),
        nodeTypeOf(decoratedValue));
    leaveScope();
    return decoratedGraph;
}

// ---- Decorated blocks (docs/reference/tags.cn.md 1) ---------------------------------------------

std::vector<GCT::node_ptr_t> Builder::appliedDecoratorsOf(const GCT::node_ptr_t &func) {
    std::vector<GCT::node_ptr_t> annos;
    for (size_t i = 2; i < func->size(); ++i) {
        if (func->at(i) && func->at(i)->type() == GCT::NodeKind::ANNO) {
            annos.push_back(func->at(i));
        }
    }
    return annos;
}

node_handle_t Builder::visitDecoratedBlock(const GCT::node_ptr_t &link, bool unused) {
    ENTER("DECORATED_BLOCK");
    // `@d { ... }` is the block as a function of no parameters, passed to the decorators and
    // called right where it is written (docs/reference/tags.cn.md 1). The block is lowered as a
    // plain block would be (its scope, its exits, its value); the function's value is the
    // block's, and is dropped when nothing takes the block's value.
    const GCT::node_ptr_t func                    = link->at(0);
    const GCT::node_ptr_t body                    = func->at(1);
    const std::vector<GCT::node_ptr_t> decorators = appliedDecoratorsOf(func);
    if (decorators.empty()) {
        // A block with no decorators is the block itself, built in place as a plain block is.
        unusedStatement_     = unused ? body : nullptr;
        node_handle_t result = visitExecNode(body);
        LEAVE("DECORATED_BLOCK");
        return result;
    }
    if (unused) {
        droppedBodies_.insert(body);
    }
    // The names of the body around that the block writes are its `var` parameters, so that the
    // function the decorators take is the block as a function of what it changes.
    const std::vector<std::string> written = outerNamesWrittenIn(body);
    if (!written.empty()) {
        FunctionTypeFactory factory;
        factory.setHasCompileInfo(true);
        for (const std::string &name : written) {
            factory.addNormArg(name, ssa_.find(nodeScope_, name)->type, true);
        }
        func->at(0)->setDataType(factory.buildOpen());
    }
    compile_graph_ptr_t graph = visitFuncNode(func);
    node_handle_t value = createFuncDataNode(graph, true, false);
    for (auto it = decorators.rbegin(); it != decorators.rend(); ++it) {
        value = applyDecoratorAnno(*it, value);
    }
    // The call, as if written here: `(decorated)()`.
    const std::string scopeName = "__block_tmp_scope_" + std::to_string(syntheticRefIndex_);
    const std::string refName   = "__block_tmp_ref_" + std::to_string(syntheticRefIndex_++);
    nodeScope_                  = nodeScope_->enter(scopeName);
    nodeScope_->insert(refName, value);
    GCT::node_ptr_t call = tree_->makeLink(written.size());
    GCT::node_ptr_t ref  = tree_->makeDRef(refName);
    ref->setOrigin(link->origin());
    call->setOrigin(link->origin());
    *call << ref;
    for (const std::string &name : written) {
        GCT::node_ptr_t argument = tree_->makeDRef(name);
        argument->setOrigin(link->origin());
        *call << argument;
    }
    node_handle_t result{};
    try {
        // The call is the statement the block is, so a block whose value nothing takes is a call
        // whose result nothing takes.
        unusedStatement_ = unused ? call : nullptr;
        result           = visitLinkNode(call);
    } catch (...) {
        nodeScope_ = nodeScope_->leave();
        throw;
    }
    nodeScope_ = nodeScope_->leave();
    LEAVE("DECORATED_BLOCK");
    return result;
}

std::vector<std::string> Builder::outerNamesWrittenIn(const GCT::node_ptr_t &body) {
    std::vector<std::string> names;
    const auto walk = [&](const GCT::node_ptr_t &node, const auto &self) -> void {
        if (node == nullptr) {
            return;
        }
        if (node->type() == GCT::NodeKind::ASSIGN) {
            const GCT::Node *root = placeRootOf(node->assignmentTarget());
            if (root != nullptr) {
                const std::string name     = moduleLevelName(root->name());
                const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
                if (entry != nullptr && entry->type != nullptr &&
                    std::ranges::find(names, name) == names.end()) {
                    names.push_back(name);
                }
            }
        }
        // A name handed to a `var` parameter is written by the call (the callee hands the final
        // value back and the name is rebound to it), as the body of a loop finds it.
        if (node->type() == GCT::NodeKind::LINK || node->type() == GCT::NodeKind::WITH) {
            for (size_t argument = 1; argument < node->size(); ++argument) {
                const GCT::Node *root = placeRootOf(node->at(argument));
                if (root == nullptr || !argumentMayWriteBack(node, argument, {})) {
                    continue;
                }
                const std::string name     = moduleLevelName(root->name());
                const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
                if (entry != nullptr && entry->type != nullptr &&
                    std::ranges::find(names, name) == names.end()) {
                    names.push_back(name);
                }
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            self(node->at(i), self);
        }
    };
    walk(body, walk);
    return names;
}

graph_set_ptr_t
Builder::overloadsOfDecorated(const std::string &name, const compile_graph_ptr_t &decorated) {
    auto graphs = graphsAt(name);
    if (!graphs.has_value() || graphs.value()->size() < 2) {
        return nullptr;
    }
    for (const auto &g : *graphs.value()) {
        auto it = decoratedOf_.find(g.get());
        if (it != decoratedOf_.end() && it->second == decorated) {
            return graphs.value();
        }
    }
    return nullptr;
}

node_handle_t Builder::lowerDecoratedGraphValue(
    const compile_graph_ptr_t &decoratedGraph, const GCT::node_ptr_t &origin) {
    currGraph_->addDependencyGraph(decoratedGraph);
    if (!decoratedGraph->funcType()->hasExitType() ||
        decoratedGraph->funcType()->exitType()->code() != TypeCode::Function) {
        diags_->of(SemanticDiag::ArgumentsMismatch)
            .atOrigin(origin->origin())
            .commit(
                "decorated graph should return function",
                decoratedGraph->funcType()->toString());
        throw BuildAbortException();
    }
    node_handle_t decoratorFactoryValue = createFuncDataNode(decoratedGraph, true, false);
    node_handle_t decoratorInvoke =
        addCallSite(currGraph_, decoratedGraph->funcType()->loweredExitType());
    linkNodes(LinkType::With, decoratorFactoryValue, decoratorInvoke);
    return decoratorInvoke;
}

node_handle_t
Builder::applyTagOperator(const char *op, const std::string &name, const GCT::node_ptr_t &origin) {
    GCT::node_ptr_t callee = tree_->makeDRef(op);
    callee->setOrigin(origin->origin());
    oper_group_ptr_t group = builtinOperatorGroupNamed(op);
    if (group == nullptr) {
        group = importedOperatorGroupNamed(op);
    }
    return applyTagOperatorCall(callee, group, name, origin);
}

node_handle_t Builder::applyTagOperator(
    camel::core::OperId op, const std::string &name, const GCT::node_ptr_t &origin) {
    GCT::node_ptr_t callee = internalOperatorDref(op);
    callee->setOrigin(origin->origin());
    return applyTagOperatorCall(callee, internalOperatorGroup(op), name, origin);
}

node_handle_t Builder::applyTagOperatorCall(
    const GCT::node_ptr_t &callee, const oper_group_ptr_t &group, const std::string &name,
    const GCT::node_ptr_t &origin) {
    // An ordinary call, built from a synthesized GCT so that capturing the operand from an
    // enclosing graph, overload resolution and origins are what they are for any call.
    const auto make = [&](GCT::node_ptr_t node) {
        node->setOrigin(origin->origin());
        return node;
    };
    GCT::node_ptr_t call = make(tree_->makeLink(1));
    *call << callee << make(tree_->makeDRef(name));
    recordMadeCallOperator(call, group);
    return visitLinkNode(call);
}

} // namespace camel::compile::gir
