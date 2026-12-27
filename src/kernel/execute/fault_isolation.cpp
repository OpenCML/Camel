// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/fault_isolation.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"
#include "camel/utils/type.h"

#include <format>
#include <string>

namespace camel::execute {

using namespace camel::core::type;

namespace {

bool isFallibleResult(const Type *type) {
    return type != nullptr && type->code() == TypeCode::Tuple &&
           static_cast<const TupleType *>(type)->isFallible();
}

/// The element type a boundary gives a stream whose elements are `elem`: the fallible form,
/// unless the element already is fallible.
Type *fallibleElementType(Type *elem) {
    return isFallibleResult(elem) ? elem : TupleType::fallible(elem);
}

} // namespace

Type *faultIsolationResultType(Type *calleeResult) {
    if (calleeResult == nullptr) {
        return nullptr;
    }
    if (auto *stream = asStreamType(calleeResult)) {
        Type *elem = stream->elemType();
        if (isFallibleResult(elem)) {
            return calleeResult;
        }
        return StreamType::create(
            TupleType::fallible(elem),
            stream->resources(),
            stream->terminalType());
    }
    if (isFallibleResult(calleeResult)) {
        return calleeResult;
    }
    return TupleType::fallible(calleeResult);
}

std::optional<Type *> resolveFaultIsolationType(const type_vec_t &with, const type_vec_t &norm) {
    if (!with.empty() || norm.empty() || norm[0]->code() != TypeCode::Function) {
        return std::nullopt;
    }
    const auto *funcType = tt::as_ptr<FunctionType>(norm[0]);
    // A function with `with` parameters is called through a closure that binds them.
    if (funcType->withTypesCount() != 0 || funcType->normTypesCount() != norm.size() - 1 ||
        !funcType->hasExitType()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
        // An argument stands at the parameter the callee declares for it: a parameter type written
        // without a resource clause takes the resources of the value that meets it.
        if (!sameTypeWithUnwrittenResources(funcType->normTypeAt(i), norm[i + 1])) {
            return std::nullopt;
        }
    }
    return faultIsolationResultType(funcType->exitType());
}

const Type *exitValueType(const camel::runtime::GCGraph &graph) {
    // The value a graph hands on is the value its exit node makes: the node, not the signature. The
    // signature states the boundary's type -- a `try` block's graph declares the value with `!` --
    // and answering with that would tell a caller the box is already there, which is exactly the
    // thing the exit is here to apply, once.
    if (graph.returnNodeRef() == camel::runtime::kInvalidNodeRef ||
        graph.returnKind() == camel::runtime::GCReturnKind::None) {
        return nullptr;
    }
    const camel::runtime::GCNode *node = graph.returnNode();
    return node == nullptr ? nullptr : node->dataType();
}

slot_t wrapExitResult(slot_t value, const Type *valueType) {
    // A value that already is the error value stays as it is: the box is what makes a plain value
    // an error value, and there is no `U!!` for it to be the success of.
    //
    // The type is the exit node's, read off the graph the call ran (`exitValueType`): a boundary
    // is a graph the compiler builds to hand a value on, its exit is where a fault that reached it
    // becomes that value's error, and a call of it is a `T!` where the graph's signature names the
    // `T` (`runtime/graph_edges.cpp#EdgeChecker`, the call rule for `FaultsBecomeErrors`). Boxing
    // needs that type. The graph that has none is one whose exit is no value at all: the recording
    // of an exit writes no exit node and `GCReturnKind::None` together when there is nothing to
    // hand on (`setGraphReturnFromResult`, compile/gir/builder_helpers.h), and a `try` block's body
    // never keeps that pair -- a body that gives no value is refused where the block is built
    // (`SemanticDiag::BodyGivesNoValue`, compile/gir/builder.cpp). So this stops on a graph that
    // did not come from the build rather than handing a plain value on where a caller reads a box.
    GUARD(
        valueType != nullptr,
        "A fault-isolation boundary handed on a value whose exit node names no type.");
    if (auto *streamType = asStreamType(const_cast<Type *>(valueType))) {
        auto *recipe =
            dynamic_cast<::Stream *>(core::rtdata::fromSlot<core::rtdata::Object *>(value));
        GUARD(
            recipe != nullptr,
            "A fault-isolation boundary over a stream handed on a value that is not a stream "
            "recipe.");
        Type *elem       = streamType->elemType();
        const bool boxes = !isFallibleResult(elem);
        Type *targetElem = boxes ? TupleType::fallible(elem) : elem;
        return core::rtdata::toSlot(
            Stream::createTry(recipe, targetElem, boxes, camel::core::mm::autoSpace()));
    }
    if (isFallibleResult(valueType)) {
        return value;
    }
    return core::rtdata::makeOkAt(
        std::source_location::current(),
        value,
        TupleType::fallible(const_cast<Type *>(valueType)));
}

slot_t faultToExitError(const core::error::Diagnostic &fault) {
    std::string_view kind = fault.name;
    if (const size_t colons = kind.rfind("::"); colons != std::string_view::npos) {
        kind.remove_prefix(colons + 2);
    }
    // The error a `x!` raised as a fault records where it was made, and the error value this box
    // makes is that error: it keeps the place the error records rather than the `!` the fault was
    // reported at (design principles 3.9). A fault that is its own error records the place it
    // was raised, which is its range.
    std::string location = fault.errorLocation;
    if (location.empty()) {
        if (const auto range = core::error::resolveSourceRange(fault.range, fault.sourceContext)) {
            // The file name only: an error value must not differ with where the program is stored.
            std::string path   = core::error::diagnosticPath(fault);
            const size_t slash = path.find_last_of("/\\");
            if (slash != std::string::npos) {
                path.erase(0, slash + 1);
            }
            location =
                std::format("{}:{}:{}", path, range->start.line + 1, range->start.character + 1);
        }
    }
    return core::rtdata::makeErrorAt(
        std::source_location::current(),
        kind,
        fault.message,
        location);
}

slot_t faultToExitResult(const core::error::Diagnostic &fault, const Type *valueType) {
    const slot_t error = faultToExitError(fault);
    if (auto *streamType = asStreamType(const_cast<Type *>(valueType))) {
        Type *elem       = streamType->elemType();
        Type *targetElem = fallibleElementType(elem);
        return core::rtdata::toSlot(
            Stream::createFailed(error, targetElem, camel::core::mm::autoSpace()));
    }
    return error;
}

} // namespace camel::execute
