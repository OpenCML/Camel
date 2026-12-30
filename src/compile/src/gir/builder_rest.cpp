// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Rest parameters (design principles 7.5, step 6). A function with a rest parameter has no
 * runtime arity, so it is not given a graph and is not a value: each direct call expands its
 * body into the caller's graph (inlineRestCall). The fixed parameters are bound to the nodes of
 * the arguments, and the rest parameter is bound to the nodes the call leaves over, whether
 * written out or expanded from `..e`. The expansion is straight-line code in the caller: no
 * call node and no runtime tuple for `..ts`. One call's expansion is one instance of the
 * declaration: the type-checking stage checks a copy of its body under the key the call's
 * argument types make (`TypeChecker::Impl::requestRestAtUse`), and the builder builds that copy
 * and reads its records (`Builder::inlineRestCall`).
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/context/context.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"
#include "camel/utils/str.h"
#include "src/compile/src/typecheck/generic_function_value.h"
#include "src/compile/src/typecheck/instantiation.h"

#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"

#include <algorithm>
#include <format>
#include <unordered_set>

#define DEBUG_LEVEL -1

namespace camel::compile::gir {

using namespace camel::core::data;
using namespace camel::core::error;
using namespace camel::core::type;

namespace {
/// Whether the type still holds an expansion (`..E`, design principles 7.6) that nothing bound.
/// An expansion a call bound is expanded away (substituteTypeVars), so a node still here has no
/// members to write: the result type was written over a pack the call gave nothing.
bool holdsPackExpansion(Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (TypeCallType::isExpand(type)) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return holdsPackExpansion(static_cast<ArrayType *>(type)->elemType());
    case TypeCode::Tuple:
        for (Type *member : static_cast<TupleType *>(type)->types()) {
            if (holdsPackExpansion(member)) {
                return true;
            }
        }
        return false;
    default:
        break;
    }
    if (type->isOtherType()) {
        for (Type *param : static_cast<OtherType *>(type)->paramsSpan()) {
            if (holdsPackExpansion(param)) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

const Builder::RestBinding *Builder::restBindingNamed(const std::string &name) const {
    // A local of the same name shadows the rest parameter, exactly as a parameter does.
    if (nodeScope_->has(name, false)) {
        return nullptr;
    }
    for (auto it = restBindings_.rbegin(); it != restBindings_.rend(); ++it) {
        if (it->name != name) {
            continue;
        }
        // The binding is a tuple of nodes of the graph the call expanded into, and an expanded body
        // is built there. A function built while the binding is still in force -- the lambda of
        // `func outer(...xs) { return () => xs[0] }` -- is a graph of its own, so its body cannot
        // name those nodes: answering the tuple made the encoder reach a node of another graph with
        // no header of its own, and the compiler aborted (`graph_encode.cpp`, "Live compile draft
        // node cannot have a null header"). From inside that function the pack is not a value any
        // scope holds, which is what the answer says now -- the same `Unresolved reference` a lambda
        // gets when it names a pack no enclosing function binds.
        if (it->owner != currGraph_.get()) {
            return nullptr;
        }
        return &*it;
    }
    return nullptr;
}

std::vector<node_handle_t> Builder::expandRestArgument(
    const GCT::node_ptr_t &operand, const std::string &written, const GCT::node_ptr_t &call) {
    // A build-time tuple (the rest parameter being forwarded, or a tuple comprehension) gives
    // its elements directly: no FILL is built for it.
    const std::any operandRes = visit(operand);
    if (operandRes.type() == typeid(StaticTuple)) {
        return any_cast<const StaticTuple &>(operandRes).elements;
    }
    const node_handle_t value = valueNodeOf(operandRes);
    if (value == nullptr) {
        diags_->of(SemanticDiag::RestArgumentNotTuple)
            .atOrigin(operand->origin() != 0 ? operand->origin() : call->origin())
            .commit(written);
        throw BuildAbortException();
    }
    Type *type = valueTypeOf(nodeTypeOf(value));
    // A tuple comprehension is packed into a construction whose values are all of its elements. A
    // tuple literal has already been expanded at GCT, so a construction here has no constant
    // components, and a component the template supplied is not one of the spread's arguments.
    if (type->code() == TypeCode::Tuple) {
        const auto kind = constructionKindOf(value, type);
        if (kind.has_value() && *kind == runtime::GCFillKind::Tuple) {
            const auto components = constructionValuesOf(value);
            if (components.size() == tt::as_ptr<TupleType>(type)->size()) {
                std::vector<node_handle_t> values;
                values.reserve(components.size());
                bool inOrder = true;
                for (const auto &[component, componentValue] : components) {
                    if (component != values.size()) {
                        inOrder = false;
                        break;
                    }
                    values.push_back(componentValue);
                }
                if (inOrder) {
                    return values;
                }
            }
        }
    }
    diags_->of(SemanticDiag::RestArgumentNotTuple)
        .atOrigin(operand->origin() != 0 ? operand->origin() : call->origin())
        .commit(written);
    throw BuildAbortException();
}

node_handle_t Builder::visitArrayLiteralWithSpreads(const GCT::node_ptr_t &gct) {
    // `[0, ...xs, 9]` (docs/design-principles-log.cn.md): the spread stands for its operand's
    // elements where it is written, so the literal is not one construction with computed slots --
    // it is the items it wrote, in order, with each spread's elements where it stands. When the
    // spreads are arrays, every item is a value the literals around the spreads make and the
    // spreads themselves are arrays already, so the whole is `concat` over those pieces, left to
    // right. When a spread is not an array, the pieces cannot be joined: the value written before
    // a spread is an array that must be placed in front of a stream, which is the operator the
    // graph does not have yet, so the shape is reported by name instead of being built.
    const data_ptr_t &data = gct->data();
    const auto *spreads    = GCT::Tree::of(gct)->spreadItemsOf(data);
    auto arrayData         = tt::as_shared<ArrayData>(data);
    auto composedData      = tt::as_shared<CompositeData>(data);
    const auto holes       = composedData->holes();
    const auto refs        = composedData->refs();

    std::unordered_map<size_t, size_t> spreadAt;
    for (size_t i = 0; i < spreads->size(); ++i) {
        spreadAt[(*spreads)[i].index] = i;
    }
    std::unordered_map<size_t, std::string> refOfSlot;
    for (size_t h = 0; h < holes.size() && h < refs.size(); ++h) {
        refOfSlot[holes[h]] = std::string(refs[h]);
    }
    // A literal with a spread writes the expressions of its items in the segments they belong
    // to: an item is evaluated when its piece runs, not before the literal. These are the
    // expressions the data layer left for the graph builder instead of hoisting them.
    std::unordered_map<size_t, GCT::node_ptr_t> deferredAt;
    if (const auto *deferredItems = GCT::Tree::of(gct)->deferredItemsOf(data)) {
        for (const auto &item : *deferredItems) {
            deferredAt[item.index] = item.expr;
        }
    }

    // The expressions the items write belong to the join's segments, not to the block the literal
    // stands in: each segment is a region the join runs later. The block's chain therefore does not
    // move through them. Start their chain empty and give the block back the place it had before
    // the literal, so neither a call of a segment waits on the block's last statement nor the next
    // statement of the block waits on a segment. A wait that the items make on one another is
    // handled where the segments are made (a wait across two of them is the join's own order).
    const node_handle_t outerLastSynced = lastSyncedNode_;
    struct RestoreSyncedChain {
        Builder *self;
        node_handle_t last;
        ~RestoreSyncedChain() { self->lastSyncedNode_ = last; }
    } restoreSyncedChain{this, outerLastSynced};
    lastSyncedNode_ = {};

    const size_t itemCount = arrayData->raw().size();
    // What each item is: the value it stands for, and the type of that value. A spread's type is
    // the array type of its operand, because the item stands for that whole sequence.
    std::vector<node_handle_t> values(itemCount, nullptr);
    std::vector<Type *> types(itemCount, nullptr);
    std::vector<GCT::node_ptr_t> spreadOperands(itemCount, nullptr);
    // The nodes each item's expression made, so a join segment can take them as its piece. An
    // item that reads only values the graph had already made leaves this empty.
    std::vector<std::pair<uint32_t, uint32_t>> itemSpans(itemCount, {0, 0});
    for (size_t i = 0; i < itemCount; ++i) {
        const uint32_t firstNode = currGraph_->transaction().graph().nodeSlotCount();
        const auto spreadIt = spreadAt.find(i);
        if (spreadIt != spreadAt.end()) {
            const GCT::node_ptr_t &operand = (*spreads)[spreadIt->second].operand;
            spreadOperands[i]              = operand;
            values[i]                      = valueNodeOf(visit(operand));
            types[i] = values[i] != nullptr ? valueTypeOf(nodeTypeOf(values[i])) : nullptr;
            itemSpans[i] = {firstNode, currGraph_->transaction().graph().nodeSlotCount()};
            continue;
        }
        const auto deferredIt = deferredAt.find(i);
        if (deferredIt != deferredAt.end()) {
            values[i] = valueNodeOf(visit(deferredIt->second));
        } else if (const auto refIt = refOfSlot.find(i); refIt != refOfSlot.end()) {
            values[i] = elementNodeOf(refIt->second, gct);
        } else {
            const data_ptr_t &constant = arrayData->raw()[i];
            values[i] = constant != nullptr ? currGraph_->addStaticDataNode(constant) : nullptr;
        }
        types[i] = values[i] != nullptr ? valueTypeOf(nodeTypeOf(values[i])) : nullptr;
        itemSpans[i] = {firstNode, currGraph_->transaction().graph().nodeSlotCount()};
    }

    // The element type of the whole: what the position states; else the one type the items written
    // out and the elements of every array spread join to. A spread's elements stand in the same
    // array the written items do, so both sides go into that join together: a spread that gives the
    // element type does not leave the written items out of it, and a written item of another type
    // is not taken to be the whole.
    Type *elemType = nullptr;
    if (Type *position = expectedValueType_;
        position != nullptr && !containsTypeVar(position) &&
        (position->code() == TypeCode::Array || position->code() == TypeCode::Stream)) {
        if (position->code() == TypeCode::Array) {
            if (const auto *arrayType = tt::as_ptr<ArrayType>(position);
                arrayType != nullptr && arrayType->elemType() != nullptr) {
                elemType = arrayType->elemType();
            }
        } else if (
            const auto *streamType = tt::as_ptr<StreamType>(position);
            streamType != nullptr && streamType->elemType() != nullptr) {
            elemType = streamType->elemType();
        }
    }
    const auto joinType = [&elemType](Type *type) {
        if (type == nullptr) {
            return;
        }
        elemType = elemType == nullptr ? type : joinTypes(elemType, type);
    };
    Type *rangeType             = rangeValueType();
    const auto rangeElementType = [&]() -> Type * {
        Type *array = rangeArrayType();
        return array != nullptr ? asArrayType(array)->firstDimensionElement() : Type::Int64();
    };
    for (size_t i = 0; i < itemCount; ++i) {
        if (!spreadAt.contains(i)) {
            joinType(types[i]);
            continue;
        }
        if (types[i] != nullptr && types[i]->code() == TypeCode::Array) {
            joinType(tt::as_ptr<ArrayType>(types[i])->elemType());
        } else if (types[i] != nullptr && types[i]->code() == TypeCode::Stream) {
            joinType(tt::as_ptr<StreamType>(types[i])->elemType());
        } else if (types[i] != nullptr && types[i]->code() == TypeCode::String) {
            joinType(Type::String());
        } else if (types[i] != nullptr && rangeType != nullptr && types[i]->equals(rangeType)) {
            joinType(rangeElementType());
        }
    }

    // Whether a range operand leaves its stop out: the language writes `a..` (and `..`) as a range
    // whose stop is the missing `int?` field. Such a range has no count to materialize, so a
    // spread of it delivers a stream. A range whose stop is written (`a..b`, `..b`, `range(a, b,
    // s)`) is finite and delivers an array, whether or not its start is left out.
    const auto rangeStopsOpen = [](const GCT::node_ptr_t &expr) {
        if (!Builder::isOpenIntervalExpr(expr) || expr->size() != 3) {
            return false;
        }
        const GCT::node_ptr_t &right = expr->at(2);
        return right != nullptr && right->type() == GCT::NodeKind::DATA &&
               right->data() != nullptr && right->data()->type()->code() == TypeCode::Void;
    };

    // Whether any spread is a stream: the literal is then a stream itself, its items and spread
    // elements arriving in the written order, and the graph builds it as a JOIN over its pieces
    // (docs/design/structures/join.cn.md). A range with its stop left out is a stream for
    // this purpose; a spread of a value that is not a sequence is refused by name.
    bool hasStreamSpread = false;
    for (size_t i = 0; i < itemCount; ++i) {
        if (!spreadAt.contains(i) || types[i] == nullptr) {
            continue;
        }
        if (types[i]->code() == TypeCode::Stream ||
            (rangeType != nullptr && types[i]->equals(rangeType) &&
             rangeStopsOpen(spreadOperands[i]))) {
            hasStreamSpread = true;
        }
    }

    // A spread whose value is neither an array, a stream, a string nor a range: the shape is
    // allowed, but the operand is not a sequence this build can spread, so the shape is reported
    // by name instead of being built.
    const auto spreadOriginOf = [&](size_t item) {
        const GCT::node_ptr_t &operand = spreadOperands[item];
        return operand != nullptr && operand->origin() != 0 ? operand->origin() : gct->origin();
    };
    const auto refuseSpread = [&](size_t item) {
        diags_->of(SemanticDiag::ArrayLiteralSpreadNotSequence)
            .atOrigin(spreadOriginOf(item))
            .commit(types[item] != nullptr ? types[item]->toString() : std::string("this value"));
        throw BuildAbortException();
    };
    const auto refuseSpreadElementType = [&](size_t item) {
        diags_->of(SemanticDiag::ArrayLiteralSpreadElementType)
            .atOrigin(spreadOriginOf(item))
            .commit(types[item] != nullptr ? types[item]->toString() : std::string("this value"));
        throw BuildAbortException();
    };
    GUARD(itemCount > 0, "An array literal with a spread has an item.");
    for (size_t i = 0; i < itemCount; ++i) {
        if (!spreadAt.contains(i)) {
            continue;
        }
        Type *operandType = types[i];
        const bool sequence =
            operandType != nullptr &&
            (operandType->code() == TypeCode::Array || operandType->code() == TypeCode::Stream ||
             operandType->code() == TypeCode::String ||
             (rangeType != nullptr && operandType->equals(rangeType)));
        if (!sequence) {
            refuseSpread(i);
        }
    }
    // No element type at all: the items written out and the spreads' elements join to no one type,
    // so there is no array the literal could be and no operator turns one side into the other.
    if (elemType == nullptr) {
        for (size_t i = 0; i < itemCount; ++i) {
            if (spreadAt.contains(i)) {
                refuseSpreadElementType(i);
            }
        }
    }
    Type *arrayType = ArrayType::create(elemType);

    // A string and a range are not their elements yet: the pieces below are arrays and streams, so
    // each is read as the sequence it contributes, here, in the literal's own region. A string's
    // elements are the array its `__iter__` operator answers; a range's are the array `to_array`
    // materializes when its stop is written, or the stream `range_stream` produces when the stop is
    // left out. An operand that cannot be read as a sequence is refused by name.
    for (size_t i = 0; i < itemCount; ++i) {
        if (!spreadAt.contains(i) || types[i] == nullptr) {
            continue;
        }
        Type *operandType   = types[i];
        const bool sequence = operandType->code() == TypeCode::Array ||
                              operandType->code() == TypeCode::Stream ||
                              operandType->code() == TypeCode::String ||
                              (rangeType != nullptr && operandType->equals(rangeType));
        if (!sequence) {
            continue;
        }
        bool pieceIsStream = false;
        node_handle_t piece =
            spreadPieceOf(values[i], operandType, spreadOperands[i], pieceIsStream);
        if (piece == nullptr) {
            refuseSpread(i);
        }
        values[i] = piece;
        types[i]  = valueTypeOf(nodeTypeOf(piece));
        if (pieceIsStream) {
            hasStreamSpread = true;
        }
    }

    // A literal with a stream spread delivers a stream: its pieces are the runs written around the
    // spreads and the spread operands themselves, and the graph's JOIN runs them in order, one
    // segment at a time, as the consumer pulls. An array piece is a sequence the run hands out
    // element by element; a stream piece is consumed in its turn. The literal's value is the
    // stream's type, so the position it stands in sees a stream.
    if (hasStreamSpread) {
        struct JoinPiece {
            node_handle_t node;
            std::vector<std::pair<uint32_t, uint32_t>> spans;
        };
        std::vector<JoinPiece> pieces;
        for (size_t i = 0; i < itemCount;) {
            if (spreadAt.contains(i)) {
                node_handle_t operand = values[i];
                GUARD(operand != nullptr, "A spread in an array literal is a value.");
                Type *operandType = types[i];
                if (operandType != nullptr && operandType->code() == TypeCode::Array) {
                    if (!tt::as_ptr<ArrayType>(operandType)->elemType()->equals(elemType)) {
                        refuseSpreadElementType(i);
                    }
                } else if (operandType != nullptr && operandType->code() == TypeCode::Stream) {
                    if (!tt::as_ptr<StreamType>(operandType)->elemType()->equals(elemType)) {
                        refuseSpreadElementType(i);
                    }
                } else {
                    refuseSpread(i);
                }
                JoinPiece piece;
                piece.node = operand;
                if (itemSpans[i].first < itemSpans[i].second) {
                    piece.spans.push_back(itemSpans[i]);
                }
                pieces.push_back(std::move(piece));
                ++i;
                continue;
            }
            const size_t start = i;
            while (i < itemCount && !spreadAt.contains(i)) {
                ++i;
            }
            const size_t runLength  = i - start;
            const uint32_t runFirst = currGraph_->transaction().graph().nodeSlotCount();
            std::vector<data_ptr_t> entries;
            std::vector<node_handle_t> runValues;
            std::vector<runtime::gc_slot_idx_t> slots;
            entries.reserve(runLength);
            runValues.reserve(runLength);
            for (size_t k = 0; k < runLength; ++k) {
                const size_t item   = start + k;
                node_handle_t value = values[item];
                GUARD(value != nullptr, "The items of an array literal are values.");
                Type *valueType = valueTypeOf(nodeTypeOf(value));
                if (valueType != nullptr && !valueType->equals(elemType)) {
                    value = coerceTo(value, elemType, gct);
                }
                if (value == nullptr) {
                    const auto *written = GCT::Tree::of(gct)->literalElementsOf(data);
                    const bool writtenHere =
                        written != nullptr && item < written->size() &&
                        (*written)[item].origin != camel::source::kInvalidOriginId;
                    diags_->of(SemanticDiag::ElementTypeMismatch)
                        .atOrigin(writtenHere ? (*written)[item].origin : gct->origin())
                        .commit(
                            "array literal",
                            valueType != nullptr ? valueType->toString()
                                                 : std::string("this value"),
                            elemType->toString());
                    throw BuildAbortException();
                }
                entries.push_back(arrayData->raw()[item]);
                runValues.push_back(value);
                slots.push_back(static_cast<runtime::gc_slot_idx_t>(k));
            }
            auto runData           = std::make_shared<ArrayData>(elemType, entries);
            node_handle_t runNode  = currGraph_->addStaticDataNode(runData, arrayType);
            node_handle_t runPiece = fillNodeOf(runNode, arrayType, runValues, slots);
            JoinPiece piece;
            piece.node = runPiece;
            for (size_t item = start; item < i; ++item) {
                if (itemSpans[item].first < itemSpans[item].second) {
                    piece.spans.push_back(itemSpans[item]);
                }
            }
            const uint32_t runLast = currGraph_->transaction().graph().nodeSlotCount();
            if (runFirst < runLast) {
                piece.spans.push_back({runFirst, runLast});
            }
            pieces.push_back(std::move(piece));
        }
        GUARD(!pieces.empty(), "An array literal with a spread has at least one piece.");
        Type *streamType = StreamType::create(
            elemType,
            camel::core::sem::ResourceSignature{},
            TupleType::create());
        node_handle_t joinNode = currGraph_->addRegionJoinNode(streamType);
        registerNodeOrigin(context_, joinNode, gct, "gir.join");
        stampPermissions(joinNode);
        auto &draft                = currGraph_->transaction().edit();
        const uint32_t outerRegion = draft.insertRegion();
        draft.setInsertRegion(outerRegion);
        std::vector<uint32_t> segmentRegions(pieces.size());
        std::vector<std::unordered_set<uint32_t>> segmentNodes(pieces.size());
        for (size_t k = 0; k < pieces.size(); ++k) {
            const uint32_t region = draft.addRegion(
                runtime::GCRegionKind::JoinSegment,
                outerRegion,
                nodeIdOf(joinNode),
                static_cast<uint32_t>(k));
            segmentRegions[k] = region;
            draft.setRegionResult(region, nodeIdOf(pieces[k].node));
            draft.setRegionExit(region, runtime::GCRegionExit::Spread);
            for (const auto &[first, last] : pieces[k].spans) {
                for (uint32_t id = first; id < last; ++id) {
                    if (draft.alive(id)) {
                        segmentNodes[k].insert(id);
                    }
                }
            }
        }
        // The nodes an item's expression made are not all the segment's own: a function value the
        // compiler made once (the `lines` of both calls in `[...lines(a), ...lines(b)]`, say) is
        // read by calls in more than one segment. A node read by a node of another region cannot
        // live in this one -- a segment's nodes are its own, and a sibling cannot read them -- so
        // it stays in the outer region and the segment reads it from there. Remove such nodes
        // until the sets are closed under their users. A wait edge is a read too for the
        // branch-arm rule, but a wait a statement of a *later* segment has on a node of an earlier
        // one is the join's own order (segments run one after the other): that edge is dropped
        // below, and the node can stay where it is.
        const auto inOtherSegment = [&](uint32_t node, size_t k) {
            for (size_t j = 0; j < segmentNodes.size(); ++j) {
                if (j != k && segmentNodes[j].contains(node)) {
                    return true;
                }
            }
            return false;
        };
        const runtime::gc_node_ref_t joinRef = nodeIdOf(joinNode);
        for (bool removed = true; removed;) {
            removed = false;
            for (size_t k = 0; k < pieces.size(); ++k) {
                const uint32_t resultId = static_cast<uint32_t>(nodeIdOf(pieces[k].node));
                for (auto it = segmentNodes[k].begin(); it != segmentNodes[k].end();) {
                    const uint32_t id     = *it;
                    bool external         = false;
                    const auto checkUsers = [&](std::span<const runtime::gc_node_ref_t> users,
                                                bool normal) {
                        for (const runtime::gc_node_ref_t user : users) {
                            if (user == id || !draft.alive(user) ||
                                segmentNodes[k].contains(static_cast<uint32_t>(user))) {
                                continue;
                            }
                            // The JOIN reads its segment's result; that read is how the join
                            // consumes the segment, not a reader outside it that would make the
                            // result a node of the outer region. The segment still has to run the
                            // result itself, or a lazy join would evaluate it before its turn.
                            if (normal && user == joinRef && id == resultId) {
                                continue;
                            }
                            external = true;
                            break;
                        }
                    };
                    checkUsers(draft.normUsersOf(id), true);
                    if (!external) {
                        checkUsers(draft.withUsersOf(id), false);
                    }
                    if (!external) {
                        for (const runtime::gc_node_ref_t user : draft.waitUsersOf(id)) {
                            if (user == id || !draft.alive(user) ||
                                segmentNodes[k].contains(static_cast<uint32_t>(user))) {
                                continue;
                            }
                            // A wait from another segment is the join's order; anything else
                            // (the outer chain, or a node already moved out) is a user the node
                            // cannot follow into the segment.
                            if (!inOtherSegment(static_cast<uint32_t>(user), k)) {
                                external = true;
                                break;
                            }
                        }
                    }
                    if (external) {
                        it      = segmentNodes[k].erase(it);
                        removed = true;
                    } else {
                        ++it;
                    }
                }
            }
        }
        // The segments are run in order by the join's activity, so a wait an earlier segment's node
        // has on a later segment's node is already satisfied by the segment order and is not a
        // wait edge the graph can carry across the two regions. Drop those edges; waits inside one
        // segment, and waits on outer nodes, stay.
        for (size_t k = 0; k < pieces.size(); ++k) {
            const auto dropCrossSegmentWaits = [&](bool orderEdges) {
                for (const uint32_t id : segmentNodes[k]) {
                    std::vector<runtime::gc_node_ref_t> kept;
                    bool changed = false;
                    const auto inputs =
                        orderEdges ? draft.orderInputsOf(id) : draft.syncInputsOf(id);
                    for (const runtime::gc_node_ref_t pred : inputs) {
                        if (draft.alive(pred) && inOtherSegment(static_cast<uint32_t>(pred), k)) {
                            changed = true;
                            continue;
                        }
                        kept.push_back(pred);
                    }
                    if (!changed) {
                        continue;
                    }
                    if (orderEdges) {
                        draft.setOrderInputs(id, kept);
                    } else {
                        draft.setSyncInputs(id, kept);
                    }
                }
            };
            dropCrossSegmentWaits(true);
            dropCrossSegmentWaits(false);
        }
        // A segment's piece can hold a control construct of its own: an item that writes a loop, an
        // each, a branch or another literal's join. The nodes of that construct belong to its own
        // regions and keep them; the region the construct stands in is made a child of this
        // segment, so the segment's range holds the whole construct -- the loop's body is still the
        // loop's body, and it is also inside the segment. Only nodes that stand directly in the
        // region around the literal move into the segment. Moving a loop's body nodes into the
        // segment instead would leave a loop whose body region owns no node, and its round would be
        // empty in the plan.
        const auto topControlInside = [&](uint32_t region, uint32_t segmentRegion) {
            uint32_t top = 0;
            for (uint32_t at = region; at != 0 && at != outerRegion && at != segmentRegion;
                 at          = draft.region(at).parent) {
                if (runtime::isControlRegionKind(draft.region(at).kind)) {
                    top = at;
                }
            }
            return top;
        };
        for (size_t k = 0; k < pieces.size(); ++k) {
            for (const uint32_t id : segmentNodes[k]) {
                const uint32_t top = topControlInside(draft.nodeRegion(id), segmentRegions[k]);
                if (top != 0) {
                    const runtime::gc_node_ref_t owner = draft.region(top).owner;
                    if (owner != runtime::kInvalidNodeRef &&
                        segmentNodes[k].contains(static_cast<uint32_t>(owner))) {
                        draft.setRegionParent(top, segmentRegions[k]);
                        continue;
                    }
                    // A control region whose owner is not this segment's is not the segment's to
                    // take: the node stays where its own construct put it.
                    continue;
                }
                draft.setNodeRegion(id, segmentRegions[k]);
            }
        }
        // A segment's result must be a node of the segment: the activity reads the result slot from
        // the segment's frame, and a node of another region is not run by the segment. The operand
        // of a spread can be a value the program already holds and uses elsewhere (`let s = ...`
        // and two literals that spread `s`): the node of that value stays in the outer region,
        // and the segment gets a copy of its own to hold the value. A copy, not a gate: a gate
        // waits for its region's statements and a segment of one captured value has none, while a
        // copy is a plain value node that runs in the segment. The copy's input is outside the
        // segment, so the plan captures it and puts it back in the segment's frame.
        for (size_t k = 0; k < pieces.size(); ++k) {
            const uint32_t resultId = nodeIdOf(pieces[k].node);
            if (draft.regionWithin(draft.nodeRegion(resultId), segmentRegions[k])) {
                continue;
            }
            Type *pieceType = valueTypeOf(nodeTypeOf(pieces[k].node));
            node_handle_t copy =
                currGraph_->addOperNode(pieceType, camel::core::constructedOperators().copy);
            GUARD(copy != nullptr, "The operator that copies a value is in the graph.");
            stampPermissions(copy);
            linkNodes(LinkType::Norm, pieces[k].node, copy);
            const runtime::gc_node_ref_t copyRef = nodeIdOf(copy);
            draft.setNodeRegion(copyRef, segmentRegions[k]);
            draft.setRegionResult(segmentRegions[k], copyRef);
            segmentNodes[k].insert(static_cast<uint32_t>(copyRef));
        }
        writeRepetitionResultType(joinNode, streamType);
        return joinNode;
    }

    // The pieces of the result, left to right: a run of the items that are not spreads becomes one
    // array of that run, and a spread is its operand. A run of one item written out still has to be
    // an array there (`[0, ...xs]` is `concat` of `[0]` and `xs`), because `concat` takes arrays;
    // the run is built by the fill the literal's other elements are built with, so every element is
    // converted to the element type here and not left as the type it was written with.
    std::vector<node_handle_t> pieces;
    for (size_t i = 0; i < itemCount;) {
        if (spreadAt.contains(i)) {
            node_handle_t operand = values[i];
            if (operand != nullptr && types[i] != nullptr && !types[i]->equals(arrayType)) {
                if (node_handle_t entered = coerceTo(operand, arrayType, gct); entered != nullptr) {
                    operand = entered;
                }
            }
            GUARD(
                operand != nullptr && nodeTypeOf(operand) != nullptr &&
                    valueTypeOf(nodeTypeOf(operand)) != nullptr,
                "A spread in an array literal is a value.");
            // The spread's elements have to be elements of the literal's array: an array of another
            // element type would have to have its elements turned into this one, one at a time, and
            // the graph has no operator that does that.
            if (!arrayType->assignableFrom(valueTypeOf(nodeTypeOf(operand)))) {
                refuseSpreadElementType(i);
            }
            pieces.push_back(operand);
            ++i;
            continue;
        }
        const size_t start = i;
        while (i < itemCount && !spreadAt.contains(i)) {
            ++i;
        }
        const size_t runLength = i - start;
        std::vector<data_ptr_t> entries;
        std::vector<node_handle_t> runValues;
        std::vector<runtime::gc_slot_idx_t> slots;
        entries.reserve(runLength);
        runValues.reserve(runLength);
        for (size_t k = 0; k < runLength; ++k) {
            const size_t item   = start + k;
            node_handle_t value = values[item];
            GUARD(value != nullptr, "The items of an array literal are values.");
            Type *valueType = valueTypeOf(nodeTypeOf(value));
            if (valueType != nullptr && !valueType->equals(elemType)) {
                value = coerceTo(value, elemType, gct);
            }
            // An item of another element type that the literal's array cannot hold: reported at the
            // item, as a written element of the wrong type is in any literal.
            if (value == nullptr) {
                const auto *written    = GCT::Tree::of(gct)->literalElementsOf(data);
                const bool writtenHere = written != nullptr && item < written->size() &&
                                         (*written)[item].origin != camel::source::kInvalidOriginId;
                diags_->of(SemanticDiag::ElementTypeMismatch)
                    .atOrigin(writtenHere ? (*written)[item].origin : gct->origin())
                    .commit(
                        "array literal",
                        valueType != nullptr ? valueType->toString() : std::string("this value"),
                        elemType->toString());
                throw BuildAbortException();
            }
            // The template keeps the slot's original data: a constant for an item written out, the
            // place a computed item kept. Every slot is filled, so neither is read at runtime.
            entries.push_back(arrayData->raw()[item]);
            runValues.push_back(value);
            slots.push_back(static_cast<runtime::gc_slot_idx_t>(k));
        }
        auto runData          = std::make_shared<ArrayData>(elemType, entries);
        node_handle_t runNode = currGraph_->addStaticDataNode(runData, arrayType);
        pieces.push_back(fillNodeOf(runNode, arrayType, runValues, slots));
    }

    // One piece is the value (`[...xs]` is `xs`); more than one are joined left to right, so the
    // items written before a spread stand in front of it and the ones after it behind it.
    GUARD(!pieces.empty(), "An array literal with a spread has at least one piece.");
    node_handle_t result = pieces.front();
    for (size_t i = 1; i < pieces.size(); ++i) {
        GUARD(
            result != nullptr && pieces[i] != nullptr,
            "Every piece of an array literal is a value.");
        node_handle_t concat =
            currGraph_->addOperNode(arrayType, camel::core::constructedOperators().concatArr);
        GUARD(concat != nullptr, "The operator that joins two arrays is in the graph.");
        stampPermissions(concat);
        linkNodes(LinkType::Norm, result, concat);
        linkNodes(LinkType::Norm, pieces[i], concat);
        result = concat;
    }
    return result;
}

node_handle_t Builder::inlineRestCall(
    const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
    std::vector<Argument> &normInputs, const GCT::node_ptr_t &call, Type *expectedResult) {
    FunctionType *signature = tmpl->funcType;
    const size_t withCount  = signature->withTypesCount();
    const size_t declaredNormCount = signature->normTypesCount();
    // The runtime parameters: the `constas` ones are compile-time values and are dropped from
    // the arguments below (design principles 7.4); the rest parameter is always last.
    const size_t normCount  = declaredNormCount - signature->normConstasCount();
    // A pack among the `with` parameters is the pack this expansion binds when the declaration has
    // none among its ordinary parameters (`with <..ws>` on a function with a body). The fixed
    // `with` parameters are the ones before it, and the `with` arguments past them are its own.
    const bool withPack     = signature->hasWithRest();
    const size_t fixedWith  = withPack ? withCount - 1 : withCount;
    GUARD(
        (signature->hasRest() || withPack) && normCount + (withPack ? 0 : 1) > 0 &&
            restBindings_.size() < 64,
        "A rest signature has its rest parameter last.");
    const size_t fixedCount = withPack ? normCount : normCount - 1;
    const std::string restName(
        withPack ? signature->argNameAt(withCount - 1)
                 : signature->argNameAt(withCount + declaredNormCount - 1));
    // The declared ordinary parameter of each runtime argument.
    std::vector<size_t> runtimeIndices;
    runtimeIndices.reserve(declaredNormCount);
    for (size_t i = 0; i < declaredNormCount; ++i) {
        if (!signature->normIsConstasAt(i)) {
            runtimeIndices.push_back(i);
        }
    }

    if (withInputs.size() < fixedWith || (!withPack && withInputs.size() != withCount)) {
        diags_->of(SemanticDiag::ArgumentsMismatch)
            .atOrigin(call->origin())
            .commit(signature->toString(), "the with-arguments given at the call");
        throw BuildAbortException();
    }
    if (signature->withConstasCount() > 0) {
        diags_->of(SemanticDiag::ArgumentsMismatch)
            .atOrigin(call->origin())
            .commit(signature->toString(), "a rest function takes no 'constas' among its with parameters");
        throw BuildAbortException();
    }
    // A rest call is expanded instead of bound, so a `constas` parameter the call leaves out is
    // completed here from the declaration's default: the value is the declaration's constant
    // (design principles 6.4, 7.4), and it is read from the argument at its position like one
    // the call wrote.
    const std::vector<std::optional<ParameterDefaultValue>> *normDefaults = nullptr;
    if (const auto registered = defaults_.find(tmpl.get()); registered != defaults_.end()) {
        normDefaults = &registered->second.norm;
    }
    completeConstasDefaults(signature, normDefaults, normInputs, nullptr);
    ConstasValues constas;
    ExtentValues extents;
    takeConstasValues(signature, withInputs, nullptr, normInputs, nullptr, call, constas, extents);
    if (normInputs.size() < fixedCount) {
        diags_->of(SemanticDiag::RestArgumentsMismatch)
            .atOrigin(call->origin())
            .commit(tmpl->name, normInputs.size(), fixedCount);
        throw BuildAbortException();
    }
    // A rest function of another module is expanded here too: its body is built where it was
    // declared (its names resolve there) but into the caller's graph, exactly like one of this
    // module. A body that names a value of its own module has no node here, and the reference
    // to it is refused where it is built (visitDRefNode), not by refusing the whole call.

    // The fixed arguments bind the type variables and are held to their parameters here, where
    // the expansion replaces the ordinary call.
    type_bindings_t bindings = tmpl->outerBindings;
    // A `with`-argument that names a generic function or a set of overloads is a compile-time
    // callable, not a value: the instance is inlined (design principles 7.5 Q1/Q3), so
    // the name stays a name and every call of the parameter in the body resolves it against
    // that call's argument types, one leaf at a time (`tree_map<twice>`). It has no type of
    // its own to bind the parameter's type variables with.
    std::vector<bool> callableName(withCount, false);
    const auto isCallableName = [&](const Argument &argument) {
        if (genericDrefs_.contains(argument.node)) {
            return true;
        }
        if (argument.node == nullptr || !isDrefNode(argument.node) ||
            boundWithArgs_.contains(argument.node)) {
            return false;
        }
        const auto &target = nodeGraphOf(argument.node)->drefTarget(argument.node);
        if (std::holds_alternative<graph_vec_ptr_t>(target)) {
            auto graphs = asCompileGraphVec(target);
            return graphs && graphs->size() != 1;
        }
        return std::holds_alternative<oper_group_ptr_t>(target);
    };
    // The declaration identity a callable `with` argument names: a generic function's name gives
    // its declaration (the module's identity and the template's qualified name; a group of
    // generic overloads its group's name), an overload group the module the name is written in
    // and the group's name, the shape `typeIdentityText` gives a named type. A group or template
    // the body writes inside itself is that body's declaration: its identity text carries the
    // name's stable place (`callableLocalIdentityText`: the chain of named declarations the call
    // is written in, each with which same-named declaration it is, and which same-named name
    // written in the innermost one this is), so two bodies' groups of one name (`bump` in `top`
    // and `bump` in `first`) key two instances, and the text moves when neither the process nor
    // the source's earlier lines do. One producer for the
    // checker and the builder's key: the hidden `$template:` binding below carries this text and
    // the instance key reads it, so `twice` and `thrice` (one signature) key two instances.
    const auto callableIdentity = [&](const Argument &argument) -> std::string {
        if (const auto known = callableIdentityTexts_.find(argument.node);
            known != callableIdentityTexts_.end()) {
            return known->second;
        }
        gct::node_ptr_t base = argument.expr;
        for (int depth = 0; depth < 8 && base != nullptr; ++depth) {
            if (base->type() != GCT::NodeKind::WITH || base->size() == 0) {
                break;
            }
            base = base->at(0);
        }
        const std::string written =
            base != nullptr && base->type() == GCT::NodeKind::DREF ? base->name() : std::string();
        const bool local = !written.empty() && declaredLocally(written);
        std::string identity;
        if (const auto generic = genericDrefs_.find(argument.node);
            generic != genericDrefs_.end() && generic->second.one() != nullptr) {
            const GenericTemplate &declared = *generic->second.one();
            const std::string moduleIdentity =
                context_ != nullptr && declared.module != nullptr
                    ? context_->moduleIdentity(*declared.module)
                    : (declared.module != nullptr ? declared.module->name() : std::string());
            if (local) {
                identity = camel::compile::callableLocalIdentityText(
                    moduleIdentity,
                    written,
                    gct::Tree::of(base),
                    base,
                    context_ != nullptr ? context_->sourceContext().get() : nullptr);
            } else {
                const std::string name =
                    declared.decl != nullptr ? declared.decl->qualifiedName : declared.name;
                identity = camel::compile::callableIdentityText(moduleIdentity, name);
            }
        } else {
            std::string name = written;
            if (name.empty()) {
                if (const auto overloads = operatorOverloads_.find(argument.node);
                    overloads != operatorOverloads_.end()) {
                    name = overloads->second.name;
                }
            }
            const std::string moduleIdentity =
                context_ != nullptr && module_ != nullptr
                    ? context_->moduleIdentity(*module_)
                    : (module_ != nullptr ? module_->name() : std::string());
            identity = local && base != nullptr
                           ? camel::compile::callableLocalIdentityText(
                                 moduleIdentity,
                                 name,
                                 gct::Tree::of(base),
                                 base,
                                 context_ != nullptr ? context_->sourceContext().get() : nullptr)
                           : camel::compile::callableIdentityText(moduleIdentity, name);
        }
        callableIdentityTexts_[argument.node] = identity;
        return identity;
    };
    const auto bindOne = [&](Type *pattern, Argument &argument, bool isWith, size_t index) {
        Type *actual = valueTypeOf(nodeTypeOf(argument.node));
        if (isWith && isCallableName(argument)) {
            callableName[index] = true;
            // The compile-time callable names a declaration, not a value: its type in the
            // expansion is the tuple of the `with` arguments its value binds (the type a generic
            // function value's parameter has in its receiver's instance), and the parameter's
            // type variable is bound to that tuple so the instance signature is concrete. The
            // declaration's identity goes into the hidden `$template:` binding below.
            std::vector<Type *> boundTypes;
            if (const auto bound = boundWithArgs_.find(argument.node);
                bound != boundWithArgs_.end()) {
                for (const Argument &member : bound->second) {
                    boundTypes.push_back(valueTypeOf(nodeTypeOf(member.node)));
                }
            }
            (void)bindTypeVars(
                pattern,
                camel::compile::passedTemplateParameterType(boundTypes),
                bindings);
            return;
        }
        if (genericDrefs_.contains(argument.node)) {
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(argument.expr != nullptr ? argument.expr->origin() : call->origin())
                .commit(
                    tmpl->name,
                    actual->toString(),
                    "a rest function's fixed parameter takes a value, not a generic function",
                    signature->toString());
            throw BuildAbortException();
        }
        if (!bindTypeVars(pattern, actual, bindings)) {
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(argument.expr != nullptr ? argument.expr->origin() : call->origin())
                .commit(
                    tmpl->name,
                    actual->toString(),
                    isWith ? "the with-argument does not have the form of its parameter"
                           : "the argument does not have the form of its parameter",
                    signature->toString());
            throw BuildAbortException();
        }
    };
    for (size_t i = 0; i < fixedWith; ++i) {
        bindOne(signature->withTypeAt(i), withInputs[i], true, i);
    }
    for (size_t i = 0; i < fixedCount; ++i) {
        Type *pattern = substituteExtentValues(signature->normTypeAt(runtimeIndices[i]), extents);
        bindOne(pattern, normInputs[i], false, i);
    }
    // Every type variable of the fixed parameters must be known: the rest parameter gives no
    // types of its own, and the body cannot be built around an open `T`.
    for (size_t i = 0; i < fixedWith; ++i) {
        if (callableName[i]) {
            continue;
        }
        if (containsTypeVar(substituteTypeVars(signature->withTypeAt(i), bindings))) {
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(call->origin())
                .commit(
                    tmpl->name,
                    signature->toString(),
                    "a type variable is not determined by the fixed arguments",
                    signature->toString());
            throw BuildAbortException();
        }
    }
    for (size_t i = 0; i < fixedCount; ++i) {
        Type *wanted = substituteExtentValues(
            substituteTypeVars(signature->normTypeAt(runtimeIndices[i]), bindings), extents);
        if (containsTypeVar(wanted)) {
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(call->origin())
                .commit(
                    tmpl->name,
                    signature->toString(),
                    "a type variable is not determined by the fixed arguments",
                    signature->toString());
            throw BuildAbortException();
        }
        node_handle_t entered = checkValue(normInputs[i].node, wanted, normInputs[i].expr);
        if (entered == nullptr) {
            diags_->of(SemanticDiag::ArgumentsMismatch)
                .atOrigin(normInputs[i].expr != nullptr ? normInputs[i].expr->origin()
                                                        : call->origin())
                .commit(
                    signature->toString(),
                    valueTypeOf(nodeTypeOf(normInputs[i].node))->toString());
            throw BuildAbortException();
        }
        normInputs[i].node = entered;
    }
    for (size_t i = 0; i < fixedWith; ++i) {
        if (callableName[i]) {
            // The name is inserted into the body's scope as it is; the call of it resolves
            // the generic function or the overload set.
            continue;
        }
        Type *wanted = substituteTypeVars(signature->withTypeAt(i), bindings);
        node_handle_t entered = checkValue(withInputs[i].node, wanted, withInputs[i].expr);
        if (entered == nullptr) {
            diags_->of(SemanticDiag::ArgumentsMismatch)
                .atOrigin(withInputs[i].expr != nullptr ? withInputs[i].expr->origin()
                                                        : call->origin())
                .commit(signature->toString(), valueTypeOf(nodeTypeOf(withInputs[i].node))->toString());
            throw BuildAbortException();
        }
        withInputs[i].node = entered;
    }
    // The pack's own arguments, past the fixed ones: each is of the type the declaration wrote for
    // the pack (`with <..ws: int>`), or of any type when it wrote none. The element type is the
    // signature's own, so loosening it here would mean loosening it there.
    if (withPack) {
        Type *element = signature->withRestType();
        for (size_t i = fixedWith; element != nullptr && i < withInputs.size(); ++i) {
            Type *actual          = valueTypeOf(nodeTypeOf(withInputs[i].node));
            node_handle_t entered = checkValue(withInputs[i].node, element, withInputs[i].expr);
            if (entered == nullptr) {
                diags_->of(SemanticDiag::WithPackArgumentType)
                    .atOrigin(withInputs[i].expr != nullptr ? withInputs[i].expr->origin()
                                                            : call->origin())
                    .commit(
                        restName,
                        tmpl->name,
                        element->toString(),
                        std::to_string(i - fixedWith + 1),
                        actual->toString());
                throw BuildAbortException();
            }
            withInputs[i].node = entered;
        }
    }
    // A `constas` value is held to the type of its parameter like a fixed argument is, with the
    // other values' extents and the type variables the fixed arguments bound (5.4).
    for (size_t i = 0; i < declaredNormCount; ++i) {
        if (!signature->normIsConstasAt(i)) {
            continue;
        }
        const std::string name(signature->argNameAt(withCount + i));
        ConstasValue &value = constas.at(name);
        Type *wanted =
            substituteExtentValues(substituteTypeVars(signature->normTypeAt(i), bindings), extents);
        if (!wanted->assignableFrom(value.valueType) &&
            !entersImplicitly(wanted, value.valueType)) {
            diags_->of(SemanticDiag::ArgumentsMismatch)
                .atOrigin(call->origin())
                .commit(signature->toString(), value.valueType->toString());
            throw BuildAbortException();
        }
        value.type = wanted;
    }

    std::vector<node_handle_t> restValues;
    type_vec_t restTypes;
    if (withPack) {
        // A pack among the `with` parameters takes the `with` arguments past the fixed ones, so
        // those are the nodes it binds -- the same binding, one parameter list further in.
        restValues.reserve(withInputs.size() - fixedWith);
        restTypes.reserve(withInputs.size() - fixedWith);
        for (size_t i = fixedWith; i < withInputs.size(); ++i) {
            restValues.push_back(withInputs[i].node);
            restTypes.push_back(valueTypeOf(nodeTypeOf(withInputs[i].node)));
        }
    } else {
        restValues.reserve(normInputs.size() - fixedCount);
        restTypes.reserve(normInputs.size() - fixedCount);
        for (size_t i = fixedCount; i < normInputs.size(); ++i) {
            restValues.push_back(normInputs[i].node);
            restTypes.push_back(valueTypeOf(nodeTypeOf(normInputs[i].node)));
        }
    }
    // A rest parameter typed `..xs: ..A` binds `A` to the pack of the types it took, the same
    // binding a call of a declaration without a body makes (DeclaredFuncTypeResolver).
    if (Type *pack = signature->restPack()) {
        bindings.emplace_back(
            static_cast<camel::core::type::TypeVarType *>(pack)->name(),
            camel::core::type::TypeCallType::makePack(restTypes));
    }
    // A `with` parameter that receives a callable name carries the declaration's identity in a
    // hidden binding. The checker writes the same binding and the same key; the binding is part
    // of the argument list, so two declarations of one signature are two instances.
    for (size_t i = 0; i < fixedWith; ++i) {
        if (!callableName[i]) {
            continue;
        }
        const std::string parameterName(signature->argNameAt(i));
        if (parameterName.empty()) {
            continue;
        }
        bindings.emplace_back(
            camel::compile::passedTemplateBindingName(parameterName),
            camel::compile::passedTemplateIdentityType(callableIdentity(withInputs[i])));
    }
    // One rest/with-rest call expansion is one instance: the declaration's body under the
    // concrete argument types. Its key carries the expanded argument type table -- the types the
    // pack's arguments took -- and the concrete signature is that table written over the
    // declaration's parameters. The checker made the same key and checked the copy the instance
    // table holds; the builder builds that copy and reads its records.
    Type *exitType =
        signature->hasExitType()
            ? substituteExtentValues(substituteTypeVars(signature->exitType(), bindings), extents)
            : nullptr;
    std::vector<std::string> expandedArgs;
    expandedArgs.reserve(restTypes.size());
    for (Type *type : restTypes) {
        expandedArgs.push_back(camel::core::type::typeIdentityText(type));
    }
    const type_bindings_t instanceBindings(
        bindings.begin() + static_cast<std::ptrdiff_t>(tmpl->outerBindings.size()),
        bindings.end());
    const std::string instanceKey = instanceKeyOf(tmpl, instanceBindings, &constas, &expandedArgs);
    std::map<std::string, camel::core::data::data_ptr_t> constasValues;
    for (const auto &[name, value] : constas) {
        constasValues.emplace(name, value.data);
    }
    const std::vector<Type *> packTypes(restTypes.begin(), restTypes.end());
    FunctionType *instanceType = camel::compile::typecheck::restCallSignature(
        signature,
        bindings,
        extents,
        withPack ? packTypes : std::vector<Type *>{},
        withPack ? std::vector<Type *>{} : packTypes,
        constasValues,
        exitType);
    if (instanceType == nullptr) {
        diags_->of(SemanticDiag::GenericArgumentsMismatch)
            .atOrigin(call->origin())
            .commit(
                tmpl->name,
                signature->toString(),
                "the call cannot be expanded at the types its arguments give",
                signature->toString());
        throw BuildAbortException();
    }
    const GCT::node_ptr_t checkedCopy =
        typedRestFunction(tmpl, instanceType, instanceBindings, instanceKey, &constas, call);
    if (checkedCopy == nullptr || checkedCopy->size() <= 1) {
        reportInternalError(
            call,
            std::format(
                "the rest expansion '{}' has no checked copy to build; the instance table holds "
                "one copy of the declaration's body per instance",
                tmpl->name));
    }
    // The checked copy's body is the node range the record's records cover.
    const GCT::node_ptr_t bodyRoot = checkedCopy->at(1);
    // While the copy's body is built, its records are read through the instance table: the entry
    // is the record the copy was checked into (and nested entries restore it).
    InstanceReadScope instanceRead(*this, instanceKey);
    const typecheck::InstanceEntry *entry     = typecheck::currentInstance();
    const typecheck::InstanceRecord *instance = entry != nullptr ? entry->record : nullptr;
    // The declaration's `when`, now that the fixed arguments and the pack have their types: a
    // false condition makes the function inapplicable (design principles 6.4).
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        std::unordered_map<std::string, data_ptr_t> withValues;
        for (size_t i = 0; i < fixedWith; ++i) {
            if (data_ptr_t value = constantOfNode(withInputs[i].node); value != nullptr) {
                withValues.emplace(std::string(signature->argNameAt(i)), value);
            }
        }
        const WhenResult verdict =
            evaluateWhenCondition(when->condition, signature, bindings, withValues, tmpl);
        if (verdict.fails()) {
            yieldToPipe(call);
            std::vector<Type *> all;
            for (const Argument &input : withInputs) {
                all.push_back(valueTypeOf(nodeTypeOf(input.node)));
            }
            for (const Argument &input : normInputs) {
                all.push_back(valueTypeOf(nodeTypeOf(input.node)));
            }
            diags_->of(SemanticDiag::WhenConditionUnmet)
                .atOrigin(call->origin())
                .commit(
                    tmpl->name,
                    strutil::join(all, ", ", [](Type *t) { return t->toString(); }),
                    tmpl->name + " — when " + when->text);
            throw BuildAbortException();
        }
        if (!verdict.holds()) {
            reportWhenProblem(verdict, tmpl->name, when->condition);
        }
    }
    RestBinding rest;
    rest.name                 = restName;
    rest.owner                = currGraph_.get();
    rest.tuple.elements       = std::move(restValues);
    rest.tuple.materializable = false;
    rest.tuple.origin         = call;
    // The pack's type is the expansion's own pack parameter, the tuple the record's concrete
    // signature carries.
    if (instance == nullptr || instance->instanceType == nullptr) {
        reportInternalError(
            call,
            std::format(
                "the rest expansion '{}' has no instance record to read its pack type from",
                tmpl->name));
    }
    const FunctionType *concrete = instance->instanceType;
    rest.tuple.type              = withPack ? concrete->withTypeAt(concrete->withTypesCount() - 1)
                                            : concrete->normTypeAt(concrete->normTypesCount() - 1);
    if (const StaticErrorType *failure = findStaticErrorType(exitType); failure != nullptr) {
        // The result type is a type expression whose body failed for the types and values the call
        // gives (reference/types.cn.md 8.3).
        reportStaticError(failure, call->origin());
    }
    if (exitType != nullptr && holdsPackExpansion(exitType)) {
        // The result type is written over a pack nothing bound: the declaration declares one at
        // its head without a rest parameter that gives it members, so this call has no types to
        // write the expansion with.
        std::string what = exitType->toString();
        std::string why  = "the call leaves no argument for the pack to range over";
        describeUnevaluatedTypeCall(exitType, what, why);
        diags_->of(SemanticDiag::PackExpansionNeedsOnePack)
            .atOrigin(call->origin())
            .commit(what, why);
        throw BuildAbortException();
    }
    if (exitType != nullptr && containsTypeVar(exitType)) {
        diags_->of(SemanticDiag::GenericArgumentsMismatch)
            .atOrigin(call->origin())
            .commit(
                tmpl->name,
                signature->toString(),
                "the result type holds a type variable that the fixed arguments do not determine",
                signature->toString());
        throw BuildAbortException();
    }

    if (instantiationDepth_ >= kMaxInstantiationDepth) {
        diags_->of(SemanticDiag::GenericInstantiationCycle)
            .atOrigin(call->origin())
            .commit(tmpl->name);
        throw BuildAbortException();
    }

    // The expansion is built where the function was declared (its names resolve there), but
    // into the caller's graph: there is no instance graph and no call node.
    struct ExpansionState {
        Builder &self;
        compile_graph_ptr_t graph;
        node_scope_ptr_t nodeScope;
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        type_bindings_t bindings;
        bool synced, varied, declaresVariable, calleeAllowed;
        node_handle_t chainTail;
        const GCT::Node *syncedOverride, *unused;
        std::pair<GCT::node_ptr_t, node_handle_t> lastBlock;
        StaticBodyScope *staticBody;
        size_t staticDepth;
        RestBody *restBody;
        size_t restCount;
        size_t staticValueCount;
        Type *expected;
        camel::core::module::module_ptr_t module;
        std::vector<std::string> namespacePath;
        std::vector<const std::vector<Reference> *> usingFrames;
        ExpansionState(Builder &b)
            : self(b), graph(b.currGraph_), nodeScope(b.nodeScope_), graphScope(b.graphScope_),
              decoratedScope(b.decoratedScope_), templateScope(b.templateScope_),
              bindings(b.typeBindings_), synced(b.synced_), varied(b.varied_),
              declaresVariable(b.declaresVariable_), calleeAllowed(b.genericCalleeAllowed_),
              chainTail(b.lastSyncedNode_), syncedOverride(b.syncedBlockOverride_),
              unused(b.unusedStatement_), lastBlock(b.lastBlockStatement_),
              staticBody(std::exchange(b.activeStaticBody_, nullptr)),
              staticDepth(std::exchange(b.staticDepth_, 0)),
              restBody(std::exchange(b.activeRestBody_, nullptr)),
              restCount(b.restBindings_.size()), staticValueCount(b.staticValueScopes_.size()),
              expected(b.expectedValueType_), module(b.module_), namespacePath(b.namespacePath_),
              usingFrames(b.usingFrames_) {
            ++self.instantiationDepth_;
        }
        ~ExpansionState() {
            --self.instantiationDepth_;
            self.currGraph_            = graph;
            self.nodeScope_            = nodeScope;
            self.graphScope_           = graphScope;
            self.decoratedScope_       = decoratedScope;
            self.templateScope_        = templateScope;
            self.typeBindings_         = std::move(bindings);
            self.synced_               = synced;
            self.varied_               = varied;
            self.declaresVariable_     = declaresVariable;
            self.genericCalleeAllowed_ = calleeAllowed;
            self.lastSyncedNode_       = chainTail;
            self.syncedBlockOverride_  = syncedOverride;
            self.unusedStatement_      = unused;
            self.lastBlockStatement_   = lastBlock;
            self.activeStaticBody_     = staticBody;
            self.staticDepth_          = staticDepth;
            self.activeRestBody_       = restBody;
            self.restBindings_.resize(restCount);
            self.staticValueScopes_.resize(staticValueCount);
            self.expectedValueType_    = expected;
            self.module_               = module;
            self.namespacePath_        = std::move(namespacePath);
            self.usingFrames_          = std::move(usingFrames);
        }
    } state(*this);

    AttrScope attrs(currentAttrs_, tmpl->attrs);
    currGraph_      = tmpl->ownerGraph; // only while the scopes are entered; see below
    module_         = tmpl->module;
    namespacePath_  = tmpl->namespacePath;
    usingFrames_    = tmpl->usingFrames;
    nodeScope_      = tmpl->nodeScope;
    graphScope_     = tmpl->graphScope;
    decoratedScope_ = tmpl->decoratedScope;
    templateScope_  = tmpl->templateScope;
    typeBindings_   = tmpl->outerBindings;
    typeBindings_.insert(typeBindings_.end(), bindings.begin(), bindings.end());
    synced_               = state.synced;
    varied_               = false;
    declaresVariable_     = false;
    genericCalleeAllowed_ = false;
    // Expand into the caller's graph, not into the graph the function was declared in.
    currGraph_            = state.graph;
    expectedValueType_    = exitType != nullptr ? exitType : expectedResult;
    activeRestBody_       = nullptr;
    restBindings_.push_back(std::move(rest));

    // The expansion is the call's round: the checker walked this body under the same call node,
    // so a `typeof` in it is read from the record for this call (and the rounds around it).
    TypeOfRoundScope round(*this, call, 0);

    RestBody bodyScope;
    bodyScope.exitType = exitType;
    activeRestBody_    = &bodyScope;
    const bool outerSynced = synced_;
    if (outerSynced) {
        syncedBlockOverride_ = bodyRoot;
    }

    enterBlockScope();
    // The values of the `constas` parameters are static values of the expanded body, like the
    // `n` of a `static for`: they are not runtime arguments and have no node of their own.
    staticValueScopes_.emplace_back();
    for (const auto &[constasName, constasValue] : constas) {
        staticValueScopes_.back().push_back(
            {constasName, constasKeyOf(constasValue.data), constasValue.node});
    }
    bool pushedCaptureOrigins = false;
    try {
        // The fixed `with` parameters enter the body's scope by name; the pack's name is bound by
        // the binding pushed above, as a compile-time tuple of its own arguments.
        for (size_t i = 0; i < fixedWith; ++i) {
            if (!insertNode(std::string(signature->argNameAt(i)), withInputs[i].node)) {
                diags_->of(SemanticDiag::DuplicateParameter)
                    .atOrigin(call->origin())
                    .commit(std::string(signature->argNameAt(i)));
                throw BuildAbortException();
            }
        }
        for (size_t i = 0; i < fixedCount; ++i) {
            const std::string name(signature->argNameAt(withCount + runtimeIndices[i]));
            if (!insertNode(name, normInputs[i].node)) {
                diags_->of(SemanticDiag::DuplicateParameter)
                    .atOrigin(call->origin())
                    .commit(name);
                throw BuildAbortException();
            }
        }
        // The checker reports a captured fixed parameter at its declaration; the expansion binds
        // the caller's value node. Map each bound value to the declaration so the capture of a
        // parameter names the checker's place.
        {
            const auto originSlots = parameterCheckerOrigins(tmpl->func);
            std::unordered_map<node_handle_t, camel::source::origin_id_t> parameterOrigins;
            for (size_t i = 0; i < fixedWith && i < originSlots.size(); ++i) {
                if (originSlots[i] != camel::source::kInvalidOriginId) {
                    parameterOrigins[withInputs[i].node] = originSlots[i];
                }
            }
            for (size_t i = 0; i < fixedCount; ++i) {
                const size_t slot = withCount + runtimeIndices[i];
                if (slot < originSlots.size() &&
                    originSlots[slot] != camel::source::kInvalidOriginId) {
                    parameterOrigins[normInputs[i].node] = originSlots[slot];
                }
            }
            if (!parameterOrigins.empty()) {
                pushCaptureCheckerOrigins(std::move(parameterOrigins));
                pushedCaptureOrigins = true;
            }
        }
        node_handle_t bodyResult =
            visitExecNode(bodyRoot, exitType != nullptr ? exitType : expectedResult);
        // The statements of a rest body expanded into a sync block are statements of the
        // caller's chain. The chain continues from the last one the body built; restoring the
        // caller's earlier tail would let the next statement follow the same node as the
        // body's last statement and fork the chain. An expansion that built no statement leaves
        // the tail where it was.
        state.chainTail = lastSyncedNode_;
        if (bodyScope.returned) {
            bodyResult = bodyScope.value;
        }
        if (exitType != nullptr && exitType->code() != TypeCode::Void && bodyResult != nullptr) {
            node_handle_t entered = checkValue(bodyResult, exitType, call);
            if (entered == nullptr) {
                diags_->of(SemanticDiag::ReturnTypeMismatch)
                    .atOrigin(call->origin())
                    .commit(
                        valueTypeOf(nodeTypeOf(bodyResult))->toString(),
                        exitType->toString(),
                        tmpl->name + ": " + signature->toString());
                throw BuildAbortException();
            }
            bodyResult = entered;
        }
        if (exitType != nullptr && exitType->code() == TypeCode::Void) {
            bodyResult = nullptr;
        }
        leaveBlockScope();
        LEAVE("REST");
        if (pushedCaptureOrigins) {
            popCaptureCheckerOrigins();
        }
        return bodyResult;
    } catch (...) {
        if (pushedCaptureOrigins) {
            popCaptureCheckerOrigins();
        }
        leaveBlockScope();
        throw;
    }
}

} // namespace camel::compile::gir
