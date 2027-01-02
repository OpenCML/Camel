// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The value of an expression: the data a literal carries (literalDataInType, visitDataNode,
 * nativeValueNode), a name read and a dereference (visitNRefNode, visitDRefNode), and a cast
 * (visitCastNode).
 *
 * A body's variable operators are in builder_variables.cpp, `with` and the access expression in
 * builder_with.cpp, and the layout of a body for direct SSA construction in builder_ssa.cpp.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/context/context.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/trace.h"
#include <format>

#include "camel/compile/gct/literal_entering.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/ref.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/graph/graph_placement.h"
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
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"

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

namespace {
// Reports that the name at `gct` stands for the functions `graphs`.
void reportFunctionReference(
    camel::compile::SemanticRecorder *recorder, const GCT::node_ptr_t &gct, const std::string &name,
    const std::optional<graph_set_ptr_t> &graphs) {
    std::vector<runtime::GraphId> ids;
    if (graphs.has_value() && *graphs) {
        for (const auto &g : **graphs) {
            if (g) {
                ids.push_back(g->graphId());
            }
        }
    }
    recorder->functionReferenced(gct->origin(), name, std::move(ids));
}

// A stream or function type without a resource clause is resource-generic: the value settles the
// resources, and an annotation that left them out does not constrain them. A written `pure` or
// `uses S` is a clause the annotation asks the value to keep.
bool annotationWritesResources(const Type *type) {
    if (const auto *stream = asStreamType(type); stream != nullptr) {
        return stream->resources().mode != camel::core::sem::ResourceSignature::Mode::Generic;
    }
    if (const auto *function = asFunctionType(type); function != nullptr) {
        return function->resources().mode != camel::core::sem::ResourceSignature::Mode::Generic;
    }
    return false;
}

// The same type with its resource clause left open, for comparing the components an annotation
// does write before its clause has been judged against settled resources. This is a reading of the
// annotation for the comparison, never a type written on a node or a name.
Type *withoutResourceClause(Type *type) {
    if (auto *stream = asStreamType(type); stream != nullptr) {
        return stream->withResources(camel::core::sem::ResourceSignature{});
    }
    if (auto *function = asFunctionType(type); function != nullptr) {
        return function->withResources(camel::core::sem::ResourceSignature{});
    }
    return type;
}
} // namespace
node_handle_t Builder::literalDataInType(const GCT::node_ptr_t &gct, Type *expected) {
    // A literal in a position takes the position's type while it is made (design principles
    // 7.1): the value written is converted exactly, and a composite literal element by element.
    // Making it in its own type first would leave that literal unused in the graph; every
    // other conversion of a value into its position is coerceTo (checkValue).
    if (gct == nullptr || gct->type() != GCT::NodeKind::DATA || expected == nullptr) {
        return nullptr;
    }
    // Whether the literal enters the position is the one shared rule (gct/literal_entering.h,
    // literalEntersPosition): the type-checking stage records the same answer. The branches below
    // only build the value once the rule says it enters.
    if (!gct::literalEntersPosition(gct, expected)) {
        return nullptr;
    }
    const data_ptr_t &data = gct->data();
    if (expected->assignableFrom(data->type())) {
        return nullptr;
    }
    // `null` is the compile-time constant of the nullable type it stands in (design principles
    // 6.4, 7.1): it is made in the position's type while it is made, so a position that requires a
    // constant -- a parameter default is the one that needs it today -- gets a value of the type,
    // not a cast of one (coerceTo registers the same constant for the positions that already hold
    // the literal's own node). Only a `T?` has a `null`: where no nullable type is expected the
    // literal keeps the type it has on its own, and the place it stands in reports the mismatch.
    if (data->isNull() && data->type()->code() == TypeCode::Void) {
        TupleType *tagged = asTagged(expected);
        if (tagged == nullptr || !tagged->isNullable()) {
            return nullptr;
        }
        const data_ptr_t value = Data::null(tagged);
        node_handle_t result   = currGraph_->addStaticDataNode(value);
        rememberConstant(result, value);
        // No private copy for a varied graph: a null is never written through, so the one
        // constant node serves every round.
        registerNodeOrigin(context_, result, gct, "gir.data.null");
        return result;
    }
    if (isComposite(data->type()->code())) {
        if (!tt::as_shared<CompositeData>(data)->resolved()) {
            return nullptr;
        }
        const data_ptr_t typed = compositeDataInType(data, expected, gct);
        if (typed == nullptr) {
            return nullptr;
        }
        node_handle_t result = currGraph_->addStaticDataNode(typed);
        rememberConstant(result, typed);
        registerNodeOrigin(context_, result, gct, "gir.data.literal");
        return result;
    }
    if (!expected->isPrimitive()) {
        return nullptr;
    }
    const literal::Value *exact = literalValueOfGct(gct);
    if (exact == nullptr || !literal::kindEnters(*exact, expected)) {
        return nullptr;
    }
    return literalInType(*exact, expected, gct, true);
}

