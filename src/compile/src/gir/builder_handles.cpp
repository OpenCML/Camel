// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a block's handles may do (docs/design/graph-editing 3 and 4).
 *
 * A handle -- a `Graph`, a `Node`, a `Region`, a `TypeRef`, an `Op`, a `Tag`, a `Draft<F>` -- comes
 * from the head of a `view` or an `edit` block and from nowhere else, and it is good for as long as
 * that block runs. Three things follow, and each is a report at the place that breaks it:
 *
 *   - a handle is not the value of a view block (`HandleLeavesBlock`): the block's value is a plain
 *     value, a number or a text or a list of them; an edit block's value is the function it made.
 *     A closure that captured a handle and is the value of the block leaves with it, and is refused
 *     the same way;
 *   - a handle is not held where no block is running (`HandleOutsideBlock`): a function that
 *     neither is a block's body nor names a handle type in its signature is not a graph operator,
 *     so no value of a handle type can be made in it -- a box, a list or a local that would keep
 *     the handle for after the block ended;
 *   - an operator that changes a graph is written in an edit block (`EditNeedsEditBlock`): the
 *     handles of a view block read a graph that is not being edited.
 *
 * The scope each body is written in is recorded when the body is built (`HandleScope`), a lambda
 * taking the scope it stands in. The tag is the compiler's alone: it is a fact of the build and
 * nothing of it reaches a graph or a type, so no pass, back end or exporter sees it.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/ops/operator_record.h"

#include <string>

using namespace std;
using namespace camel::core::type;

