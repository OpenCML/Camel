// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The answer a call gives for a name and the values it hands back (calleeValueOf), the conditions
 * a name is read by (argumentMayWriteBack, nameIsSsa), the name a tag binds (bindTemporary), and a
 * function's `var` parameters (bindVarParameter, packVarResults, wholeOfParts).
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/context/context.h"
#include "camel/core/trace.h"
#include <format>

#include "camel/compile/gir/static_function.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"

#include <atomic>
#include <cctype>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

/// What the value a callee name denotes is, as far as this layer can say before the call is
/// built: a function of the program, whose signature the declaration carries; an operator
/// group, whose type the arguments choose; or nothing this scan can name.
///
/// A `var` position is a property of a function type, so the answer to "does this call write
/// this argument back" is read off the value the name stands for -- its signature when it is a
/// function, its kind when it is a set of overloads -- never off the spelling of the name. The
/// spelling only says *which* value is meant (`calleeValueOf`), through the same layers
/// `visitDRefNode` resolves them in.
enum class CalleeValueKind : uint8_t { Unknown, Operator, Function };
struct CalleeValue {
    CalleeValueKind kind = CalleeValueKind::Unknown;
    std::vector<const FunctionType *> signatures;
};

std::string Builder::bindTemporary(node_handle_t node) {
    std::string name = "$tagged" + std::to_string(tagTemporaries_++);
    insertNode(name, node);
    return name;
}