node_handle_t Builder::visitDataNode(const GCT::node_ptr_t &gct) {
    ENTER("DATA");
    const data_ptr_t &data = gct->data();

    // `[0, ...xs, 9]`: an array literal with an item written `...e` is not one value with computed
    // elements -- a spread stands for the elements of `e`, however many there are, and one slot of
    // the data cannot hold them. Its value is the concatenation of the items it wrote around the
    // spreads, built below from the operands the data recorded. A literal with no spread item is
    // not affected: it keeps the construction it always had.
    if (data != nullptr) {
        if (const auto *spreads = GCT::Tree::of(gct)->spreadItemsOf(data);
            spreads != nullptr && !spreads->empty()) {
            node_handle_t built = visitArrayLiteralWithSpreads(gct);
            LEAVE("DATA");
            return built;
        }
    }

    node_handle_t node{};
    TypeCode dataType = data->type()->code();
    if (isComposite(dataType)) {
        // An integer literal above INT64_MAX is kept as the u64 it is; with no position that
        // names a type holding it, the literal's own type is the default `int` (design
        // principles 7.1), so an array of such literals outside a position asking for `u64`
        // elements is reported at the element where it was written. A declaration or a
        // parameter of `u64[]` built the literal in that type in the GCT, and an argument or a
        // return stands in a position the GIR names.
        if (dataType == TypeCode::Array && !gct->literalInPosition()) {
            const auto *writtenElements = GCT::Tree::of(gct)->literalElementsOf(data);
            Type *position              = expectedValueType_;
            if (Type *recorded = typedExpectedOf(gct); recorded != nullptr) {
                position = recorded;
            }
            const auto *positionArray = position != nullptr && position->code() == TypeCode::Array
                                            ? tt::as_ptr<ArrayType>(position)
                                            : nullptr;
            const bool positionedU64  = positionArray != nullptr &&
                                        positionArray->elemType() != nullptr &&
                                        positionArray->elemType()->code() == TypeCode::UInt64;
            for (size_t i = 0;
                 writtenElements != nullptr && !positionedU64 && i < writtenElements->size();
                 ++i) {
                const auto &element = (*writtenElements)[i];
                if (!element.value.has_value() || element.value->kind() != literal::Kind::Integer ||
                    element.value->toData(Type::Int()).has_value()) {
                    continue;
                }
                const auto elementData = element.value->toData(Type::UInt64());
                if (elementData.has_value()) {
                    rejectLiteralData(
                        *elementData,
                        Type::Int(),
                        element.origin,
                        nullptr,
                        element.origin);
                }
            }
        }
        auto composedData = tt::as_shared<CompositeData>(data);
        if (!composedData->resolved()) {
            const auto &dataType = tt::as_ptr<CompositeType>(data->type());
            auto holes           = composedData->holes();
            type_vec_t refTypes;
            std::vector<node_handle_t> refNodes;
            std::vector<std::string> refNames;
            for (const auto &ref : composedData->refs()) {
                // An array literal keeps a generic function element as the template it is (design
                // principles 7.5; generics 5.4); the other composite literals have no such list.
                const auto &refNode =
                    elementNodeOf(std::string(ref), gct, dataType->code() == TypeCode::Array);
                refNames.push_back(std::string(ref));
                refTypes.push_back(nodeTypeOf(refNode));
                refNodes.push_back(refNode);
            }
            // A literal array whose elements are all generic function values is not a value with
            // elements at run time: what it holds is a compile-time list of templates, and which
            // template an element is must be known where a value is taken from it (design
            // principles 7.5; generics 5.4). The literal's node is a constant the program never
            // reads as a value; a subscript whose index the program fixes takes a template out of
            // the list (`genericFunctionFromContainer`), and a static expansion walks it.
            const auto *writtenElements    = GCT::Tree::of(gct)->literalElementsOf(data);
            const bool allElementsComputed = dataType->code() == TypeCode::Array &&
                                             !refNodes.empty() && writtenElements != nullptr &&
                                             writtenElements->size() == refNodes.size() &&
                                             std::none_of(
                                                 writtenElements->begin(),
                                                 writtenElements->end(),
                                                 [](const GCT::Tree::LiteralElement &element) {
                                                     return element.value.has_value();
                                                 });
            if (allElementsComputed) {
                const auto isList = [&](node_handle_t refNode) {
                    return isGenericFunctionList(refNode);
                };
                if (std::any_of(refNodes.begin(), refNodes.end(), isList)) {
                    diags_->of(SemanticDiag::GenericFunctionContainerAccess)
                        .atOrigin(gct->origin())
                        .commit(
                            "a container of generic function values",
                            "a container of generic function values cannot be held in another "
                            "container: take one template out with a constant index first");
                    throw BuildAbortException();
                }
                const auto isGeneric = [&](node_handle_t refNode) {
                    return genericDrefs_.contains(refNode);
                };
                if (std::all_of(refNodes.begin(), refNodes.end(), isGeneric)) {
                    // The list is the templates the literal names: its node is a constant the
                    // program never reads, and the type it holds is the array of their value
                    // types (`genericFunctionListTypeOf`), which `indices` and the constant index
                    // ask for. No runtime value is made of the list or its elements.
                    node_handle_t listNode          = currGraph_->addStaticDataNode(Data::null());
                    genericFunctionLists_[listNode] = refNodes;
                    registerNodeOrigin(context_, listNode, gct, "gir.data.generic.list");
                    LEAVE("DATA");
                    return listNode;
                }
                // An array whose elements are not all generic function values is an ordinary
                // array, and a template element has no concrete function type to store in it.
                for (const auto &refNode : refNodes) {
                    if (!isGeneric(refNode)) {
                        continue;
                    }
                    rejectGenericValue(
                        genericDrefs_.at(refNode).one(),
                        gct,
                        "the other elements of this array are not generic function values, so "
                        "this is an ordinary array, and a generic function value has no "
                        "concrete function type to store in it; give the elements their function "
                        "type, e.g. '[id as (x: int) => int, ...]'");
                }
            }
            GUARD(
                holes.size() == refNodes.size(),
                "Composite holes must match unresolved reference count.");
            // The position this literal stands in gives it its type while it is made, element by
            // element, even when one of its elements is computed: it is a FILL then, not one
            // constant, and the elements it wrote kept their default types before this
            // (`{ n: x, t: (1.0, 2.0) }` was a `(float, float)` field where the declaration says
            // `(f32, f32)`; design principles 7.1). A position the literal does not fit leaves it
            // the type its own elements give it, and the place it was written in reports the
            // mismatch, as it did.
            Type *position        = expectedValueType_;
            data_ptr_t positioned = nullptr;
            // Where the computed elements sit in the value the fill reads: the literal's own type
            // states them, and the position may state the same fields in another order.
            std::vector<size_t> holeSlots = holes;
            // A declaration's function value written as a function-typed field or element: the
            // checker's fit recorded the slot -- the declaration's written signature and the
            // defaults the position's type leaves out, or the parameter it leaves without a
            // value -- and the literal fills the element from that record, the same value a
            // hand-written forwarding lambda gives (expressions 6.1). The element was built as
            // its own type; it takes the slot's type here, and the literal then holds the value
            // of that type.
            if (const GCT::TypedTree::TypedNode *typed = typedRecordOf(gct);
                typed != nullptr && typed->resolution != nullptr) {
                const auto &slots = typed->resolution->filledSlots;
                for (size_t i = 0; i < holes.size() && i < refNodes.size(); ++i) {
                    const GCT::TypedTree::ResolutionRecord::FilledSlot *slot = nullptr;
                    for (const auto &one : slots) {
                        if (one.hole == holes[i]) {
                            slot = &one;
                            break;
                        }
                    }
                    if (slot == nullptr) {
                        continue;
                    }
                    if (slot->refusal.has_value()) {
                        reportFillMissingParameter(
                            slot->refusal->slot,
                            slot->refusal->declared,
                            slot->refusal->declaration,
                            gct);
                    }
                    if (slot->filledDefaults.empty() || slot->position == nullptr) {
                        continue;
                    }
                    if (node_handle_t filled = fillValueFor(
                            refNodes[i],
                            slot->filledDefaults,
                            slot->selectedSourceSignature,
                            gct)) {
                        refNodes[i] = filled;
                        refTypes[i] = slot->position;
                    }
                }
            }
            if (position != nullptr && !containsTypeVar(position)) {
                positioned = compositeWithHolesInType(
                    data,
                    position,
                    gct,
                    refNames,
                    refTypes,
                    holes,
                    holeSlots);
            }
            if (positioned == nullptr && dataType->code() == TypeCode::Array && !refTypes.empty()) {
                // The element type of the literal: what its literal elements fixed (`[x, 5]` is
                // an `int[]`), else what the computed elements join to (`[x, null]`, `[a, b]` with
                // an `int` and an `int?`; design principles 3.7, 7.1). An element that is not of
                // it enters it, or is reported: an `int` value is not a `float`. A literal whose
                // element type the position names is built with it already (`let xs: float[] =
                // [n, m]`), so a nested literal never reads the type of an outer position.
                Type *targetElem = nullptr;
                if (dataType->resolved()) {
                    Type *elemType = tt::as_ptr<ArrayType>(dataType)->elemType();
                    if (elemType != nullptr && elemType->code() != TypeCode::Void) {
                        targetElem = elemType;
                    }
                }
                if (targetElem == nullptr) {
                    targetElem = valueTypeOf(refTypes.front());
                    for (size_t i = 1; i < refTypes.size() && targetElem != nullptr; ++i) {
                        targetElem = joinTypes(targetElem, valueTypeOf(refTypes[i]));
                    }
                }
                const auto *written = GCT::Tree::of(gct)->literalElementsOf(data);
                for (size_t i = 0; i < refTypes.size(); ++i) {
                    Type *have = valueTypeOf(refTypes[i]);
                    if (targetElem == nullptr || targetElem->assignableFrom(have)) {
                        continue;
                    }
                    if (node_handle_t entered = coerceTo(refNodes[i], targetElem, gct)) {
                        refNodes[i] = entered;
                        refTypes[i] = targetElem;
                        continue;
                    }
                    // A value the element type does not take as it stands: nothing is converted
                    // here beyond what entering the type means (`int` into `int?` is a cast, an
                    // `int` into an `f32` is not a conversion at all -- design principles 3.7,
                    // 7.1), and what does not fit is reported at the element itself, where the
                    // literal wrote it, not at the name it is read from.
                    const GCT::Tree::LiteralElement *element = nullptr;
                    if (written != nullptr && i < holes.size() && holes[i] < written->size()) {
                        element = &(*written)[holes[i]];
                    }
                    const camel::source::origin_id_t at =
                        element != nullptr && element->origin != camel::source::kInvalidOriginId
                            ? element->origin
                            : gct->origin();
                    diags_->of(SemanticDiag::ElementTypeMismatch)
                        .atOrigin(at)
                        .commit("array", have->toString(), targetElem->toString());
                    throw BuildAbortException();
                }
            }
            auto filledType =
                positioned != nullptr
                    ? position
                    : (dataType->resolved()
                           ? dataType
                           : tt::as_ptr<CompositeType>(dataType->clone())->resolve(refTypes));
            // A construction fixes the resources its open members carry from the values it is
            // built from (design principles 7.1; release evaluation, resources in any position):
            // `{ act: bump }` is a `Holder` whose `act` writes the handle `bump` writes, and the
            // later read of the field carries that resource with the value. The position states
            // the shape, not the callback the construction writes into it; the member types come
            // from the computed elements (`holeTypeNamed`) and the literals beside them. A join
            // that has no common type leaves the position open, which is the conservative answer.
            Type *actualConstruction   = nullptr;
            const auto holeTypeOfValue = [&](const data_ptr_t &value) -> Type * {
                if (value == nullptr || value->type()->code() != TypeCode::Ref) {
                    return nullptr;
                }
                const std::string &ref = tt::as_shared<RefData>(value)->ref();
                for (size_t i = 0; i < refNames.size() && i < refTypes.size(); ++i) {
                    if (refNames[i] == ref) {
                        return valueTypeOf(refTypes[i]);
                    }
                }
                return nullptr;
            };
            if (isOpenResource(filledType) && asTagged(filledType) == nullptr) {
                if (filledType->code() == TypeCode::Struct) {
                    auto *targetStruct = tt::as_ptr<StructType>(filledType);
                    if (auto object = std::dynamic_pointer_cast<StructData>(data);
                        object != nullptr && targetStruct != nullptr) {
                        std::vector<Type *> actualFields;
                        actualFields.reserve(targetStruct->size());
                        for (size_t i = 0; i < targetStruct->size(); ++i) {
                            Type *fieldType = targetStruct->typeAt(i);
                            Type *have      = nullptr;
                            const std::string name(targetStruct->fieldName(i));
                            for (const auto &[fieldName, fieldValue] : object->raw()) {
                                if (fieldName != name) {
                                    continue;
                                }
                                have = holeTypeOfValue(fieldValue);
                                if (have == nullptr && fieldValue != nullptr &&
                                    fieldValue->type()->code() != TypeCode::Ref) {
                                    have = fieldValue->type();
                                }
                                break;
                            }
                            actualFields.push_back(have != nullptr ? have : fieldType);
                        }
                        actualConstruction = targetStruct->withFieldTypes(actualFields);
                    }
                } else if (filledType->code() == TypeCode::Array) {
                    auto *targetArray = tt::as_ptr<ArrayType>(filledType);
                    auto arrayData    = std::dynamic_pointer_cast<ArrayData>(data);
                    if (targetArray != nullptr && arrayData != nullptr) {
                        Type *element = nullptr;
                        bool complete = true;
                        for (size_t i = 0; i < arrayData->raw().size(); ++i) {
                            Type *have = nullptr;
                            for (size_t h = 0; h < holes.size() && h < refTypes.size(); ++h) {
                                if (holes[h] == i) {
                                    have = valueTypeOf(refTypes[h]);
                                    break;
                                }
                            }
                            if (have == nullptr && i < arrayData->raw().size() &&
                                arrayData->raw()[i] != nullptr &&
                                arrayData->raw()[i]->type()->code() != TypeCode::Ref) {
                                have = arrayData->raw()[i]->type();
                            }
                            if (have == nullptr) {
                                continue;
                            }
                            if (element == nullptr) {
                                element = have;
                            } else if (Type *joined = joinTypes(element, have); joined != nullptr) {
                                element = joined;
                            } else {
                                complete = false;
                                break;
                            }
                        }
                        if (complete && element != nullptr) {
                            actualConstruction = targetArray->withElementType(element);
                        }
                    }
                } else if (filledType->code() == TypeCode::Tuple) {
                    auto *targetTuple = tt::as_ptr<TupleType>(filledType);
                    auto tupleData    = std::dynamic_pointer_cast<TupleData>(data);
                    if (targetTuple != nullptr && tupleData != nullptr && !targetTuple->isCell() &&
                        !targetTuple->isTagged()) {
                        std::vector<Type *> members;
                        members.reserve(targetTuple->size());
                        for (size_t i = 0; i < targetTuple->size(); ++i) {
                            Type *have = nullptr;
                            for (size_t h = 0; h < holes.size() && h < refTypes.size(); ++h) {
                                if (holes[h] == i) {
                                    have = valueTypeOf(refTypes[h]);
                                    break;
                                }
                            }
                            if (have == nullptr && i < tupleData->raw().size() &&
                                tupleData->raw()[i] != nullptr &&
                                tupleData->raw()[i]->type()->code() != TypeCode::Ref) {
                                have = tupleData->raw()[i]->type();
                            }
                            members.push_back(have != nullptr ? have : targetTuple->typeAt(i));
                        }
                        actualConstruction = TupleType::create(members);
                    }
                }
            }
            if (actualConstruction != nullptr) {
                Type *filled = fillOpenResources(filledType, actualConstruction);
                if (filled != filledType) {
                    std::vector<size_t> filledSlots;
                    if (data_ptr_t repositioned = compositeWithHolesInType(
                            data,
                            filled,
                            gct,
                            refNames,
                            refTypes,
                            holes,
                            filledSlots);
                        repositioned != nullptr) {
                        positioned = repositioned;
                        holeSlots  = filledSlots;
                        filledType = filled;
                    }
                }
            }
            // The literal part of the array takes the element type the computed part gave the
            // array: a constant element written as an unnamed struct in another order is copied
            // into the named type it enters (design principles 7.2), so every slot is of the
            // array's element type.
            data_ptr_t literalData = positioned != nullptr ? positioned : data;
            if (positioned == nullptr && filledType->code() == TypeCode::Array &&
                !filledType->equals(data->type())) {
                if (data_ptr_t converted = data->convertTo(filledType)) {
                    literalData = converted;
                }
            }
            // The computed element enters the slot the position gives it, and where the two types
            // stand on the edge between `T` and `T[..]` the value is converted as it enters
            // (design principles 7.4): the slot of an open rank holds a rank-zero array, and a
            // FILL links its element nodes as they are. This is the last entrance that did not go
            // through `Builder::coerceTo` -- a call argument was the first -- so it is converted
            // here, by the same question and the same call, rather than left to be read as an
            // array that is not there.
            const auto filledSlotType = [&](size_t slot) -> Type * {
                if (filledType->code() == TypeCode::Array) {
                    const auto *arrayType = tt::as_ptr<ArrayType>(filledType);
                    return arrayType != nullptr ? arrayType->elemType() : nullptr;
                }
                if (filledType->code() == TypeCode::Struct) {
                    const auto *structType = tt::as_ptr<StructType>(filledType);
                    return structType != nullptr && slot < structType->size()
                               ? structType->typeAt(slot)
                               : nullptr;
                }
                if (filledType->code() == TypeCode::Tuple) {
                    const auto *tupleType = tt::as_ptr<TupleType>(filledType);
                    return tupleType != nullptr && slot < tupleType->size()
                               ? tupleType->typeAt(slot)
                               : nullptr;
                }
                return nullptr;
            };
            for (size_t h = 0; h < holeSlots.size() && h < refNodes.size(); ++h) {
                Type *slotType = filledSlotType(holeSlots[h]);
                Type *elementType =
                    slotType != nullptr ? valueTypeOf(nodeTypeOf(refNodes[h])) : nullptr;
                if (slotType == nullptr || elementType == nullptr) {
                    continue;
                }
                if (isRankZeroEdge(slotType, elementType)) {
                    if (node_handle_t entered = coerceTo(refNodes[h], slotType, gct);
                        entered != nullptr) {
                        refNodes[h] = entered;
                    }
                    continue;
                }
                // A nested literal in the slot is the named type the position states (design
                // principles 7.2), not the unnamed type its own fields give it: without this the
                // fill put a `{ v: f32 }` where the field is `Inner`, and the read of the field
                // read a value of another type. The copy is field by field, the same one a
                // position makes for an unnamed struct value.
                if (slotType->code() == TypeCode::Struct &&
                    elementType->code() == TypeCode::Struct && !slotType->equals(elementType)) {
                    auto *slotStruct    = tt::as_ptr<StructType>(slotType);
                    auto *elementStruct = tt::as_ptr<StructType>(elementType);
                    if (slotStruct != nullptr && elementStruct != nullptr && slotStruct->named() &&
                        !elementStruct->named()) {
                        if (node_handle_t copied = convertStructValue(refNodes[h], slotStruct, gct);
                            copied != nullptr) {
                            refNodes[h] = copied;
                        }
                    }
                }
            }
            std::vector<runtime::gc_slot_idx_t> fillSlots(holeSlots.begin(), holeSlots.end());
            node_handle_t srcNode = currGraph_->addStaticDataNode(literalData, filledType);
            node                  = fillNodeOf(srcNode, filledType, refNodes, fillSlots);
            // An array written in place with some elements computed: the checker recorded its
            // constant elements, computed ones included, and the builder reads that answer. Only
            // an array the checker did not write here (a compiler-made input) is read from its
            // built nodes.
            const GCT::TypedTree::TypedNode *typedArray = typedRecordOf(gct);
            if (typedArray != nullptr && typedArray->staticArg.has_value() &&
                typedArray->staticArg->elements.has_value()) {
                arrayElementStatics_[node] = *typedArray->staticArg->elements;
            } else if (
                auto array = std::dynamic_pointer_cast<ArrayData>(literalData);
                array && filledType->code() == TypeCode::Array) {
                Type *elemType = tt::as_ptr<ArrayType>(filledType)->elemType();
                std::vector<std::optional<slot_t>> elements(array->raw().size());
                for (size_t i = 0; i < elements.size(); ++i) {
                    const auto &element = array->raw()[i];
                    if (!element || element->type() != elemType) {
                        continue;
                    }
                    if (auto l = std::dynamic_pointer_cast<LongData>(element)) {
                        elements[i] = camel::core::rtdata::toSlot(l->data());
                    } else if (auto n = std::dynamic_pointer_cast<IntData>(element)) {
                        elements[i] = camel::core::rtdata::toSlot(n->data());
                    } else if (auto d = std::dynamic_pointer_cast<DoubleData>(element)) {
                        elements[i] = camel::core::rtdata::toSlot(d->data());
                    } else if (auto f = std::dynamic_pointer_cast<FloatData>(element)) {
                        elements[i] = camel::core::rtdata::toSlot(f->data());
                    } else if (auto b = std::dynamic_pointer_cast<BoolData>(element)) {
                        elements[i] = camel::core::rtdata::toSlot(b->data());
                    }
                }
                for (size_t h = 0; h < holes.size(); ++h) {
                    if (holes[h] < elements.size()) {
                        elements[holes[h]] = nodeTypeOf(refNodes[h]) == elemType
                                                 ? staticArgOf(refNodes[h]).value
                                                 : std::nullopt;
                    }
                }
                arrayElementStatics_[node] = std::move(elements);
            }
            std::vector<camel::source::origin_id_t> mergedInputs;
            for (const auto &refNode : refNodes) {
                if (context_ && context_->sourceContext() != nullptr) {
                    auto origin = boundNodeOrigin(refNode);
                    if (origin != camel::source::kInvalidOriginId) {
                        mergedInputs.push_back(origin);
                    }
                }
            }
            registerNodeOrigin(
                context_,
                node,
                gct,
                "gir.data.fill",
                {
                    semanticPart(
                        camel::source::SemanticRole::ValueProducer,
                        context_->sourceContext() ? boundNodeOrigin(srcNode)
                                                  : camel::source::kInvalidOriginId,
                        -1,
                        "base"),
                },
                std::move(mergedInputs));

            LEAVE("DATA");
            return node;
        }
    }

    // An integer literal above INT64_MAX is kept as the u64 it is, so that a position naming a
    // type that holds it can take it. With no such position the literal's own type is the
    // default type of an integer literal, `int` (design principles 7.1): it is reported here,
    // at the literal, against the type its position names when that type is a numeric one, and
    // against `int` otherwise.
    if (dataType == TypeCode::UInt64) {
        if (const literal::Value *exact = literalValueOfGct(gct);
            exact != nullptr && exact->kind() == literal::Kind::Integer &&
            !exact->toData(Type::Int()).has_value()) {
            Type *position = expectedValueType_;
            Type *target   = position != nullptr && !containsTypeVar(position) &&
                                     position->isPrimitive() &&
                                     camel::core::type::isNumericScalar(position->code())
                                 ? position
                                 : Type::Int();
            if (!exact->toData(target).has_value()) {
                rejectLiteralValue(*exact, target, gct);
            }
        }
    }

    node = currGraph_->addStaticDataNode(data);
    rememberConstant(node, data);

    registerNodeOrigin(context_, node, gct, "gir.data");

    LEAVE("DATA");
    return node;
}