namespace camel::compile::gir {

bool Builder::mentionsGraphHandle(const Type *type, int depth) {
    if (type == nullptr || depth > 16) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (mentionsGraphHandle(tuple->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (mentionsGraphHandle(record->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array:
        return mentionsGraphHandle(static_cast<const ArrayType *>(type)->elemType(), depth + 1);
    case TypeCode::Stream:
        return mentionsGraphHandle(static_cast<const StreamType *>(type)->elemType(), depth + 1);
    case TypeCode::Function:
        return signatureMentionsGraphHandle(static_cast<const FunctionType *>(type));
    default:
        break;
    }
    if (const auto *box = RefType::as(const_cast<Type *>(type)); box != nullptr) {
        return mentionsGraphHandle(box->contentType(), depth + 1);
    }
    if (const auto *enumType = asEnumType(type); enumType != nullptr) {
        for (size_t tag = 0; tag < enumType->variantCount(); ++tag) {
            for (Type *field : enumType->variant(tag).fieldTypes) {
                if (mentionsGraphHandle(field, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    }
    if (isOtherType(type->code())) {
        const auto *other = static_cast<const OtherType *>(type);
        // The handle types of the `graph` module are its types with a value or a function as a
        // type argument at most; they are named by the module they are written in.
        if (other->mangle().rfind("graph.", 0) == 0) {
            return true;
        }
        for (Type *argument : other->paramsSpan()) {
            if (mentionsGraphHandle(argument, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

bool Builder::signatureMentionsGraphHandle(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount() + function->normTypesCount(); ++i) {
        const Type *parameter = i < function->withTypesCount()
                                    ? function->withTypeAt(i)
                                    : function->normTypeAt(i - function->withTypesCount());
        if (mentionsGraphHandle(parameter, 1)) {
            return true;
        }
    }
    return function->hasExitType() && mentionsGraphHandle(function->exitType(), 1);
}

namespace {

/// The operators that change a graph: those whose record declares a write of the draft resource.
/// A view block's handles are refused where one of them is written
/// (`docs/design/graph-editing/README.cn.md` 3); the question is asked of the operator's
/// declaration, so an operator that changes a graph is one because its record says what it writes,
/// not because its name is on a list here.
bool changesAGraph(camel::core::OperId id) {
    const camel::ops::Record *record = camel::core::OperatorTable::instance().recordOf(id);
    if (record == nullptr) {
        return false;
    }
    const camel::core::sem::Resource draft{
        camel::core::sem::ResourceClass::Handle,
        camel::core::sem::kGraphDraftResourceName};
    return record->declaresWrite(&draft);
}

} // namespace

void Builder::checkHandleScopes() {
    const camel::core::ConstructedOperators &constructed = camel::core::constructedOperators();
    const auto report = [&](SemanticDiag which, node_handle_t node, const string &what) {
        DiagnosticBuilder builder = diags_->of(which);
        if (node != nullptr) {
            if (const auto origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
                origin != camel::source::kInvalidOriginId) {
                builder.atOrigin(origin);
            }
        }
        builder.commit(what);
    };
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (isDeclarationCheckGraph(graph)) {
            continue;
        }
        DraftGraphBuilder *body = graph.get();
        if (body->funcType() == nullptr) {
            continue; // the body did not build (an error was reported)
        }
        const auto found = handleScopes_.find(body);
        if (found == handleScopes_.end()) {
            continue;
        }
        const HandleScope scope = found->second;
        const auto &draft       = body->transaction().graph();
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const node_handle_t node = draft.ref(id);
            if (scope == HandleScope::Plain) {
                // The root a view block's body takes is asked of `graph_of` where the block is
                // written: the one handle the front end makes outside the block's own body, and
                // it goes straight into the call of that body.
                if (nodeKindOf(node) == runtime::GCNodeKind::Oper) {
                    if (const oper_idx_ptr_t *op = body->operTarget(node);
                        op != nullptr && (*op)->oper() == constructed.graphOf) {
                        continue;
                    }
                }
                // A call of a block's body has the block's value as its type, which is no handle
                // (the view case below reports it where the body is); what is left of a handle
                // type here is a value that is held where no block runs.
                // A function value is not a handle: the closure of a block takes its root as a
                // parameter, and what a closure captured is not in its type. A tagged function
                // (`F?`, `F!`) is a function value too: the tag is about a missing or failed
                // result, not about a handle the value holds.
                // A null holds no handle, whatever its parameter's type mentions: the default
                // value of a nullable parameter (`at: Match<rules>[]? = null`) is typed by that
                // parameter, but the value handed on is a null and not a handle held outside a
                // block. The nodes of a real match value are held in the block that made them.
                if (const data_ptr_t constant = constantOfNode(node);
                    constant != nullptr && constant->isNull()) {
                    continue;
                }
                Type *type = valueTypeOf(nodeTypeOf(node));
                while (TupleType *tagged = asTagged(type)) {
                    type = tagged->payloadType();
                }
                if (type != nullptr && type->code() != TypeCode::Function &&
                    mentionsGraphHandle(type)) {
                    report(
                        SemanticDiag::HandleOutsideBlock,
                        node,
                        type->toString());
                    break;
                }
            }
            if (scope == HandleScope::View && nodeKindOf(node) == runtime::GCNodeKind::Oper) {
                if (const oper_idx_ptr_t *op = body->operTarget(node);
                    op != nullptr && changesAGraph((*op)->oper())) {
                    report(SemanticDiag::EditNeedsEditBlock, node, (*op)->uri());
                }
            }
        }
        if (scope == HandleScope::View) {
            // What a view block hands on is the value of its body: no handle, and no closure that
            // took one with it.
            const FunctionType *type = body->funcType();
            if (type->hasExitType() && mentionsGraphHandle(type->exitType())) {
                node_handle_t at = nullptr;
                for (draft_node_ref_t id = 0; id < draft.nodeSlotCount() && at == nullptr; ++id) {
                    if (draft.alive(id) && nodeKindOf(draft.ref(id)) != runtime::GCNodeKind::Port) {
                        at = draft.ref(id);
                    }
                }
                report(SemanticDiag::HandleLeavesBlock, at, type->exitType()->toString());
            }
        }
    }
}

} // namespace camel::compile::gir
