// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The text of one value (camel/core/rtdata/base.h, printSlot).
 *
 * A value is as deep as its data: a recursive enum a million nodes long, an array nested a
 * hundred thousand levels. The shape of the value and its text have the same depth, so a
 * recursive printer needs one native frame per level and runs out of stack. Here the parts to
 * print are a work list on the heap: a Slot item asks for a value, a Text item asks for a
 * literal between values. Output order is the stack's pop order, so a composite pushes its
 * closing text and its parts in reverse.
 *
 * Scalars and the object-backed types that print without looking at other values (string,
 * bytes, function, tensor, a foreign resource, a Json value) are printed by their own `print`.
 * The composites are walked here; `Object::print` remains their single-value entry point for
 * callers that ask an object directly, and it stays shallow because it goes back through
 * printSlot, which walks iteratively.
 */

#include "camel/core/rtdata/base.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"

#include "collection_tree.h"

#include <limits>
#include <string_view>
#include <vector>

using namespace camel::core::type;

namespace camel::core::rtdata {

namespace {

/// One item of the work list: print a value, or write a literal.
struct PrintItem {
    enum class Kind { Slot, Text };

    Kind kind;
    std::string_view text;
    slot_t slot;
    const Type *type;
};

void pushSlot(std::vector<PrintItem> &stack, slot_t slot, const Type *type) {
    stack.push_back(PrintItem{PrintItem::Kind::Slot, {}, slot, type});
}

void pushText(std::vector<PrintItem> &stack, std::string_view text) {
    stack.push_back(PrintItem{PrintItem::Kind::Text, text, NullSlot, nullptr});
}

/// Pushes the parts of one dimension of an array value: one bracket level per dimension, and the
/// elements of the last dimension as slots that print by `elemType`. `base` is the flat index the
/// dimension starts at. The items go on the stack in reverse, because the work list pops from the
/// back: the dimension pushes its closing bracket first and its opening bracket last, so the
/// opening one is written first. Every dimension has its own pair -- the outermost level included
/// -- because a value of rank r is r nested bracket levels, whatever the spelling that produced it
/// (`f32[2, 2]`); a rank-2 value is `[[1.0, 2.0], [3.0, 4.0]]`.
void pushArray(
    const Array *array, const Type *elemType, size_t dim, uint64_t base,
    std::vector<PrintItem> &stack) {
    const size_t rank    = array->rank();
    const int64_t extent = array->dim(dim);
    // The row-major step from one element of this dimension to the next: the extents of the
    // dimensions under it, multiplied.
    uint64_t step = 1;
    for (size_t d = dim + 1; d < rank; ++d) {
        step *= static_cast<uint64_t>(array->dim(d));
    }
    pushText(stack, "]");
    for (int64_t i = extent; i-- > 0;) {
        const uint64_t at = base + static_cast<uint64_t>(i) * step;
        if (dim + 1 == rank) {
            pushSlot(stack, array->getSlot(at), elemType);
        } else {
            pushArray(array, elemType, dim + 1, at, stack);
        }
        if (i > 0) {
            pushText(stack, ", ");
        }
    }
    pushText(stack, "[");
}

/// Whether the text of a value of `type` is made of other values. These are the types whose
/// depth follows the data; everything else prints in one step.
bool isPrintedByParts(const Type *type) {
    switch (type->code()) {
    case TypeCode::Array:
    case TypeCode::Tuple:
    case TypeCode::Struct:
        return true;
    default:
        break;
    }
    return asCollectionType(type) != nullptr || asEnumType(type) != nullptr;
}

/// A value that prints in one step: a number, a bool, a byte, `null`, `ref`, or an object whose
/// own print does not descend into values (string, bytes, function, tensor, ...).
void printScalar(std::ostream &os, slot_t data, const Type *type) {
    if (type->code() == TypeCode::Function) {
        // A function value's text is its signature (design principles 5.2: a function value has no
        // identity, so which graph it came from is neither observable nor printable -- the same
        // function compiled twice would read as two values). The signature is written by the type's
        // own formatter, the one a diagnostic and `value_type` print, so the text of the value and
        // the text of its type are one text, `with` parameters and formals included. The value is
        // not read at all: a slot whose type says Function need not hold a graph (a pass may write
        // a tagged value there), and nothing about what it holds belongs in this text.
        os << type->toString();
        return;
    }
    if (type->isGCTraced()) {
        // Null was handled by the caller.
        reinterpret_cast<const Object *>(data)->print(os, type);
        return;
    }
    if (type->isOtherType()) {
        os << "<" << type->toString() << ">";
        return;
    }
    switch (type->code()) {
    case TypeCode::Int8:
        os << static_cast<int>(fromSlot<Int8>(data));
        break;
    case TypeCode::Int16:
        os << static_cast<int>(fromSlot<Int16>(data));
        break;
    case TypeCode::Int32:
        os << fromSlot<Int32>(data);
        break;
    case TypeCode::Int64:
        os << fromSlot<Int64>(data);
        break;
    case TypeCode::UInt8:
        os << static_cast<unsigned>(fromSlot<UInt8>(data));
        break;
    case TypeCode::UInt16:
        os << static_cast<unsigned>(fromSlot<UInt16>(data));
        break;
    case TypeCode::UInt32:
        os << fromSlot<UInt32>(data);
        break;
    case TypeCode::UInt64:
        os << fromSlot<UInt64>(data);
        break;
    case TypeCode::Float32:
        os << camel::utils::floatText(fromSlot<Float32>(data));
        break;
    case TypeCode::Float64:
        os << camel::utils::floatText(fromSlot<Float64>(data));
        break;
    case TypeCode::BFloat16:
        // A bf16 or an f16 prints by the one float text rule of design principles 7.7, measured
        // against its own type's rounding: `0.1 as bf16` is `0.1`, not the text of the f32 it
        // widens to (`0.100097656`). The slot holds
        // the type's own pattern, which names the value (camel/core/rtdata/half.h), and reading
        // the text back as the type gives the same element.
    case TypeCode::Float16:
        os << halfValueText(data, type->code());
        break;
    case TypeCode::Bool:
        os << (fromSlot<Bool>(data) ? "true" : "false");
        break;
    case TypeCode::Void:
        os << "null";
        break;
    case TypeCode::Ref:
        os << "ref";
        break;
    default:
        os << std::format("<{}>", type->toString());
        break;
    }
}

/// The text of a failed `T!`: `error <kind>: <message>` (rtdata/tagged.cpp, printTaggedSlots).
void pushError(std::vector<PrintItem> &stack, slot_t error) {
    const auto *info = fromSlot<const Struct *>(error);
    const auto field = [&](std::string_view name) -> std::string_view {
        const auto *str = info->get<const String *>(errorFieldIndex(name));
        return str ? str->view() : std::string_view{};
    };
    // Reverse output order.
    pushText(stack, field("message"));
    pushText(stack, ": ");
    pushText(stack, field("kind"));
    pushText(stack, "error ");
}

} // namespace

/// The identity text of a function value: the graph it stands for and how many slots it captures.
/// A DOT label and a JSON `label` field name the node, and which graph a constant stands for is
/// part of that naming, so the graph view keeps this text. It is not the value's text: nothing a
/// program can do observes which graph a function value came from (design principles 5.2), so
/// `printScalar` writes the signature. A slot whose type says Function while its value is a tagged
/// value names no graph, and asking that value for its text stopped the process in `variant.cpp`
/// (`enumTypeOf`: the type code it was handed is not an enum); this path keeps the readable refusal
/// it had.
void printFunctionIdentity(std::ostream &os, slot_t data, const Type *type) {
    const auto *object = fromSlot<const Object *>(data);
    if (object == nullptr) {
        return;
    }
    if (typeid(*object) == typeid(Variant)) {
        os << "<function value: no text, the slot holds a tagged value where its type says "
              "function>";
        return;
    }
    object->print(os, type);
}

namespace {

/// The shared body of printValue and printSlotCapped. `arrayLimit` applies to every array met
/// at any depth: a larger array prints as its type, address and length.
void printValueImpl(std::ostream &os, slot_t data, Type *type, size_t arrayLimit) {
    GUARD(
        data != DeadSlot,
        std::format(
            "Accessing uninitialized slot in printSlot: {}: the slot was never written, so "
            "printing it would read the fill as a value",
            type->toString()));
    if (!type->isGCTraced()) {
        printScalar(os, data, type);
        return;
    }
    if (data == NullSlot) {
        os << "null";
        return;
    }
    if (!isPrintedByParts(type)) {
        printScalar(os, data, type);
        return;
    }

    std::vector<PrintItem> stack;
    pushSlot(stack, data, type);
    while (!stack.empty()) {
        const PrintItem item = stack.back();
        stack.pop_back();
        if (item.kind == PrintItem::Kind::Text) {
            os << item.text;
            continue;
        }

        const Type *t  = item.type;
        const slot_t v = item.slot;
        if (v == DeadSlot) {
            // An element of a value that is still being built: a higher-order operator stores
            // its result array in the frame slot before the element calls fill it (so a
            // safepoint inside one keeps the array alive), and the frame's debug log or a
            // debugger may print it in between. The elements not written yet are all this
            // pattern; show them rather than assert, as the debugger's value reader does.
            os << "<uninitialized>";
            continue;
        }
        if (!t->isGCTraced()) {
            printScalar(os, v, t);
            continue;
        }
        if (v == NullSlot) {
            os << "null";
            continue;
        }
        if (!isPrintedByParts(t)) {
            printScalar(os, v, t);
            continue;
        }

        switch (t->code()) {
        case TypeCode::Array: {
            const auto *array = fromSlot<const Array *>(v);
            // What the elements print by, and how many parts the value has, are the value's own:
            // a declaration that fixes no element type (its element is `Void`,
            // and a nested one leaves its element open too) says `Void`, and the elements of such
            // a value print by the element type the value holds; the parts are the extents, not
            // the extent of dimension 0 (`Array::size()`), which is what `Array::print` does for
            // `show` (design principles 5.1, 5.2; the rank-2 short print and the `null` element
            // came from taking both from the declaration).
            const Type *declared = static_cast<const ArrayType *>(t)->elemType();
            const Type *elemType = (declared == nullptr || declared->code() == TypeCode::Void)
                                       ? array->elemType()
                                       : declared;
            if (elemType == nullptr) {
                elemType = declared;
            }
            if (array->numel() > arrayLimit) {
                // Type, address and length: enough to identify the collection without the
                // element-by-element text a log line must not pay for.
                os << "<" << t->toString() << " at 0x" << std::hex << static_cast<uint64_t>(v)
                   << std::dec << ", " << array->numel() << " elements>";
                continue;
            }
            array->requireHostElements("print");
            if (array->rank() == 0) {
                // A value with no dimension is the element it holds: it
                // prints as that value, not as a bracketed list of none, which is the text
                // `Array::print` writes for `show`. `pushArray` cannot take this value: it reads
                // dimension 0, which a rank-0 array has not, and its descent `dim + 1 == rank`
                // never holds there, so it pushed work without end instead of finishing (the
                // `Tensor`-is-an-array path reaches this with a rank-0 reduction's result, which
                // `wrap` keeps an array because the declared type is one).
                pushSlot(stack, array->getSlot(0), elemType);
                continue;
            }
            // One bracket level per dimension of the value, the elements pushed with the element
            // type; every level carries its own opening and closing bracket, the opening one
            // pushed last because the work list pops in reverse (pushArray).
            pushArray(array, elemType, 0, 0, stack);
            continue;
        }
        case TypeCode::Tuple: {
            const auto *tuple     = fromSlot<const Tuple *>(v);
            const auto *tupleType = static_cast<const TupleType *>(t);
            if (tupleType->isNullable()) {
                if (isNullWord(v)) {
                    os << "null";
                } else {
                    pushSlot(stack, nullablePayload(v), tupleType->payloadType());
                }
                continue;
            }
            if (tupleType->isFallible()) {
                if (isErrorValue(v)) {
                    pushError(stack, fallibleError(v));
                } else {
                    pushSlot(stack, falliblePayload(v), tupleType->payloadType());
                }
                continue;
            }
            pushText(stack, ")");
            for (size_t i = tupleType->size(); i-- > 0;) {
                pushSlot(stack, tuple->slotAt(i), tupleType->typeAt(i));
                if (i > 0) {
                    pushText(stack, ", ");
                }
            }
            os << "(";
            continue;
        }
        case TypeCode::Struct: {
            const auto *record     = fromSlot<const Struct *>(v);
            const auto *structType = static_cast<const StructType *>(t);
            if (structType->size() == 0) {
                os << "{}";
                continue;
            }
            pushText(stack, " }");
            for (size_t i = structType->size(); i-- > 0;) {
                pushSlot(stack, record->slotAt(i), structType->typeAt(i));
                pushText(stack, ": ");
                pushText(stack, structType->fieldName(i));
                if (i > 0) {
                    pushText(stack, ", ");
                }
            }
            os << "{ ";
            continue;
        }
        default:
            break;
        }

        if (const CollectionType *collType = asCollectionType(t)) {
            const auto *table     = fromSlot<const Table *>(v);
            const Type *keyType   = collType->keyType();
            const Type *valueType = collType->valueType();
            const bool isMap      = collType->isMap();
            std::vector<std::pair<slot_t, slot_t>> entries;
            entries.reserve(table->size());
            table::detail::forEachLeaf(table, [&](const Table *leaf) {
                for (size_t i = 0; i < leaf->size(); ++i) {
                    entries.emplace_back(leaf->keys()[i], isMap ? leaf->values()[i] : NullSlot);
                }
            });
            pushText(stack, "}");
            for (size_t i = entries.size(); i-- > 0;) {
                if (isMap) {
                    pushSlot(stack, entries[i].second, valueType);
                    pushText(stack, ": ");
                }
                pushSlot(stack, entries[i].first, keyType);
                if (i > 0) {
                    pushText(stack, ", ");
                }
            }
            os << "{";
            continue;
        }

        if (const EnumType *enumType = asEnumType(t)) {
            const auto *variantValue   = fromSlot<const Variant *>(v);
            const EnumVariant &variant = enumType->variant(variantValue->tag());
            switch (variant.shape) {
            case VariantShape::Unit:
                break;
            case VariantShape::Tuple:
                pushText(stack, ")");
                for (size_t i = variantValue->fieldCount(); i-- > 0;) {
                    pushSlot(stack, variantValue->get(i), variant.fieldTypes[i]);
                    if (i > 0) {
                        pushText(stack, ", ");
                    }
                }
                pushText(stack, "(");
                break;
            case VariantShape::Struct:
                pushText(stack, " }");
                for (size_t i = variantValue->fieldCount(); i-- > 0;) {
                    pushSlot(stack, variantValue->get(i), variant.fieldTypes[i]);
                    pushText(stack, ": ");
                    pushText(stack, variant.fieldNames[i]);
                    if (i > 0) {
                        pushText(stack, ", ");
                    }
                }
                pushText(stack, " { ");
                break;
            }
            // Reverse output order: the name of the type, then the variant.
            pushText(stack, variant.name);
            pushText(stack, "::");
            pushText(stack, enumType->decl()->shortName());
            continue;
        }

        // Not a composite after all: an object type whose print does not descend into values.
        printScalar(os, v, t);
    }
}

} // namespace

void printValue(std::ostream &os, slot_t data, Type *type) {
    printValueImpl(os, data, type, std::numeric_limits<size_t>::max());
}

void printSlotCapped(std::ostream &os, slot_t data, Type *type, size_t arrayLimit) {
    printValueImpl(os, data, type, arrayLimit);
}

} // namespace camel::core::rtdata