node_handle_t Builder::nativeValueNode(const GCT::node_ptr_t &gct, Type *declared) {
    // A value declared without a right side is the one the C++ module of the declaration registers
    // under its name, of the type the declaration writes, or an error of the same kind as a
    // body-less function whose operator is missing or has another signature.
    const std::string &ident = gct->name();
    auto entity              = module_->getNativeEntity(Reference(ident));
    if (!entity.has_value()) {
        // The declaration may be written in a file that is not the C++ module itself (a file named
        // as the module): the C++ module of that name supplies it.
        for (const auto &supplier : context_->importedModules()) {
            if (supplier != module_ && supplier->name() == module_->name()) {
                entity = supplier->getNativeEntity(Reference(ident));
                if (entity.has_value()) {
                    break;
                }
            }
        }
    }
    if (!entity.has_value() || !entity->isValue()) {
        diags_->of(SemanticDiag::NativeValueNotLoaded).atOrigin(gct->origin()).commit(ident);
        throw BuildAbortException();
    }
    const data_ptr_t &data = entity->value();
    if (!declared->equals(data->type())) {
        diags_->of(SemanticDiag::NativeValueMismatch)
            .atOrigin(gct->origin())
            .commit(ident, declared->toString(), data->type()->toString());
        throw BuildAbortException();
    }
    node_handle_t node = currGraph_->addStaticDataNode(data);
    rememberConstant(node, data);
    registerNodeOrigin(context_, node, gct, "gir.data.native");
    return node;
}

