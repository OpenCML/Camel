// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/slot_contract.h"

#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/view.h"
#include "camel/utils/assert.h"

#include <format>

namespace camel::core::rtdata {

const char *valueKindName(ValueKind kind) {
    switch (kind) {
    case ValueKind::Unknown:
        return "Unknown";
    case ValueKind::String:
        return "String";
    case ValueKind::Bytes:
        return "Bytes";
    case ValueKind::ArrayData:
        return "ArrayData";
    case ValueKind::ArraySlots:
        return "ArraySlots";
    case ValueKind::SlotStore:
        return "SlotStore";
    case ValueKind::Tuple:
        return "Tuple";
    case ValueKind::Struct:
        return "Struct";
    case ValueKind::Enum:
        return "Enum";
    case ValueKind::Function:
        return "Function";
    case ValueKind::Ref:
        return "Ref";
    case ValueKind::Table:
        return "Table";
    case ValueKind::Complex:
        return "Complex";
    case ValueKind::Foreign:
        return "Foreign";
    case ValueKind::Stream:
        return "Stream";
    case ValueKind::Json:
        return "Json";
    case ValueKind::OptimizerState:
        return "OptimizerState";
    case ValueKind::Model:
        return "Model";
    case ValueKind::Rule:
        return "Rule";
    case ValueKind::Proof:
        return "Proof";
    case ValueKind::GraphHandle:
        return "GraphHandle";
    case ValueKind::StaticFunction:
        return "StaticFunction";
    case ValueKind::StaticProgramFunction:
        return "StaticProgramFunction";
    }
    return "a kind outside the value kinds";
}

namespace {

namespace type = camel::core::type;

/// Whether a managed space holds the word: the value heap's spaces while the heap exists (the
/// count space in Count mode, the elder space otherwise, and the large-object space in both:
/// `valueSpaceHolds`), and the compiler's spaces: graph space for its graphs, permanent space for
/// its types and layouts, and metadata space, whose blocks the compile-time static values live in
/// (a graph arena, or a frozen graph arena, hands out its objects there and marks them static
/// storage). The heap verifier proves a pointer names an object by the same question
/// (`knownObjectPointer`, camel/core/mm/gen.h).
bool managedSpaceHolds(slot_t slot) {
    void *pointer = reinterpret_cast<void *>(static_cast<uintptr_t>(slot));
    if (camel::core::mm::autoSpaceExists()) {
        if (camel::core::mm::autoSpace().valueSpaceHolds(pointer)) {
            return true;
        }
    }
    return camel::core::mm::graphSpace().contains(pointer) ||
           camel::core::mm::permSpace().contains(pointer) ||
           camel::core::mm::metaSpace().contains(pointer);
}

bool isScalarCode(type::TypeCode code) {
    switch (code) {
    case type::TypeCode::Bool:
    case type::TypeCode::Int8:
    case type::TypeCode::Int16:
    case type::TypeCode::Int32:
    case type::TypeCode::Int64:
    case type::TypeCode::UInt8:
    case type::TypeCode::UInt16:
    case type::TypeCode::UInt32:
    case type::TypeCode::UInt64:
    case type::TypeCode::Float16:
    case type::TypeCode::BFloat16:
    case type::TypeCode::Float32:
    case type::TypeCode::Float64:
        return true;
    default:
        return false;
    }
}

/// What the type takes, in words: the side of the reading a person compares the slot's content
/// against.
std::string typeExpectation(const type::Type *type) {
    if (type == nullptr) {
        return "anything";
    }
    switch (type->code()) {
    case type::TypeCode::Void:
        return "no value";
    case type::TypeCode::Never:
    case type::TypeCode::TypeVar:
    case type::TypeCode::TypeFunc:
    case type::TypeCode::EnumHole:
        return "no runtime value (a compile-time type)";
    case type::TypeCode::String:
        return "a String object";
    case type::TypeCode::Array:
        return "an Array object";
    case type::TypeCode::Tuple:
        return "a Tuple object";
    case type::TypeCode::Struct:
        return "a Struct object";
    case type::TypeCode::Function:
        return "a Function object";
    case type::TypeCode::Ref:
        return "a Ref object";
    case type::TypeCode::Complex64:
    case type::TypeCode::Complex128:
        return "a Complex object";
    case type::TypeCode::Stream:
        return "a Stream object";
    default:
        break;
    }
    if (isScalarCode(type->code())) {
        return "a scalar";
    }
    if (type->isAuxiliary()) {
        return "no runtime value (a compile-time type)";
    }
    if (type->isGCTraced()) {
        return "a GC-managed object";
    }
    return "a scalar";
}

} // namespace

SlotContent contentOfSlot(slot_t slot) {
    if (slot == NullSlot) {
        return {};
    }
    void *pointer = reinterpret_cast<void *>(static_cast<uintptr_t>(slot));
    if (isViewPointer(pointer) || managedSpaceHolds(slot)) {
        // A view cell and a managed space both hold an object: the header is there to read.
        Object *object = fromSlot<Object *>(slot);
        return {SlotContent::Form::Object, object->kind()};
    }
    return {SlotContent::Form::Scalar, ValueKind::Unknown};
}

bool slotFitsType(slot_t slot, const type::Type *type) {
    if (slot == NullSlot || type == nullptr) {
        return true;
    }
    const type::TypeCode code = type->code();
    switch (code) {
    case type::TypeCode::Void:
    case type::TypeCode::Never:
    case type::TypeCode::TypeVar:
    case type::TypeCode::TypeFunc:
    case type::TypeCode::EnumHole:
        return false;
    case type::TypeCode::String:
    case type::TypeCode::Array:
    case type::TypeCode::Tuple:
    case type::TypeCode::Struct:
    case type::TypeCode::Function:
    case type::TypeCode::Ref:
    case type::TypeCode::Complex64:
    case type::TypeCode::Complex128:
    case type::TypeCode::Stream:
        break;
    default:
        if (isScalarCode(code)) {
            // A scalar type takes any word, and the question is not asked of the spaces: a word
            // carries no tag, so a scalar that happens to equal a live object's address cannot
            // be told from the object. Reading the word as an object here would refuse a legal
            // scalar.
            return true;
        }
        if (type->isAuxiliary()) {
            return false;
        }
        // A type whose values may be one of several kinds (a module's own handle, an enum, a JSON
        // value): the code names the type, not the kind, so any managed object fits it.
        if (type->isGCTraced()) {
            break;
        }
        // An unmanaged type outside the listed ones takes a scalar and not an object, as before.
        return contentOfSlot(slot).form != SlotContent::Form::Object;
    }
    const SlotContent content = contentOfSlot(slot);
    const bool object         = content.form == SlotContent::Form::Object;
    const ValueKind kind      = content.kind;
    switch (code) {
    case type::TypeCode::String:
        return object && kind == ValueKind::String;
    case type::TypeCode::Array:
        return object && (kind == ValueKind::ArrayData || kind == ValueKind::ArraySlots);
    case type::TypeCode::Tuple:
        return object && kind == ValueKind::Tuple;
    case type::TypeCode::Struct:
        return object && kind == ValueKind::Struct;
    case type::TypeCode::Function:
        return object && (kind == ValueKind::Function || kind == ValueKind::StaticFunction ||
                          kind == ValueKind::StaticProgramFunction);
    case type::TypeCode::Ref:
        return object && kind == ValueKind::Ref;
    case type::TypeCode::Complex64:
    case type::TypeCode::Complex128:
        return object && kind == ValueKind::Complex;
    case type::TypeCode::Stream:
        return object && kind == ValueKind::Stream;
    default:
        // A traced type whose values may be of several kinds: any managed object fits.
        return object;
    }
}

std::string slotMismatchReading(
    slot_t slot, const type::Type *type, std::string_view where, const std::source_location &site) {
    const SlotContent content = contentOfSlot(slot);
    std::string held;
    switch (content.form) {
    case SlotContent::Form::Null:
        held = "no value";
        break;
    case SlotContent::Form::Scalar:
        held = std::format("a scalar (0x{:x})", static_cast<uint64_t>(slot));
        break;
    case SlotContent::Form::Object:
        held = std::format("a {} object", valueKindName(content.kind));
        break;
    }
    return std::format(
        "{}: the slot holds {}, which is not what the type '{}' takes ({}); the call is at {}({})",
        where,
        held,
        type != nullptr ? type->toString() : std::string("unknown"),
        typeExpectation(type),
        site.file_name(),
        site.line());
}

void refuseSlot(
    slot_t slot, const type::Type *type, std::string_view where, const std::source_location &site) {
    const std::string reading = slotMismatchReading(slot, type, where, site);
#ifndef NDEBUG
    ::cml::handle_assert_failure("slotFitsType(value, type)", reading);
#else
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {reading},
        reading);
#endif
}

} // namespace camel::core::rtdata