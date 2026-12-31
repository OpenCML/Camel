// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operators the compiler writes for a name (internalOperatorGroup, internalOperatorDref,
 * variableOperator), a `var` declaration (visitVariNode) and the second name a `let` gives a value
 * (secondNameOf, secondNameOfCarriedName).
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/context/context_fwd.h"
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
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {
node_handle_t Builder::visitVariNode(const GCT::node_ptr_t &gct) {
    ENTER("VARI");
    bool old           = varied_;
    bool oldDeclares   = declaresVariable_;
    varied_            = true;
    declaresVariable_  = true;
    node_handle_t node = valueNodeOf(visit(gct->at(0)));
    varied_            = old;
    declaresVariable_  = oldDeclares;
    LEAVE("VARI");
    return node;
}

oper_group_ptr_t Builder::internalOperatorGroup(camel::core::OperId oper) {
    const auto &table  = camel::core::OperatorTable::instance();
    const auto builtin = context_->importModule("")->nativeOperatorGroup(oper);
    if (builtin != nullptr) {
        return builtin;
    }
    // An operator that belongs to a module, not to the built-in one. The compiler emits a few of
    // these now (an edit block commits through `graph:commit`), and their group is registered by
    // the module that declares them, not by the built-in module: the registration records every
    // group under the id of each of its rules (`Module::exportEntity`), so the module's own table
    // answers for this id. The URI names that module -- the part before the colon is the name
    // the module is loaded under -- and the context already holds it, so the group is asked of
    // the module of that name the context loaded that declares this operator, and of nowhere
    // else: not a search across modules, not a table kept beside this one.
    const std::string_view uri = table.uri(oper);
    if (const auto colon = uri.find(':'); colon != std::string_view::npos) {
        const std::string moduleName(uri.substr(0, colon));
        // Importing the name would resolve it as an import of the entry program, and a file of
        // that name beside the entry program would answer in place of the module the operator's
        // declaration was read from: the holder is the loaded module of the name, not whatever
        // an import of the name finds first.
        std::vector<module_ptr_t> holders;
        for (const auto &held : context_->importedModules()) {
            if (held != nullptr && held->name() == moduleName) {
                holders.push_back(held);
            }
        }
        if (holders.empty()) {
            if (const auto imported = context_->importModule(moduleName); imported != nullptr) {
                holders.push_back(imported);
            }
        }
        for (const auto &holder : holders) {
            if (const auto owned = holder->nativeOperatorGroup(oper); owned != nullptr) {
                return owned;
            }
        }
        // A pass is built as a program of its own, and the modules it imports may not have
        // been declared in that program yet, while a program that imports the module has
        // them. The group still comes from the module's own declaration (`graph.cml` is the
        // one spelling of `graph_of`), so ask the module to declare its entities here rather
        // than keep a second table of compiler-emitted operators.
        for (const auto &holder : holders) {
            holder->declareEntities();
            if (const auto owned = holder->nativeOperatorGroup(oper); owned != nullptr) {
                return owned;
            }
        }
        // A record may leave the declaration of an operator to the unit's text: the module's
        // group for it is made when the row that names it is read. A DREF names only the
        // operator's id, so no lookup of the name reaches that row; read it here, in the
        // context's program, which holds the unit's pending rows.
        const std::string_view rest = uri.substr(colon + 1);
        const std::size_t nsAt      = rest.rfind("::");
        const std::string name(rest.substr(nsAt == std::string_view::npos ? 0 : nsAt + 2));
        Builder &session = Builder::of(context_);
        for (const auto &holder : holders) {
            session.ensurePending(*holder, name);
            if (const auto owned = holder->nativeOperatorGroup(oper); owned != nullptr) {
                return owned;
            }
        }
    }
    // Nobody registered it: the same reading, from the same place as before.
    GUARD(
        builtin != nullptr,
        "The built-in module did not register the operator the compiler emits, and no module "
        "declares it: " +
            std::string(uri));
    return builtin;
}

GCT::node_ptr_t Builder::internalOperatorDref(camel::core::OperId oper) {
    // The id is the reference; the entity name is only the node's label (a GCT dump, a
    // diagnostic), as it was when the DREF was made by name.
    return tree_->makeDRef(oper, internalOperatorGroup(oper)->name());
}

node_handle_t Builder::variableOperator(camel::core::OperId oper, node_handle_t input) {
    const auto group = internalOperatorGroup(oper);
    const std::vector<StaticArg> statics(1);
    const auto op = group->resolve({}, {nodeTypeOf(input)}, statics);
    if (!op.has_value()) {
        // ASSERT is an empty statement under NDEBUG, so the line below dereferenced an empty
        // optional and this was a segfault. The reading says which operand and what
        // node it is: an operator here needs a version that carries a value, and `void` is not
        // one.
        throw std::runtime_error(
            std::format(
                "an operator got an operand with no value type: it needs a version "
                "that carries a value, and the node it was given is a node of kind {} with none",
                static_cast<int>(nodeKindOf(input))));
    }
    node_handle_t node = currGraph_->addOperNode(*op, 0);
    stampPermissions(node);
    linkNodes(LinkType::Norm, input, node);
    return node;
}

node_handle_t Builder::secondNameOf(node_handle_t value) {
    // A name bound to a value: a `let` (and a `var`) binds a name that has to be a read of its own
    // -- a node of the value at this statement, not the state it was read from (design
    // principles 3.5). Otherwise every use of the name would take the state where the use stood,
    // and `let kept = xs` followed by `xs[i] = i
    // + 1` would read the write (`Builder::valueOf`, the round's value at the place of the read).
    Type *type = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (type == nullptr) {
        return value;
    }
    if (type->code() == TypeCode::Array) {
        // An array carries storage a write further down the round reaches in place, and the name
        // leaves with its own storage instead (`:struct/copy_arr`, the operator the loop rewrite
        // gives a carried array): the same copy a write takes once a second name holds the array
        // and `Array::writableInPlace` answers no, made here so the name is a storage of its own
        // from the start.
        return variableOperator(camel::core::oper::CopyArray, value);
    }
    // Every other value has no storage a write could reach, so the value itself is what the name
    // holds, and the keeper gives the value a place of its own to be read from: the GATE of
    // docs/design/graph-model/model.cn.md 5.3 and operator_table.h#kWellKnownCount, a region of one
    // data port reading the value, passed through. No sync predecessor: what the name needs is a
    // place for the value, not an order for it. It carries no count, as a value with no storage
    // needs none.
    node_handle_t keeper = currGraph_->addGateNode(nodeTypeOf(value));
    linkNodes(LinkType::Norm, value, keeper);
    return keeper;
}

node_handle_t
Builder::secondNameOfCarriedName(const GCT::node_ptr_t &initializer, node_handle_t value) {
    // A `var x = <the state>` is a name of the state, so the read itself is where the count has to
    // be made.
    if (initializer == nullptr || initializer->type() != GCT::NodeKind::DREF ||
        initializer->size() != 0) {
        return value;
    }
    // A carried state reaches the body as a name the body's scope declares as the port itself
    // (`SsaEnv::declarePort`).
    const bool carried = ssa_.portOf(nodeScope_, initializer->name()) != nullptr;
    if (!carried) {
        return value;
    }
    return secondNameOf(value);
}

} // namespace camel::compile::gir