node_handle_t Builder::visitNRefNode(const GCT::node_ptr_t &gct) {
    ENTER("NREF");
    const string &ident = gct->name();
    // Names declared inside the initializer are not part of this declaration.
    const bool isVar = std::exchange(declaresVariable_, false);
    // A function named as the initializer is bound as its function value (`let g = f`), so
    // that the name can be captured and returned like any other value. A name without a
    // single function value (an operator, a set of overloads) stays bound to what it names
    // and can be called where it was bound.
    const node_scope_ptr_t declScope = nodeScope_;
    // A cell whose value is written where the declaration stands: the child is the type the cell
    // holds (`typeof <the first write>`), not a value, so there is no initializer to evaluate
    // here (design principles 7.4).
    const bool typedCell = gct->size() > 0 && gct->at(0)->type() == GCT::NodeKind::TYPE;
    node_handle_t node{};
    // A `var` declared with only its type has no value until the first write, and no cell on the
    // SSA lowering: the name is declared, and its first value is the first write.
    const bool unassigned = typedCell && isVar;
    Type *unassignedType  = nullptr;
    try {
        if (Type *declared = GCT::Tree::of(gct)->nativeValueTypeOf(gct)) {
            node = nativeValueNode(gct, declared);
        } else if (unassigned) {
            unassignedType = visitTypeNode(gct->at(0));
        } else {
            node = functionValueOf(valueNodeOf(visit(gct->at(0))), gct);
            // A `let` names a value, not the name it was read from: a state the loop head carries
            // is read out here, and what the name takes is a second name of it (secondNameOf), so
            // the writes further down the body copy instead of changing what it holds.
            if (!isVar) {
                node = secondNameOfCarriedName(gct->at(0), node);
            }
        }
    } catch (const BuildAbortException &) {
        // The initializer is in error, so the name is not declared. Uses of it are
        // consequences of that error, not errors of their own (see poisonedNames_).
        declaresVariable_ = isVar;
        if (!declScope->has(ident, false)) {
            poisonedNames_[declScope].insert(ident);
        }
        throw;
    }
    declaresVariable_ = isVar;
    // The written stream type may leave out a terminal the value still carries. The value is
    // the same node, so the terminal stays on it for the step that later reads the stream, and
    // is refused only when read through this name (`visitFollowedBy`). A name bound to a value
    // already known by such a name writes the same narrowed type and keeps the refusal.
    bool terminalSealed = false;
    if (gct->size() > 0 && !typedCell) {
        const GCT::node_ptr_t &initializer = gct->at(0);
        if (initializer->type() == GCT::NodeKind::CAST && initializer->annotation()) {
            Type *writtenType   = boundType(initializer->targetType());
            Type *valueType     = node != nullptr ? valueTypeOf(nodeTypeOf(node)) : nullptr;
            auto *writtenStream = asStreamType(writtenType);
            auto *valueStream   = asStreamType(valueType);
            terminalSealed = writtenStream != nullptr && writtenStream->terminalType() == nullptr &&
                             valueStream != nullptr && valueStream->terminalType() != nullptr;
        } else if (initializer->type() == GCT::NodeKind::DREF) {
            terminalSealed = isTerminalSealedName(initializer->name());
        }
        if (node != nullptr && terminalSealedValues_.contains(node)) {
            terminalSealed = true;
        }
    }
    // `let g = f<w>` where `f<w>` is not one function: the name would be bound to `f` and the
    // arguments lost.
    try {
        // A native value has nothing written to the right of the name, and neither has a cell
        // that is made with only its type.
        if (gct->size() > 0 && !typedCell) {
            if (genericDrefs_.contains(node)) {
                // `let g = id`, `let p = choose<pick: false>`: the name is a generic function
                // value, with its type parameters still open; a use of it applies them (design
                // principles 7.5). Its `with` arguments, if any, stay on the value. A template
                // generic only over resources is the open instance, the function itself, which
                // the binding holds as its value.
                node = genericValueFor(node, nullptr, gct->at(0), true);
            } else {
                rejectUnappliedBinding(node, gct->at(0));
            }
        }
    } catch (const BuildAbortException &) {
        if (!declScope->has(ident, false)) {
            poisonedNames_[declScope].insert(ident);
        }
        throw;
    }
    if (isVar && node != nullptr && isGenericFunctionList(node)) {
        // A container of generic function values is the templates it is written with: a name that
        // can be written again could hold another template later, and which one an element is
        // would no longer be known where it is applied (design principles 7.5; generics 5.4).
        diags_->of(SemanticDiag::GenericFunctionContainerAccess)
            .atOrigin(gct->origin())
            .commit(
                ident,
                "a container of generic function values is fixed where it is written: bind it "
                "once with 'let', so which template each element is stays known");
        if (!declScope->has(ident, false)) {
            poisonedNames_[declScope].insert(ident);
        }
        throw BuildAbortException();
    }
    // Design principles 3.7: the empty literal `[]` takes its element type from where it
    // stands (an annotation, a parameter, the other arm of a branch, `as`). A name bound to
    // it without one has no element type; say so here, where the type can be written. (A
    // name the compiler made for an element of a literal starts with a digit.)
    if (Type *type = node != nullptr ? valueTypeOf(nodeTypeOf(node)) : nullptr;
        type != nullptr && gct->size() > 0 && !typedCell && isUntypedArrayType(type) &&
        !ident.empty() && !std::isdigit(static_cast<unsigned char>(ident.front())) &&
        ident.front() != '$') {
        diags_->of(SemanticDiag::EmptyArrayWithoutType)
            .atOrigin(gct->at(0)->origin())
            .commit(ident);
        if (!declScope->has(ident, false)) {
            poisonedNames_[declScope].insert(ident);
        }
        throw BuildAbortException();
    }
    if (ident == GCT::kDiscardName) {
        // `let _ = e` (design principles 3.6): the value is evaluated where the statement
        // stands and dropped on purpose. No name is bound, so the statement can be repeated.
        if (node != nullptr) {
            discardedValues_.insert(node);
        }
        LEAVE("NREF");
        return node;
    }
    // `var x = e` binds x to the value of e, and an assignment rebinds the name: the environment
    // is where the name's declaration lives, and a `let` is the same binding without one.
    node_handle_t bound = node;
    bool success        = insertNode(ident, bound);
    if (success && terminalSealed) {
        terminalSealedNames_[declScope].insert(ident);
    }
    if (success && unassigned) {
        // Nothing stands for the name yet: a write gives it its first value, and a read before
        // that is not one the program can write.
        ssa_.declare(nodeScope_, ident, gct, unassignedType);
        LEAVE("NREF");
        return node;
    }
    if (success && isVar) {
        // The name stands for the value it was given: the declaration the reads take, and the entry
        // a write replaces. The type the entry keeps is the type the cell would have held, which a
        // later write enters its value as.
        Type *held = bound != nullptr ? valueTypeOf(nodeTypeOf(bound)) : nullptr;
        ssa_.declare(nodeScope_, ident, gct, GCT::variableHeldType(held, gct->declaresType()));
    }
    if (!success) {
        diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(ident);
        throw BuildAbortException();
    }
    // The source name of the value, for the readers of the graph (`std::cml` prints it, the
    // debugger and diagnostics show it). A name the compiler made (a literal's element, a
    // capture) is not source, and a node that already has a name keeps it (`let y = x` binds
    // two names to one value; the first name wins).
    if (!ident.empty() && !std::isdigit(static_cast<unsigned char>(ident.front())) &&
        ident.front() != '$') {
        auto &draft = currGraph_->transaction().edit();
        if (draft.nodeName(bound.id) == camel::core::kEmptySym) {
            draft.setNodeName(bound.id, camel::core::internSymbol(ident));
        }
    }
    if (atTopLevel() && !ident.empty() &&
        !std::isdigit(static_cast<unsigned char>(ident.front())) && ident.front() != '$') {
        // A value of the top level of the module: what the functions that use it capture. A
        // function that uses the value captures it and counts it; the plan gives the producing
        // reference back at the value's last use in its graph like any other value.
        // `topLevelValues_` is the table of the module's top-level values, by the node that binds
        // each name; the compiler's record.
        program_->topLevelValues_[bound] = {module_.get(), ident};
    }
    if (recorder_ && !isDrefNode(bound)) {
        recordDeclaration(ident, bound, gct);
    }
    LEAVE("NREF");
    return node;
}

node_handle_t Builder::callValuePartOf(node_handle_t call, uint32_t part) {
    std::vector<node_handle_t> &parts = callParts_[call];
    if (part < parts.size() && parts[part] != nullptr) {
        return parts[part];
    }
    // The part's type is the element of the call's tuple value (the pack of a function with `var`
    // parameters).
    Type *type     = nodeTypeOf(call);
    Type *partType = type;
    if (type != nullptr && type->code() == TypeCode::Tuple) {
        partType = static_cast<const TupleType *>(type)->typeAt(part);
    }
    node_handle_t node = memberReadNodeOf(call, partType, part);
    // The node reads the call's value, and that value exists from the call on, so the node belongs
    // to the call's region and not to the region the first reader happens to stand in. It was made
    // in the region being built, which for the first reader inside a branch arm is that arm: a
    // second reader in the other arm was then handed the same node by the cache above and read a
    // node that runs only when the first arm is taken. Nothing leaves a region here -- the input is
    // already outside it, and a call inside the arm keeps its node in the arm -- so a graph whose
    // reads all stood in the region of their call is unchanged.
    const uint32_t callRegion = nodeDraftOf(call)->nodeRegion(nodeIdOf(call));
    if (nodeDraftOf(node)->nodeRegion(nodeIdOf(node)) != callRegion) {
        nodeDraftOf(node)->setNodeRegion(nodeIdOf(node), callRegion);
    }
    if (parts.size() <= part) {
        parts.resize(part + 1, nullptr);
    }
    parts[part] = node;
    return node;
}

std::any Builder::visitDRefNode(const GCT::node_ptr_t &gct) {
    // A placement of a body variable: the checker filled in the call its entries take, and the
    // placement is read as that call (`GCT::Tree::placementCallOf`).
    if (const GCT::node_ptr_t call = GCT::Tree::of(gct)->placementCallOf(gct); call != nullptr) {
        return std::any(visitLinkNode(call));
    }
    std::any resolved = resolveDRefNode(gct);
    // The name of a rule's binding function is not a function value: the rule is not a `Rule`
    // until its `with` parameters are bound, and the name is what binds them (design principles
    // 7.5). So a use of it as a value is the call `name()`, whatever it was written beside: the
    // angled values of `name<value>` are taken here too (`boundWithArgs_`). Where the name is the
    // callee of a call or of a binding, the visit is left alone: the call is made there, with the
    // arguments it has.
    if (ruleBindingCallee_ || resolved.type() != typeid(node_handle_t)) {
        return resolved;
    }
    node_handle_t node = any_cast<node_handle_t>(resolved);
    if (isRuleBindingTarget(node)) {
        return ruleBindingValueOf(node, gct);
    }
    return resolved;
}