CalleeValue Builder::calleeValueOf(const GCT::Node *callee) {
    CalleeValue value;
    if (callee == nullptr) {
        return value;
    }
    // An operator the compiler made for this node (`:op/assn_i`, `:enum/field`): the id is what
    // names it, and its overloads are a group rather than a function value. Whether such a group
    // writes an argument back is the group's own business -- for the assignment it is the rebinding
    // the builder writes (`ssaAssignmentOf`), not a `var` parameter of a call -- so it is not a
    // write-back this scan counts.
    if (GCT::Tree::of(callee)->operRefOf(callee).has_value()) {
        value.kind = CalleeValueKind::Operator;
        return value;
    }
    const std::string &written = callee->name();
    // A name the compiler wrote for a built-in operator it means itself (`core::compilerNamedOperator`:
    // the `filter` and `map` of a comprehension, the `range` an interval is). The built-in module is
    // where the build resolves it (visitDRefNode), and what it names is a group, so the answer is the
    // same as for any other operator.
    if (written.starts_with(kBuiltinPrefix)) {
        if (context_ != nullptr) {
            const auto entity =
                context_->importModule("")->getNativeEntity(Reference(written.substr(
                    kBuiltinPrefix.size())));
            if (entity.has_value() && entity->isOperGroup()) {
                value.kind = CalleeValueKind::Operator;
            }
        }
        return value;
    }
    // This module's own functions: their graphs exist from the moment the module is declared, and
    // the signature each carries is the one its declaration wrote (design principles 14.2, layers
    // 1 and 2; a name this body binds was answered before this is asked).
    if (const ModuleUnit *unit = currentModuleUnit(); unit != nullptr) {
        if (auto graphs = unit->graphScope->get(moduleLevelName(written), false);
            graphs.has_value()) {
            for (const auto &graph : **graphs) {
                if (graph != nullptr) {
                    value.signatures.push_back(graph->funcType());
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return value;
            }
        }
    }
    // The signatures the values a name can stand for carry, in one place: the graphs of the
    // functions declared under it, and the template of a generic one (its declared type is what
    // the name stands for until a call instantiates it). A decorated name is deliberately left
    // out: what it stands for is the decorated graph, whose type is not the declaration's, and a
    // call written as a `var` argument reads the declaration's marks -- reading the decorated
    // type here would turn a cell into a value.
    const auto collectSignatures = [&value](
                                       const graph_scope_ptr_t &graphs,
                                       const template_scope_ptr_t &templates,
                                       const std::string &name) -> bool {
        value.signatures.clear();
        if (graphs != nullptr) {
            if (auto found = graphs->get(name, false); found.has_value()) {
                for (const auto &graph : **found) {
                    if (graph != nullptr) {
                        value.signatures.push_back(graph->funcType());
                    }
                }
            }
        }
        if (value.signatures.empty() && templates != nullptr) {
            if (auto found = templates->get(name);
                found.has_value() && static_cast<bool>(found.value())) {
                // Every overload of the name is a template of its own; the union of their
                // declared types is what the name stands for until a call instantiates one.
                for (const auto &tmpl : *found.value().group()) {
                    if (tmpl == nullptr) {
                        continue;
                    }
                    const FunctionType *signature = tmpl->funcType;
                    if (signature == nullptr && tmpl->func != nullptr && tmpl->func->size() > 0 &&
                        tmpl->func->at(0) != nullptr) {
                        signature = asFunctionType(tmpl->func->at(0)->dataType());
                    }
                    if (signature != nullptr) {
                        value.signatures.push_back(signature);
                    }
                }
            }
        }
        return !value.signatures.empty();
    };
    // The entity an import layer brings, read the same way.
    const auto collectFromEntity = [&value](const camel::core::module::entity &entity) -> bool {
        if (entity.isOperGroup()) {
            value.kind = CalleeValueKind::Operator;
            return true;
        }
        if (camel::core::module::detail::EntityAccess::isGraphSet(entity)) {
            for (const auto &graph : *asCompileGraphSet(
                     camel::core::module::detail::EntityAccess::graphSet(entity))) {
                if (graph != nullptr) {
                    value.signatures.push_back(graph->funcType());
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return true;
            }
        }
        if (camel::core::module::detail::EntityAccess::isGenericTemplate(entity)) {
            for (const camel::compile::TemplatePtr &tmpl :
                 camel::compile::templatesOfEntity(entity)) {
                if (tmpl == nullptr) {
                    continue;
                }
                const FunctionType *signature = tmpl->funcType;
                if (signature == nullptr && tmpl->func != nullptr && tmpl->func->size() > 0 &&
                    tmpl->func->at(0) != nullptr) {
                    signature = asFunctionType(tmpl->func->at(0)->dataType());
                }
                if (signature != nullptr) {
                    value.signatures.push_back(signature);
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return true;
            }
        }
        return false; // a decorated one or an exported value: the type is not read here
    };
    const ModuleUnit *unit = currentModuleUnit();
    // This module's own functions, by the name the module declares them under (design principles
    // 14.2, layers 1 and 2; a name this body binds was answered before this is asked).
    if (unit != nullptr &&
        collectSignatures(
            unit->graphScope, unit->templateScope,
            moduleLevelName(written))) {
        value.kind = CalleeValueKind::Function;
        return value;
    }
    // A function declared in a body of this one, in the scopes between here and the module's top
    // level: those are functions the program made where it stands, and their declarations carry
    // the same types.
    if (unit != nullptr) {
        for (graph_scope_ptr_t scope = graphScope_; scope != nullptr && scope != unit->graphScope;
             scope                   = scope->outer()) {
            if (auto found = scope->get(written, false); found.has_value()) {
                for (const auto &graph : **found) {
                    if (graph != nullptr) {
                        value.signatures.push_back(graph->funcType());
                    }
                }
                if (!value.signatures.empty()) {
                    value.kind = CalleeValueKind::Function;
                    return value;
                }
            }
        }
    }
    // Layers 3 to 5, in the order visitDRefNode reads them: a name imported by name, then a name
    // a `using namespace` in force brings, then a spelling an import brings (operators take their
    // overloads from every layer), then the ambient ones.
    std::optional<camel::core::module::entity> entity;
    if (module_->hasImportedRef(written, ImportLayer::Named)) {
        entity = importedEntity(written, ImportLayer::Named);
    }
    if (!entity.has_value()) {
        if (auto match = throughUsing(written, const_cast<GCT::Node *>(callee));
            match.has_value()) {
            if (!match->ownName.empty()) {
                // A name of this module, opened by a `using namespace` of one of its namespaces.
                if (unit != nullptr &&
                    collectSignatures(
                        unit->graphScope, unit->templateScope,
                        match->ownName)) {
                    value.kind = CalleeValueKind::Function;
                    return value;
                }
            } else if (match->entity.has_value()) {
                if (collectFromEntity(*match->entity)) {
                    return value;
                }
            }
        }
    }
    if (!entity.has_value()) {
        if (isOperatorName(written) || module_->hasImportedRef(written)) {
            entity = importedEntity(written);
        } else if (module_->hasImportedRef(written, ImportLayer::Ambient)) {
            entity = importedEntity(written, ImportLayer::Ambient);
        }
    }
    if (!entity.has_value()) {
        return value;
    }
    collectFromEntity(*entity);
    return value;
}

bool Builder::argumentMayWriteBack(
    const GCT::Node *call, size_t index,
    const std::vector<std::unordered_map<std::string, const GCT::Node *>> &scopes) {
    // A `var` parameter is two-way: the callee reads the argument and writes into it, so the
    // argument cannot be a value. Which position that is, the callee's function type says -- the
    // `var` marks its parameters carry -- so the answer is read off the value the callee name
    // stands for and never off the spelling of the name.
    if (call == nullptr || index == 0) {
        return false; // the callee itself is named, not handed
    }
    if (call->type() != GCT::NodeKind::LINK && call->type() != GCT::NodeKind::WITH) {
        return false;
    }
    const bool byWith       = call->type() == GCT::NodeKind::WITH;
    const GCT::Node *callee = call->at(0);
    if (callee == nullptr) {
        return true; // nothing to name the callee by: answered as one that may write
    }
    if (callee->type() == GCT::NodeKind::TAPP && callee->size() > 0) {
        callee = callee->at(0); // `f::<T>(x)`: the function is still the first child
    }
    if (callee->type() == GCT::NodeKind::WITH && callee->size() > 0) {
        callee = callee->at(0); // `f<w>(x)`: the callee is under the `with` bindings
    }
    if (callee == nullptr || callee->type() != GCT::NodeKind::DREF) {
        return true; // a lambda written where the callee stands: its parameters are not read here
    }
    for (size_t i = scopes.size(); i-- > 0;) {
        if (scopes[i].contains(callee->name())) {
            return true; // a name this body binds: a function value whose parameters are unknown
        }
    }
    const CalleeValue value = calleeValueOf(callee);
    if (value.kind == CalleeValueKind::Unknown) {
        // Nothing of this program is named so in a way this scan can see, and this scan cannot say
        // what the callee reads and writes: answered as one that may write, because a write-back
        // lost to a value is a wrong program while a cell costs one unit.
        return true;
    }
    if (value.kind == CalleeValueKind::Operator) {
        return false;
    }
    const size_t at = index - 1;
    for (const FunctionType *signature : value.signatures) {
        if (signature == nullptr) {
            continue;
        }
        const size_t count = byWith ? signature->withTypesCount() : signature->normTypesCount();
        if (at < count && (byWith ? signature->withIsVarAt(at) : signature->normIsVarAt(at))) {
            return true;
        }
    }
    return false;
}

bool Builder::nameIsSsa(const std::string &name) const {
    return ssa_.find(nodeScope_, name) != nullptr;
}

node_handle_t Builder::unassignedValueOf(const std::string &name) {
    const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
    GUARD(
        entry != nullptr && entry->type != nullptr,
        "A `var` declared with only its type is read before it is written: " + name);
    const auto ref = currGraph_->edit().materializeStaticValue(slot_t{}, entry->type);
    return currGraph_->view().ref(ref);
}

void Builder::bindVarParameter(node_handle_t port, Type *type) {
    // The name is declared where the port is bound: a write of it from here on is a rebinding of
    // the name, and what the function hands back is the value the name has when it ends.
    ssa_.declare(nodeScope_, currGraph_->nodePortName(port), nullptr, type);
}

node_handle_t Builder::packVarResults(
    const compile_graph_ptr_t &graph, node_handle_t value, const GCT::node_ptr_t &origin) {
    FunctionType *funcType = graph != nullptr ? graph->funcType() : nullptr;
    if (funcType == nullptr) {
        return value;
    }
    if (funcType->varParamCount() == 0) {
        return value;
    }
    // The final value of each `var` parameter, `with` parameters first: the value the name has now.
    std::vector<node_handle_t> finals;
    const auto collect = [&](const auto &ports, const bool with) {
        const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
        for (size_t i = 0; i < ports.size() && i < count; ++i) {
            if (!(with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i))) {
                continue;
            }
            const node_handle_t port    = graph->view().ref(ports[i]);
            const SsaEnv::Entry *entry  = ssa_.find(nodeScope_, graph->nodePortName(port));
            const node_handle_t current = entry != nullptr ? ssa_.valueOf(entry) : nullptr;
            finals.push_back(current != nullptr ? current : port);
        }
    };
    collect(graph->view().withPorts(), true);
    collect(graph->view().normPorts(), false);
    GUARD(finals.size() == funcType->varParamCount(), "Every `var` parameter has a port.");
    // Whether the result is part of the pack: the signature says when it states one, and the value
    // does when the function leaves its result type to be inferred.
    const bool hasValue = funcType->hasExitType()
                              ? !isVoidGraphExitType(funcType->exitType()) && value != nullptr
                              : value != nullptr && !isVoidGraphExitType(nodeTypeOf(value));
    if (!funcType->hasExitType()) {
        // The result is inferred from the first value the function returns: it is the declared
        // result, and what the graph returns is derived from it and the `var` parameters.
        graph->setExitType(hasValue ? nodeTypeOf(value) : Type::Void());
        funcType = graph->funcType();
    }
    std::vector<node_handle_t> members;
    if (hasValue) {
        members.push_back(value);
    }
    members.insert(members.end(), finals.begin(), finals.end());
    // The one definition of what such a graph returns, member by member.
    Type *packType = funcType->loweredExitType();
    GUARD(
        packType->code() == TypeCode::Tuple &&
            static_cast<TupleType *>(packType)->size() == members.size(),
        "The pack has a member for the result and for each var parameter.");
    if (const node_handle_t whole = wholeOfParts(packType, members); whole != nullptr) {
        return whole;
    }
    return fillStaticValues(packType, members, origin, "gir.var.result");
}

node_handle_t Builder::wholeOfParts(Type *type, const std::vector<node_handle_t> &members) {
    if (type == nullptr || type->code() != TypeCode::Tuple || members.empty() ||
        static_cast<TupleType *>(type)->size() != members.size()) {
        return nullptr;
    }
    node_handle_t source = nullptr;
    for (size_t i = 0; i < members.size(); ++i) {
        const node_handle_t member = members[i];
        if (member == nullptr || normInputsOf(member).empty()) {
            return nullptr;
        }
        const node_handle_t from = nodeDraftOf(member)->ref(normInputsOf(member).front());
        if (from == nullptr || (source != nullptr && from != source)) {
            return nullptr;
        }
        source                 = from;
        const Type *sourceType = nodeTypeOf(source);
        if (sourceType == nullptr || !sourceType->equals(type)) {
            return nullptr;
        }
        const auto part = accessedPartOf(member, sourceType);
        if (!part.has_value() || *part != i) {
            return nullptr;
        }
    }
    return source;
}

} // namespace camel::compile::gir