std::any Builder::resolveDRefNode(const GCT::node_ptr_t &gct) {
    // The tree the node belongs to, not the one this module builds: the body of a generic function
    // of another module is built from its own tree.
    if (const auto oper = GCT::Tree::of(gct)->operRefOf(gct); oper.has_value()) {
        // A DREF the compiler made for an operator it knows by id: the group is the built-in
        // module's, which registered it; no name of the program takes part.
        ENTER("DREF");
        genericCalleeAllowed_        = false;
        refOrigin_                   = gct->origin();
        const oper_group_ptr_t group = internalOperatorGroup(*oper);
        node_handle_t drefNode{currGraph_->addDrefNode(
            std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{group})};
        if (GCT::Tree::of(gct)->isBlockCommit(gct)) {
            // The construction, not the name: this call is the commit an edit block's lowering
            // makes, and the call's resolution gives it the two type arguments it means (the
            // function the draft was opened on, and the type the block states).
            blockCommitTargets_.insert(drefNode);
        }
        if (GCT::Tree::of(gct)->isBlockEdit(gct) && GCT::Tree::of(gct)->isReferenceWrite(gct)) {
            referenceWriteTargets_.insert(drefNode);
        }
        if (const auto *typeArgs = GCT::Tree::of(gct)->typeArgsOf(gct);
            typeArgs != nullptr && !typeArgs->empty()) {
            // The compiler stated the type arguments of the call this DREF is the callee of
            // (`commit::<F, G>` a block's lowering writes): they are handed to the resolver the way
            // a program's written `f::<T>` is, and nothing else about this path knows a name.
            // A type the compiler wrote from the position outside a generic body may name the
            // function's own type variables (the block's declaration `F`): the instance being built
            // binds them, and the resolver is given the types they stand for.
            std::vector<Type *> bound;
            bound.reserve(typeArgs->size());
            for (Type *written : *typeArgs) {
                bound.push_back(
                    camel::core::type::containsTypeVar(written)
                        ? camel::core::type::substituteTypeVars(written, typeBindings_)
                        : written);
            }
            explicitOperatorTypes_[drefNode] = std::move(bound);
        }
        registerNodeOrigin(context_, drefNode, gct, "gir.dref");
        if (recorder_) {
            std::vector<std::string> signatures;
            for (const auto &[uri, resolver] : group->resolvers()) {
                signatures.push_back(resolver->signature());
            }
            recorder_->operatorReferenced(gct->origin(), group->name(), std::move(signatures));
        }
        LEAVE("DREF");
        return drefNode;
    }
    if (const std::string written = gct->name(); written.starts_with(kBuiltinPrefix)) {
        ENTER("DREF");
        genericCalleeAllowed_   = false;
        const std::string plain = written.substr(kBuiltinPrefix.size());
        const auto entity       = context_->importModule("")->getNativeEntity(Reference(plain));
        GUARD(
            entity.has_value() && entity->isOperGroup(),
            "A built-in operator the compiler names does not exist: " + plain);
        // The rules of the group are the declarations of the built-in module without a body; the
        // declarations of it with a body are candidates of the same call. `map` is both: its group
        // holds the array rules, and the prelude declares `map` over a `Range` with a body, so a
        // comprehension over a range takes this body. What the name means where the comprehension
        // is written -- this module's `map`, an import's -- is still not read: the compiler's name
        // is the built-in module's alone.
        OperatorOverloads set;
        set.ops                                = entity->operGroup();
        const OperatorOverloads &builtinBodies = preludeOperatorOverloadsOf(plain);
        for (const auto &graph : builtinBodies.graphs) {
            set.graphs.push_back(graph);
            set.moduleOf[graph.get()] = builtinBodies.moduleOf.at(graph.get());
        }
        for (const auto &tmpl : builtinBodies.templates) {
            set.templates.push_back(tmpl);
            set.moduleOf[tmpl.get()] = builtinBodies.moduleOf.at(tmpl.get());
        }
        node_handle_t drefNode{currGraph_->addDrefNode(
            std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{set.ops})};
        if (!set.graphs.empty() || !set.templates.empty()) {
            operatorOverloads_[drefNode] = std::move(set);
        }
        registerNodeOrigin(context_, drefNode, gct, "gir.dref");
        LEAVE("DREF");
        return drefNode;
    }
    ENTER("DREF");
    // `..ts` names the rest parameter of the expansion being built: the build-time tuple of the
    // arguments left over, not a value. `indices ts`, `ts.[j]` and `..ts` read it directly; any
    // other use is StaticTupleEscapes (valueNodeOf).
    if (const RestBinding *binding = restBindingNamed(gct->name()); binding != nullptr) {
        StaticTuple tuple = binding->tuple;
        tuple.name        = binding->name;
        tuple.origin      = gct;
        LEAVE("DREF");
        return tuple;
    }
    // `n` of a `static for`: a compile-time string, not a name of the enclosing scope. A use
    // of it as a value (not as the key of `t.[n]`) becomes a constant; the `j` of `indices`
    // binds the round's integer node instead of a string. A binding of the body with the same
    // name shadows it, as an ordinary local shadows anything outside it.
    if (auto staticValue = staticValueNamed(gct->name());
        staticValue.has_value() && !nodeAt(gct->name()).has_value()) {
        if (node_handle_t valueNode = staticValueNodeNamed(gct->name())) {
            // A value written in a body the builder is in (`static for` round's `j`): its node is
            // the enclosing graph's. A use in this body is a static node of this graph, so that a
            // value the body hands on -- its exit, an operand of its own node -- is its node.
            if (!sameGraph(valueNode, currGraph_)) {
                if (const data_ptr_t constant = constantOfNode(valueNode); constant != nullptr) {
                    node_handle_t node = currGraph_->addStaticDataNode(constant);
                    rememberConstant(node, constant);
                    registerNodeOrigin(context_, node, gct, "gir.data.static.enclosing");
                    LEAVE("DREF");
                    return node;
                }
            }
            LEAVE("DREF");
            return valueNode;
        }
        const data_ptr_t text = tt::as_shared<Data>(std::make_shared<StringData>(*staticValue));
        node_handle_t node    = currGraph_->addStaticDataNode(text);
        rememberConstant(node, text);
        registerNodeOrigin(context_, node, gct, "gir.data.static.for");
        LEAVE("DREF");
        return node;
    }
    // The name as written, and the name of the module it stands for when it is one (from the
    // innermost namespace out; design principles 14.2, layers 1 and 2).
    string written = gct->name();
    // A type variable of the instance being built, written as a function (`T(x)` in `sum::<T>`),
    // is the conversion of the type it is bound to: `f32(x)` where `T = f32`. One rule with the
    // names of the types themselves, so it converts an array elementwise where they do (design
    // principles 7.1). A local name of that spelling shadows it.
    if (!nodeAt(moduleLevelName(written)).has_value()) {
        if (Type *bound = camel::core::type::findTypeBinding(typeBindings_, written)) {
            if (const char *conversion = camel::core::conversionNameOf(*bound)) {
                written = conversion;
            }
        }
    }
    if (written.find("::") != std::string::npos) {
        // `Shape::Empty`, a variant without fields: the value itself (design principles 7.3).
        EnumType *enumType = nullptr;
        size_t tag         = 0;
        if (enumVariantOfName(written, gct, enumType, tag)) {
            refOrigin_          = gct->origin();
            node_handle_t built = visitEnumConstruction(gct, enumType, tag);
            LEAVE("DREF");
            return built;
        }
    }
    const string name = moduleLevelName(written);
    // The position the name is read in, kept before the flag is cleared: in the callee position
    // a call of an `#impl` function is a call of its kernel, anywhere else the name is the
    // function value, which is the semantic body (design principles 8.8).
    const bool calleePosition = std::exchange(genericCalleeAllowed_, false);
    refOrigin_                = gct->origin();
    if (camel::core::isOverloadableOperatorGroup(written)) {
        // The block's two operator groups are the compiler's own ends of an edit block. A program
        // reaches them through `edit d from …` and through the source type's declarations; it does
        // not write the reserved group names, so a written one is refused unless the graph
        // builder marked the DREF as the call it made.
        const GCT::Tree *tree = GCT::Tree::of(gct);
        if (written == camel::core::kEditOperatorGroup ||
            written == camel::core::kCommitOperatorGroup) {
            const bool construction = written == camel::core::kEditOperatorGroup
                                          ? tree->isBlockEdit(gct)
                                          : tree->isBlockCommit(gct);
            if (!construction) {
                diags_->of(SemanticDiag::ReservedIdentifier).atOrigin(gct->origin()).commit();
                throw BuildAbortException();
            }
        }
        // An operator (`a + b` is `__add__(a, b)`): its overloads from every layer are one
        // set (design principles 14.2), not those of the first layer that has the name.
        node_handle_t drefNode = operatorDrefOf(written, gct);
        if (tree->isBlockCommit(gct)) {
            // The construction, not the name: this call is the commit an edit block's lowering
            // makes; its call resolution states the type arguments it means.
            blockCommitTargets_.insert(drefNode);
        }
        if (tree->isBlockEdit(gct) && tree->isReferenceWrite(gct)) {
            referenceWriteTargets_.insert(drefNode);
        }
        LEAVE("DREF");
        return drefNode;
    }
    // The name rows, local scopes through the prelude: read in `name_resolver.cpp`.
    ValueLookup lookup = resolveValueName(written, name, gct);
    if (lookup.form == ValueLookup::Form::Node) {
        node_handle_t node = lookup.node;
        if (node == nullptr) {
            LEAVE("DREF");
            return unassignedValueOf(name);
        }
        if (isGenericFunctionList(node) && !readingGenericFunctionContainer_) {
            // A container of generic function values has no value of its own: a template is taken
            // out of it where the index fixes which one (design principles 7.5; generics 5.4).
            diags_->of(SemanticDiag::GenericFunctionContainerAccess)
                .atOrigin(gct->origin())
                .commit(
                    name,
                    "it is a container of generic function values, which has no value of its own: "
                    "take one template out with a constant index or a static expansion");
            throw BuildAbortException();
        }
        if (!sameGraph(node, currGraph_)) {
            if (isGenericFunctionList(node)) {
                // A container of generic function values is a list of templates the compiler
                // knows, not a value a capture could hold (design principles 7.5; generics 5.4).
                diags_->of(SemanticDiag::GenericFunctionContainerAccess)
                    .atOrigin(gct->origin())
                    .commit(
                        name,
                        "a container of generic function values is a compile-time list of "
                        "templates, which a function or lambda cannot capture; take the template "
                        "out where the container is written");
                throw BuildAbortException();
            }
            // A name bound to an operator or to a set of overloads has no value that a
            // capture could hold (it was captured as a port of type void, and the call of
            // it then failed with "Function of type 'void' cannot be called").
            rejectNameWithoutValue(node, name, gct);
            // A value can only be captured from a graph that encloses this one. A rest function
            // expanded at a call in another module is built in that caller's graph, so a name that
            // is a value of the function's own module has no path to it unless it is a value of
            // the module's top level: a top-level value is captured through the unit's top graph
            // and the program root's copy of it, whichever unit's graph names it. Say so instead
            // of asserting.
            bool enclosed = false;
            for (compile_graph_ptr_t outer = currGraph_; outer != nullptr && !enclosed;
                 outer                     = outer->outerGraph()) {
                enclosed = outer.get() == nodeGraphOf(node);
            }
            if (!enclosed && isTopLevelGraph(nodeGraphOf(node))) {
                // The node is a value of a unit's top level or of the root: the capture port the
                // walk makes resolves through the top graphs to the root's copy at the splice. A
                // default is evaluated in the program's detached defaults graph: a top-level
                // value it names is read there through a capture port of that graph, as a
                // declaration check's body reads one.
                enclosed = true;
            }
            if (!enclosed) {
                diags_->of(SemanticDiag::RestFunctionNeedsExpansion)
                    .atOrigin(gct->origin())
                    .commit(
                        captureNameOf(node, name),
                        "its body names a value of its own module, which a call in another "
                        "module cannot reach; a rest function expanded at a foreign call may "
                        "only name functions and its own arguments");
                throw BuildAbortException();
            }
            node = captureInto(currGraph_, node, name);
        }
        if (recorder_ && !isDrefNode(node)) {
            recorder_->valueReferenced(
                gct->origin(),
                name,
                declarationOf(name),
                valueTypeOf(nodeTypeOf(node)));
        }
        LEAVE("DREF");
        return node;
    }
    // A name a body-less `from` declaration and a declaration with a body both write is one
    // overload set (design principles 9.4): the rules of its operator group and the functions
    // its body declarations make are the candidates of one call. They were two pools, and the
    // lookup kept the one it found first -- a declaration with a body hid the operator group of
    // the same name, so a call only the declaration took found no function at all. The DREF is
    // the group, and what the program declares under the name is resolved beside it
    // (`operatorOverloads_`), which is how an operator of the program is resolved already.
    // A name a nested scope declares is that scope's before it is the module's or an import's
    // (design principles 14.2: local, then own module, then imported by name, then what comes
    // along unasked). The overload set is the answer the module and the imported layers give, so
    // it is asked only where no scope inside the module has the name: a function of a body named
    // like an operator (`func add`, returned by its name) is that function, not the operator.
    if (lookup.form == ValueLookup::Form::Overloads) {
        node_handle_t drefNode;
        if (lookup.overloads->ops != nullptr) {
            drefNode = currGraph_->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                    lookup.overloads->ops});
        } else {
            // A name whose ordinary functions and resource-only templates make one overload set
            // has no rule group to carry it. The DREF names the functions as a set; the templates
            // stay in `operatorOverloads_`, where a call reads them beside the functions, the
            // same way it reads a group's rules there.
            auto graphs = std::make_shared<graph_vec_t>(lookup.overloads->graphs);
            drefNode    = currGraph_->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{graphs});
        }
        registerNodeOrigin(context_, drefNode, gct, "gir.dref");
        operatorOverloads_[drefNode] = std::move(*lookup.overloads);
        LEAVE("DREF");
        return drefNode;
    }
    auto &graph = currGraph_;
    if (lookup.form == ValueLookup::Form::Generic) {
        // The name of a generic function stands for a template, which has no graph. Called,
        // the arguments choose the instance; anywhere else a function is expected the
        // position does (design principles 7.5; genericValueFor), and until then the name
        // is this marker node.
        node_handle_t drefNode = graph->addDrefNode(
            std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                std::make_shared<graph_set_t>()});
        genericDrefs_[drefNode] = lookup.generic;
        registerNodeOrigin(context_, drefNode, gct, "gir.dref.generic");
        if (recorder_) {
            recorder_->genericReferenced(gct->origin(), name, lookup.generic->func->origin());
        }
        LEAVE("DREF");
        return drefNode;
    }
    if (lookup.form == ValueLookup::Form::Decorated) {
        node_handle_t drefNode = graph->addDrefNode(
            std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{lookup.decorated});
        registerNodeOrigin(context_, drefNode, gct, "gir.dref.decorated");
        if (recorder_) {
            reportFunctionReference(recorder_, gct, name, graphsAt(name));
        }
        LEAVE("DREF");
        return drefNode;
    }
    if (lookup.form == ValueLookup::Form::Graphs) {
        auto graphs = lookup.graphs;
        if (!graphs->empty()) {
            // An `#impl` function called directly is a call of its kernel (design principles
            // 8.8): the operator path makes one OPER node, and the body stays the semantic
            // function for whatever asks to look inside. Anywhere but the callee position the
            // name is the function value, which is the body graph (a pass differentiating,
            // fusing or exporting sees the semantics, not the kernel).
            if (calleePosition && !insideImplBody()) {
                if (std::optional<ImplKernel> kernel = implKernelOf(graphs); kernel.has_value()) {
                    node_handle_t drefNode{graph->addDrefNode(
                        std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                            kernel->group})};
                    registerNodeOrigin(context_, drefNode, gct, "gir.dref.impl");
                    LEAVE("DREF");
                    return drefNode;
                }
            }
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{graphs})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref");
            if (recorder_) {
                reportFunctionReference(recorder_, gct, name, graphs);
            }
            LEAVE("DREF");
            return drefNode;
        }
    }
    if (lookup.form == ValueLookup::Form::Native) {
        // A body-less declaration of this module stands for the operator group it made, and a
        // name the C++ module it declares brings (its constants among them) is this module's own
        // too, looked up before what an import brings under the same name (design principles
        // 14.1; rule 1: the `.cml` and the `.cmo` are one module).
        if (lookup.native.isOperGroup()) {
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                    lookup.native.operGroup()})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref.native");
            LEAVE("DREF");
            return drefNode;
        }
        if (lookup.native.isValue()) {
            // A constant: the constant itself, as if it were written here as a literal
            // (`math::pi` is where it is declared; design principles 14.1).
            const GCT::node_ptr_t literal = tree_->makeData(lookup.native.value());
            literal->setOrigin(gct->origin());
            node_handle_t node = visitDataNode(literal);
            if (recorder_) {
                recorder_->valueReferenced(
                    gct->origin(),
                    name,
                    camel::source::kInvalidOriginId,
                    valueTypeOf(nodeTypeOf(node)));
            }
            LEAVE("DREF");
            return node;
        }
    }
    // What the rows below the scopes answered (`name_layers.h` has them in one list): the
    // resolver read them in that order and recorded which row answered.
    const bool importedName                              = lookup.importedName;
    const std::optional<camel::core::module::entity> opt = lookup.entity;
    const bool builtinLayer                              = lookup.builtinLayer;
    if (importedName && lookup.form == ValueLookup::Form::Opened) {
        // A name of this module, opened by a `using namespace` of one of its namespaces.
        GCT::node_ptr_t resolved = tree_->makeDRef(lookup.openedName);
        resolved->setOrigin(gct->origin());
        LEAVE("DREF");
        return visitDRefNode(resolved);
    }
    if (importedName) {
        // An import of this name does not imply that the imported module exported it.
        if (!opt.has_value()) {
            // A name the compiler writes for an operator is not a name of the program: `a @= b`
            // is the link `__assn_mat__(a, b)` (operator_names.h), and the built-in layer holds
            // one group per overloadable form, empty when no built-in type has that operator --
            // `@` is the tensor module's, so this module has none beside it (design principles
            // 6.2: a compound assignment follows its plain operator, nothing else). Resolving the
            // name to that group lets the operator answer for itself: no overload for these
            // operand types, naming the symbol the program wrote. Reported as an import instead,
            // it named a word no program can write and asked the reader to check an import it
            // never made.
            if (context_ != nullptr && camel::core::operatorSymbolOf(name) != nullptr) {
                if (oper_group_ptr_t group = builtinOperatorGroupNamed(name); group != nullptr) {
                    node_handle_t drefNode{graph->addDrefNode(
                        std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{group})};
                    registerNodeOrigin(context_, drefNode, gct, "gir.dref.builtin");
                    LEAVE("DREF");
                    return drefNode;
                }
            }
            // A pass whose declaration states what it touches (`uses var driver`) is a value like
            // any other: the operator it answers on is the general pass call, which has no clause
            // of its own, and the declaration's clause is what that operator's type publishes
            // (`declareNativeOperator`, builder_modules.cpp). So this name is not refused here; a
            // name the module does not export still is.
            diags_->of(SemanticDiag::ImportNameNotExported).atOrigin(gct->origin()).commit(name);
            throw BuildAbortException();
        }
        const auto &e = opt.value();
        // The layer's own name as one call's set: a module exports a body-less `from` declaration
        // of a name and a declaration of the same name with a body as ONE entity (design
        // principles 9.4), so this call site takes both halves of it. The layers are not
        // merged: what a layer below declares under the same spelling is not a candidate beside
        // this layer's name (14.2), and the built-in layer is one name of two places
        // (`builtinLayerNamed`).
        //
        // The one exception 10.2 states one sentence later is an operator's overloads, which are
        // one set across the layers (`name_layers.h` writes that step down as `EveryImport`), and
        // it applies here too: a name a module exports with a body while the built-in layer holds
        // the `from` group of the same spelling is one name, not two. Taking this layer alone let a
        // module's own `map` answer `xs->map<f>` with its `(s: T..) => U..` form and refuse an
        // `int[]`, although the array's `map` is the group's rule and the prelude declares a body
        // over a `Range` beside it (`builtinLayerNamed` gathers exactly those three: this layer's
        // forms, the prelude's declarations of the name, the built-in module's group -- and nothing
        // of the module the call is written in).
        std::optional<OperatorOverloads> oneLayer =
            builtinLayer ? builtinLayerNamed(name, e) : overloadsOfLayer(e);
        if (!oneLayer.has_value() && builtinLayer) {
            // The assembled set is one of the forms alone: a name of the built-in layer that has
            // no rules at all (`to_array`) is an ordinary function, and one with rules and no
            // function (`__add__`) is a group.
            oneLayer = overloadsOfLayer(e);
        }
        // An `#impl` function is not one of those halves, and the join is not for it. Its direct
        // call is the kernel of the module that tagged it (design principles 8.8), and that is a
        // property of the function rather than of a signature: a set resolves a call to the body
        // it carries, so putting this layer's body into the built-in layer's group would replace
        // the kernel the program named with the body it wrote beside it. The shape is
        // `impl_cross_module_disagreement_lib`: it exports `#impl(sub_kernel) func add(a, b)`, and
        // the built-in layer holds a group of the same spelling -- the prelude's
        // `from 'std:coll/set_add' export func add::<T>(s: Set<T>)`, whose one rule the built-in
        // group named `add` holds. Joined, the direct call `add(19, 23)` answered with the body's
        // `a + b` (42) instead of the tagged kernel's `a - b` (-4), on all four back ends.
        const bool implBody =
            !camel::core::module::detail::EntityAccess::isDecoratedGraph(e) &&
            camel::core::module::detail::EntityAccess::isGraphSet(e) &&
            implKernelOf(asCompileGraphSet(camel::core::module::detail::EntityAccess::graphSet(e)))
                .has_value();
        if (!oneLayer.has_value() && !implBody) {
            // This layer's name carries a body and the built-in layer holds a group under the same
            // spelling: the two halves of one name, so the set is the built-in layer's own
            // (`builtinLayerNamed`) rather than this layer's alone.
            oneLayer = builtinLayerNamed(name, e);
        }
        if (oneLayer.has_value()) {
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{oneLayer->ops})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref");
            operatorOverloads_[drefNode] = std::move(*oneLayer);
            LEAVE("DREF");
            return drefNode;
        }
        if (e.isValue()) {
            // A constant a C++ module exports (`math::pi`; design principles 14.1): the
            // constant itself, here, as the same value written as a literal would be. It has
            // no node on the root graph and needs no capture.
            const GCT::node_ptr_t literal = tree_->makeData(e.value());
            literal->setOrigin(gct->origin());
            node_handle_t node = visitDataNode(literal);
            if (recorder_) {
                recorder_->valueReferenced(
                    gct->origin(),
                    name,
                    camel::source::kInvalidOriginId,
                    valueTypeOf(nodeTypeOf(node)));
            }
            LEAVE("DREF");
            return node;
        }
        if (camel::core::module::detail::EntityAccess::isNode(e)) {
            // A value exported by another module: a node of the root graph (design principles
            // 14.1), used like a value of this module's top level: on the root graph itself,
            // through a capture port in a function.
            node_handle_t node = exportedValueNode(
                *static_cast<ExportedValue *>(camel::core::module::detail::EntityAccess::node(e)));
            if (isDrefNode(node)) {
                // A name bound to a set of overloads or to an operator has no value of its own.
                rejectNameWithoutValue(node, name, gct);
            }
            node = captureInto(currGraph_, node, name);
            if (recorder_) {
                recorder_->valueReferenced(
                    gct->origin(),
                    name,
                    camel::source::kInvalidOriginId,
                    valueTypeOf(nodeTypeOf(node)));
            }
            LEAVE("DREF");
            return node;
        } else if (camel::core::module::detail::EntityAccess::isGenericTemplate(e)) {
            // A generic function of another module: like a local one it is a marker until a
            // call or the position it stands in chooses the instance, which is built in this
            // module (instantiateGeneric). A name the other module declares as several generic
            // functions brings all of them, and a call takes the one its arguments fit.
            node_handle_t drefNode = graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                    std::make_shared<graph_set_t>()});
            genericDrefs_[drefNode] =
                generic_ref_t(std::make_shared<GenericGroup>(girTemplatesOfEntity(e)));
            registerNodeOrigin(context_, drefNode, gct, "gir.dref.generic");
            LEAVE("DREF");
            return drefNode;
        } else if (camel::core::module::detail::EntityAccess::isGraphSet(e)) {
            auto graphs = asCompileGraphSet(camel::core::module::detail::EntityAccess::graphSet(e));
            // A direct call of an imported `#impl` function is a call of its kernel too (the
            // kernels are the same compile graphs in this program): the exported function is
            // the kernel's name for callers, while its value stays the semantic body.
            if (calleePosition && !insideImplBody()) {
                if (std::optional<ImplKernel> kernel = implKernelOf(graphs); kernel.has_value()) {
                    node_handle_t drefNode{graph->addDrefNode(
                        std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                            kernel->group})};
                    registerNodeOrigin(context_, drefNode, gct, "gir.dref.impl");
                    LEAVE("DREF");
                    return drefNode;
                }
            }
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{graphs})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref");
            if (recorder_) {
                reportFunctionReference(recorder_, gct, name, graphs);
            }
            LEAVE("DREF");
            return drefNode;
        } else if (e.isOperGroup()) {
            auto ops = e.operGroup();
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{ops})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref");
            if (recorder_) {
                std::vector<std::string> signatures;
                for (const auto &[uri, resolver] : ops->resolvers()) {
                    signatures.push_back(resolver->signature());
                }
                recorder_->operatorReferenced(gct->origin(), name, std::move(signatures));
            }
            LEAVE("DREF");
            return drefNode;
        } else if (camel::core::module::detail::EntityAccess::isDecoratedGraph(e)) {
            auto decorated =
                asCompileGraph(camel::core::module::detail::EntityAccess::decoratedGraph(e));
            node_handle_t drefNode{graph->addDrefNode(
                std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{decorated})};
            registerNodeOrigin(context_, drefNode, gct, "gir.dref.decorated");
            if (recorder_) {
                recorder_->functionReferenced(gct->origin(), name, {});
            }
            LEAVE("DREF");
            return drefNode;
        }
    }
    if (isPoisonedName(name)) {
        throw BuildAbortException();
    }
    // A name used as a value that is a tag. A tag keeps the name it is written with and does not
    // enter the value namespace (design principles 9.2), so a
    // tag and a value of one name may coexist and the tag is reached only through `#`. Saying that
    // beats telling the writer to check that a name the program declares is declared.
    if (tagNamed(name).has_value()) {
        diags_->of(SemanticDiag::TagNameAsValue).atOrigin(gct->origin()).commit(name);
        throw BuildAbortException();
    }
    diags_->of(SemanticDiag::UnresolvedReference).atOrigin(gct->origin()).commit(name);
    throw BuildAbortException();
}

bool Builder::valueNameExists(const std::string &written, const GCT::node_ptr_t &gct) {
    if (written.starts_with(kBuiltinPrefix)) {
        return true;
    }
    if (camel::core::isOverloadableOperatorGroup(written) || isOperatorName(written)) {
        // The operator group exists even if no overload takes these operands; a call picks
        // an overload, and its diagnostic belongs to the code that is built.
        return true;
    }
    const std::string name = moduleLevelName(written);
    if (nodeAt(name).has_value() || genericAt(name).has_value() || graphsAt(name).has_value() ||
        decoratedGraphAt(name).has_value()) {
        return true;
    }
    if (const camel::compile::name::ModuleNames *names = currentNames();
        names != nullptr && names->hasValue(name)) {
        // A value of the module's top level that has not been built yet: the name is the
        // module's own and `buildTopLevelValueNamed` builds it on demand, wherever it is
        // written (program.cpp, "the top level of a module does not depend on the order it is
        // written"). A body read ahead of that build must see it.
        return true;
    }
    if (written.find("::") != std::string::npos) {
        // A qualified name: a variant of an enum or a name of an imported module. Their
        // resolution needs the type or the module, which the build of the selected case
        // does; for a case that is not selected the name is at least qualified.
        return true;
    }
    if (const ModuleUnit *unit = currentModuleUnit();
        unit != nullptr && unit->nativeOperatorGroups.contains(name)) {
        // A body-less declaration of this module that it does not export (a private kernel): a
        // case that is not selected must see it as the selected case does.
        return true;
    }
    if (module_ != nullptr) {
        // A body-less declaration of this module: a name the module itself declared for a
        // native operator (step 1). `visitDRefNode` looks it up here, before what
        // an import brings under the same name; a name in a `case` that is not selected must
        // see the same names, or the case would resolve differently once it is selected.
        for (const std::string &candidate : {name, written}) {
            auto native = module_->getNativeEntity(Reference(candidate));
            if (native.has_value() && native->isOperGroup()) {
                return true;
            }
        }
    }
    // Whether an import row holds the name is the name table's reading of the imported modules'
    // export sets; the rows themselves are read in `name_resolver.cpp` when the name is built.
    if (!isOperatorName(written) &&
        program_->nameTable_.importedRow(*module_, NameRow::ImportedByName, written, false)
                .status == camel::compile::name::RowResult::Status::Held) {
        return true;
    }
    if (program_->nameTable_
            .importedRow(*module_, NameRow::EveryImport, written, isOperatorName(written))
            .status == camel::compile::name::RowResult::Status::Held) {
        return true;
    }
    if (throughUsing(written, gct)) {
        return true;
    }
    if (program_->nameTable_.importedRow(*module_, NameRow::AmbientImport, written, false).status ==
        camel::compile::name::RowResult::Status::Held) {
        return true;
    }
    // The last layer is also the prelude's own exports (`preludeEntity`, design principles 14.2),
    // which the two questions above do not reach: they ask what a module imports, not what the
    // built-in module's declaration file exports. A generic template's body is asked this question
    // at its declaration, before any instance is built, so without this the two readers of one
    // name disagree -- `to_array` resolves in a body that is built (`resolveDRefNode`) and is
    // reported unresolved in a body that is checked (`stdlib/random.cml`, `uniform::<T>`).
    return preludeEntity(name).has_value();
}

node_handle_t Builder::visitCastNode(const GCT::node_ptr_t &gct) {
    ENTER("CAST");
    // A type written as `typeof e` (`let a: typeof(f()) = g()`, `x as typeof(f)`) is inferred
    // before anything is built with it, so that the expected type a literal takes is the inferred
    // one, and so that `e` is not evaluated by being written there (design principles 7.4).
    Type *written       = gct->targetType();
    const bool inferred = GCT::isTypeOfPlaceholder(written);
    if (inferred) {
        written = resolveTypeNode(written, gct);
    }
    // A cast whose target the type-checking stage recorded takes it from the record; the
    // stage also states what the value written in the cast stands in. The stage records a
    // target written as a concrete type only: a target written with a type variable or
    // `typeof` is the written form the builder itself resolves (a literal converted to T
    // is converted when the instance gives T), so that answer is not read from the record.
    const bool recordedTarget = !inferred && written != nullptr && !containsTypeVar(written);
    if (recordedTarget) {
        if (Type *recorded = typedTypeOf(gct); recorded != nullptr) {
            written = recorded;
        }
    }
    if (const StaticErrorType *failure = findStaticErrorType(boundType(written));
        failure != nullptr) {
        // The cast's target is a type expression whose body failed for the types and values this
        // instance gives it (reference/types.cn.md 8.3), whether the stage recorded the type or
        // the tree resolves it here: the failure is reported before the value takes the type.
        reportStaticError(failure, gct->origin());
    }
    Type *operandExpected = gct->size() > 0 ? typedExpectedOf(gct->at(0)) : nullptr;
    ExpectedValueScope expectedScope(
        expectedValueType_,
        operandExpected != nullptr ? operandExpected : boundType(written));
    if (const auto &operand = gct->at(0);
        operand->type() == GCT::NodeKind::DATA && (inferred || containsTypeVar(written)) &&
        asTagged(written) == nullptr && asCollectionTypeOrPrototype(written) == nullptr) {
        // A literal converted to a type written with a type variable (`let zero: T = 0`,
        // `0 as T`). The GCT converts a literal to a concrete type itself; here the type is
        // only known now, so the same conversion is applied now.
        const data_ptr_t &data = operand->data();
        Type *targetType       = boundType(written);
        const bool literal =
            !isComposite(data->type()->code()) || tt::as_shared<CompositeData>(data)->resolved();
        const CastSafety safety = targetType != nullptr ? targetType->castSafetyFrom(data->type())
                                                        : CastSafety::Forbidden;
        // A literal whose position is the target type itself (an annotated literal, `let zero:
        // T = 0`) takes that type exactly, from the value it was written as. A written conversion
        // (`0 as T`, `5 as float`) is the conversion of section 4 and is built as a CAST below, so
        // a value the target cannot hold is the run-time fault of section 4, warned about and
        // left to run time (section 6).
        if (literal && (gct->annotation() || safety == CastSafety::Safe)) {
            data_ptr_t converted;
            // A numeric literal takes the type the instantiation gives it, exactly (`let zero:
            // T = 0` with `T = float` is 0.0), including into a float from an integer (design
            // principles 7.1).
            const literal::Value *exact = literalValueOfGct(operand);
            if (exact != nullptr && targetType != nullptr &&
                literal::kindEnters(*exact, targetType)) {
                const auto data = exact->toData(targetType);
                if (!data.has_value()) {
                    rejectLiteralValue(*exact, targetType, operand);
                }
                converted = *data;
            } else {
                converted = data->convertTo(targetType);
            }
            if (!converted) {
                rejectLiteralData(data, targetType, gct->origin(), gct->at(0));
            }
            node_handle_t node = currGraph_->addStaticDataNode(converted);
            rememberConstant(node, converted);

            registerNodeOrigin(context_, node, gct, "gir.data");
            LEAVE("CAST");
            return node;
        }
    }
    // The declared type is a type expression like any other position (design principles 7.6): a
    // `typeof` written in it is resolved here, without evaluating the expression it names. The
    // stage's record is the type as it wrote it where the body is written, so the type variables
    // and the named extents of the instance are replaced in it as in a type read from the tree
    // (`boundType`): `int[n]` under `constas n` is the array of the length the instance's value
    // gives.
    Type *targetType = recordedTarget ? typedTypeOf(gct) : nullptr;
    if (targetType != nullptr) {
        targetType = boundType(targetType);
    } else {
        targetType = resolveTypeNode(boundType(written), gct);
    }
    if (targetType != nullptr && targetType->code() == TypeCode::TypeFunc &&
        static_cast<TypeFunctionType *>(targetType)->functionValue()) {
        // A generic function type (`type Pass = <F>(f: F) => F!`) is the type a generic
        // function name has as a value: the name keeps its type parameters, and the position
        // gives only the type they must produce (design principles 7.5).
        node_handle_t node = valueNodeOf(visit(gct->at(0)));
        if (genericDrefs_.contains(node)) {
            node = genericValueFor(node, targetType, gct->at(0));
        } else {
            node = functionValueOf(node, gct->at(0));
            rejectNameWithoutValue(node, "the name", gct->at(0));
        }
        Type *actual = valueTypeOf(nodeTypeOf(node));
        if (actual == nullptr || (!sameTypeWithUnwrittenResources(targetType, actual) &&
                                  !targetType->assignableFrom(actual))) {
            diags_->of(SemanticDiag::DynamicCastForbidden)
                .atOrigin(gct->origin())
                .commit(
                    actual != nullptr ? actual->toString() : std::string("no value"),
                    targetType->toString());
            throw BuildAbortException();
        }
        LEAVE("CAST");
        return node;
    }
    if (targetType != nullptr && targetType->code() == TypeCode::Function) {
        // A function type written for a function: it says which function a name stands for
        // (the instance of a generic function, one of several overloads, a partial
        // application), and it must be the type of any other value. Nothing is converted.
        auto *wanted       = tt::as_ptr<FunctionType>(targetType);
        node_handle_t node = valueNodeOf(visit(gct->at(0)));
        if (genericDrefs_.contains(node)) {
            node = genericValueFor(node, wanted, gct->at(0));
        } else if (isDrefNode(node)) {
            node_handle_t chosen{};
            if (boundWithArgs_.contains(node)) {
                chosen = partialApplicationOf(node, gct->at(0));
            }
            if (chosen == nullptr) {
                chosen = overloadValueFor(node, wanted, gct->at(0));
            }
            if (chosen == nullptr) {
                // The annotation's type leaves out trailing parameters the declaration does not
                // default: the record names the parameter it cannot fill.
                rejectFillWithoutDefault(gct->at(0));
            }
            node = chosen != nullptr ? chosen : functionValueOf(node, gct->at(0));
            rejectNameWithoutValue(node, "the name", gct->at(0));
        } else {
            node = functionValueOf(node, gct->at(0));
        }
        Type *actual       = valueTypeOf(nodeTypeOf(node));
        Type *declaredType = targetType;
        // The components other than the resource clause are judged here. A written clause is
        // judged once every body has settled, so a function value whose resources come through
        // another body is not compared before that body has been measured.
        const bool deferResources = annotationWritesResources(targetType);
        Type *comparedType        = deferResources ? withoutResourceClause(targetType) : targetType;
        if (!sameTypeWithUnwrittenResources(comparedType, actual) &&
            !comparedType->assignableFrom(actual)) {
            diags_->of(SemanticDiag::DynamicCastForbidden)
                .atOrigin(gct->origin())
                .commit(actual->toString(), declaredType->toString());
            throw BuildAbortException();
        }
        if (deferResources) {
            // A written clause is the type the name carries. Where the value's own type is open
            // in a position (a named function's inferred resources, a parameter's open callback)
            // the annotation's clause fixes it at that position; where both name resources the
            // position takes the union, as a parameter's type does at a call. The value keeps its
            // own measured type for the check below, and the name carries the type the annotation
            // wrote.
            node_handle_t sourceNode = node;
            FunctionType *carrying   = declaredType->code() == TypeCode::Function
                                           ? tt::as_ptr<FunctionType>(declaredType)
                                           : nullptr;
            if (carrying != nullptr && actual != nullptr && actual->code() == TypeCode::Function) {
                const auto declaredResources = carrying->resources();
                const auto actualResources   = tt::as_ptr<FunctionType>(actual)->resources();
                auto adopted                 = declaredResources;
                if (declaredResources.mode == camel::core::sem::ResourceSignature::Mode::Generic) {
                    if (actualResources.mode ==
                        camel::core::sem::ResourceSignature::Mode::Concrete) {
                        adopted = actualResources;
                    }
                } else if (
                    !declaredResources.pure() &&
                    actualResources.mode == camel::core::sem::ResourceSignature::Mode::Concrete) {
                    adopted = camel::core::sem::both(declaredResources, actualResources);
                }
                carrying = carrying->withResources(adopted);
            }
            if (carrying != nullptr && actual != nullptr && !carrying->equals(actual)) {
                const node_handle_t entered = node;
                node = enterNodeOf(node, carrying, gct);
                // The name's type is an entering of the value, not a second value: a call through
                // the name still reads the template the value was made from.
                if (const auto origin = genericTemplateValueOrigins_.find(entered);
                    origin != genericTemplateValueOrigins_.end()) {
                    genericTemplateValueOrigins_[node] = origin->second;
                }
            }
            pendingAnnotationResources_.push_back({gct->origin(), sourceNode, declaredType, true});
        }
        LEAVE("CAST");
        return node;
    }
    // A collection type written with a type variable is only checked now that it is replaced.
    rejectInvalidCollectionKey(targetType, gct);
    node_handle_t valueNode{};
    if (TupleType *tagged = asTagged(targetType);
        tagged != nullptr && gct->at(0)->type() == GCT::NodeKind::DATA) {
        // A literal put into `T?` / `T!`: it is first the literal of the payload type, by the
        // rule for any annotated literal (`let x: float? = 1`); `null` stays `null`.
        data_ptr_t data = gct->at(0)->data();
        const bool literal =
            !isComposite(data->type()->code()) || tt::as_shared<CompositeData>(data)->resolved();
        Type *payload = tagged->payloadType();
        if (literal && data->type()->code() != TypeCode::Void && !payload->equals(data->type()) &&
            (gct->annotation() || payload->castSafetyFrom(data->type()) == CastSafety::Safe)) {
            if (data_ptr_t converted = data->convertTo(payload)) {
                valueNode = currGraph_->addStaticDataNode(converted);
                rememberConstant(valueNode, converted);
                registerNodeOrigin(context_, valueNode, gct->at(0), "gir.data");
            } else if (
                const std::string notFit = literalNotFitReason(data, payload); !notFit.empty()) {
                rejectLiteralData(data, payload, gct->origin(), gct->at(0));
            }
        }
    }
    if (valueNode == nullptr) {
        valueNode = valueNodeOf(visit(gct->at(0)));
    }
    GUARD(valueNode != nullptr, "Cast node value is null.");
    Type *sourceType = nodeTypeOf(valueNode);
    if (valueTypeOf(sourceType)->code() == TypeCode::Never) {
        // A value of `never` never exists (design principles 3.6): the position takes the node as
        // it stands, because there is nothing to convert -- and nothing that could fail to be
        // what the position asks for. A tagged position is no exception:
        // `never` is the bottom type and enters any
        // expected position without a conversion, tag or no tag, so a CAST is not built for it
        // here either.
        LEAVE("CAST");
        return valueNode;
    }
    if (targetType->code() == TypeCode::Array && asTagged(targetType) == nullptr) {
        // `T[..]` includes rank zero, which is the element itself (design principles 7.4): a value
        // of that element's type is the value the position names -- the same value, not an array
        // holding it. Nothing is converted, and the value keeps the element type: the type has no
        // separate rank-zero array, and a CAST node typed `T[..]` would say the value is an array
        // the run cannot read (`T[]` states one dimension and is not this case; rankZeroType()
        // answers nullptr for it).
        Type *rankZero = tt::as_ptr<ArrayType>(targetType)->rankZeroType();
        if (rankZero != nullptr && rankZero->assignableFrom(valueTypeOf(sourceType))) {
            LEAVE("CAST");
            return valueNode;
        }
    }
    if (gct->annotation() && asTagged(targetType) == nullptr) {
        // The type a declaration is written with (`let x: T = e`; GCT Builder::declaredValue):
        // `e` must already have it. A value of that very type passes as it is (converting a
        // value to its own type does nothing, design principles 7.1); one of a type the
        // declared type accepts is cast to it, so that the name has the declared type; any
        // other is refused, as numbers are not converted implicitly (design principles 7.1).
        Type *have         = valueTypeOf(sourceType);
        Type *declaredType = targetType;
        // The components other than the resource clause are judged here. A written clause is
        // judged once every body has settled, so a value whose resources come through another
        // body is not compared before that body has been measured.
        const bool deferResources = annotationWritesResources(targetType);
        Type *comparedType        = deferResources ? withoutResourceClause(targetType) : targetType;
        const auto deferResourceCheck = [&]() {
            if (deferResources) {
                pendingAnnotationResources_.push_back(
                    {gct->origin(), valueNode, declaredType, false});
            }
        };
        if (sameTypeWithUnwrittenResources(comparedType, have)) {
            deferResourceCheck();
            LEAVE("CAST");
            return valueNode;
        }
        // A stream annotation that only leaves out the terminal the graph still carries names
        // the same stream: the elements, the resources and the delivery are unchanged. The
        // annotation is how the type is written, not a value of its own, so the name takes the
        // value as it is; a read of the erased terminal through the name is refused where it is
        // asked for (visitFollowedBy), and every later step reads the terminal the stream has.
        auto *targetStream = asStreamType(comparedType);
        auto *haveStream   = asStreamType(have);
        if (targetStream != nullptr && haveStream != nullptr &&
            targetStream->terminalType() == nullptr) {
            StreamType *narrowed = narrowStreamByDeclaration(targetStream, haveStream);
            if (narrowed != nullptr && sameTypeWithUnwrittenResources(narrowed, haveStream)) {
                deferResourceCheck();
                LEAVE("CAST");
                return valueNode;
            }
        }
        if (!comparedType->assignableFrom(have)) {
            // An unnamed struct value whose fields are the declared type's fields, by name
            // but in another order, is copied into the declared type (design principles 7.2);
            // a value of another named type never is (`as` is written where it is made).
            bool converted = false;
            if (comparedType->code() == TypeCode::Struct && have->code() == TypeCode::Struct) {
                auto *targetStruct = tt::as_ptr<StructType>(comparedType);
                auto *haveStruct   = tt::as_ptr<StructType>(have);
                if (targetStruct != nullptr && haveStruct != nullptr && targetStruct->named() &&
                    !haveStruct->named()) {
                    if (node_handle_t copied = convertStructValue(valueNode, targetStruct, gct);
                        copied != nullptr) {
                        valueNode = copied;
                        converted = true;
                    }
                }
            }
            if (!converted) {
                // The value may still be a literal the position converts element by element: a
                // composite literal whose field is `T[..]` becomes the rank-zero value of the
                // element there (design principles 7.4), and a position converts its literal in
                // one place (`Builder::coerceTo`). Refusing here would refuse a value the
                // declaration itself makes, so the position is asked first.
                if (node_handle_t entered = coerceTo(valueNode, comparedType, gct->at(0));
                    entered != nullptr) {
                    LEAVE("CAST");
                    return entered;
                }
                diags_->of(SemanticDiag::DeclaredTypeMismatch)
                    .atOrigin(gct->origin())
                    .commit(have->toString(), declaredType->toString());
                throw BuildAbortException();
            }
        }
        deferResourceCheck();
    }
    if (asTagged(targetType) != nullptr &&
        targetType->castSafetyFrom(sourceType) != CastSafety::Safe) {
        // Several levels at once (`let x: int?! = 5`): one CAST per level.
        if (node_handle_t entered = coerceTo(valueNode, targetType, gct)) {
            LEAVE("CAST");
            return entered;
        }
    }
    // Safe conversions always; an Unsafe one into a module type or an array, which then check the
    // value when the conversion runs (Type::castSlotFrom: an array checks its shape), or into a
    // scalar type by the reviewed conversion table (`T(x)` and `x as T` are one rule:
    // docs/design/operators/integers, section 4), which checks the value when it runs too.
    // A cast the table forbids (a number to a bool, a complex number by `as`) stays refused.
    //
    // `x as T[]` over a stream of `T` is the conversion that says the positions of the stream are
    // a value here, taken as they come (repetition 2.1, streams 1): no such value exists until the
    // rounds make it, so the graph builds the repetition that fills the array -- an EACH over the
    // stream whose body is the element itself. The array is the node's value type, which is what
    // states the delivery; the elements are converted by the run, not by this cast.
    if (targetType->code() == TypeCode::Array && asTagged(targetType) == nullptr &&
        valueTypeOf(sourceType)->code() == TypeCode::Stream) {
        Type *element = tt::as_ptr<StreamType>(valueTypeOf(sourceType))->elemType();
        Type *wanted  = tt::as_ptr<ArrayType>(targetType)->elemType();
        if (element != nullptr && wanted != nullptr && element->equals(valueTypeOf(wanted))) {
            node_handle_t eachNode = buildEachValue(gct, valueNode, wanted);
            LEAVE("CAST");
            return eachNode;
        }
    }
    // An explicit conversion to the type the value already has is the value itself (design
    // principles 7.1): the written type gives the position its expected type and adds no node of
    // its own. In particular, `s as T[]` fixes the expected array type for the repetition written
    // there; it is not a conversion the repetition's delivery has to go through.
    if (targetType->equals(valueTypeOf(sourceType))) {
        LEAVE("CAST");
        return valueNode;
    }
    const CastSafety safety = targetType->castSafetyFrom(sourceType);
    if (safety != CastSafety::Safe &&
        !(safety == CastSafety::Unsafe &&
          (targetType->isOtherType() || targetType->code() == TypeCode::Array ||
           camel::core::type::isScalarConversionPair(targetType->code(), sourceType->code())))) {
        // An explicit `as` between struct types whose fields are the same by name but in
        // another order (or between two named types) is a copy, field by field (design
        // principles 7.2). A shape that does not match at all stays refused.
        if (targetType->code() == TypeCode::Struct && sourceType->code() == TypeCode::Struct) {
            if (node_handle_t copied =
                    convertStructValue(valueNode, tt::as_ptr<StructType>(targetType), gct);
                copied != nullptr) {
                LEAVE("CAST");
                return copied;
            }
        }
        diags_->of(SemanticDiag::DynamicCastForbidden)
            .atOrigin(gct->origin())
            .commit(sourceType->toString(), targetType->toString());
        throw BuildAbortException();
    }
    node_handle_t castNode = conversionNodeOf(valueNode, targetType, gct);
    // A conversion that can fail is a statement of a `sync` block like a call: it runs where it
    // is written, in the chain, with or without a reader of its value (design principles 3.4).
    if (synced_ && camel::runtime::castMayFault(targetType, sourceType)) {
        linkSyncStatement(lastSyncedNode_, castNode);
        lastSyncedNode_ = castNode;
    }
    LEAVE("CAST");
    return castNode;
}

} // namespace camel::compile::gir
