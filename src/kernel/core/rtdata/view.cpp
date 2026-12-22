// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/view.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/pure.h"
#include "camel/utils/assert.h"

#include <array>
#include <cstring>
#include <format>

namespace camel::core::rtdata {

namespace {

// A view object is a Struct/Tuple header whose ViewData sits immediately before it, so the
// object itself keeps the normal header size and no field is added to every Struct/Tuple. The
// ring is thread-local and allocation-free: a view is only valid until it is overwritten, and
// the store paths materialise one that would outlive the read.
template <typename T, typename Data> struct ViewCell {
    static constexpr size_t kObjectOffset =
        (sizeof(Data) + alignof(T) - 1) / alignof(T) * alignof(T);
    alignas(T) std::byte storage[kObjectOffset + sizeof(T)];
};

template <typename T, typename Data, size_t N> struct ViewRing {
    std::array<ViewCell<T, Data>, N> cells = {};
    size_t next = 0;

    ViewCell<T, Data> &acquire() {
        ViewCell<T, Data> &cell = cells[next % N];
        ++next;
        return cell;
    }
};

constexpr size_t kViewRingSize = 128;

ViewRing<Struct, Struct::ViewData, kViewRingSize> &structViews() {
    static thread_local ViewRing<Struct, Struct::ViewData, kViewRingSize> ring;
    return ring;
}

ViewRing<Tuple, Tuple::ViewData, kViewRingSize> &tupleViews() {
    static thread_local ViewRing<Tuple, Tuple::ViewData, kViewRingSize> ring;
    return ring;
}

} // namespace

Struct *newStructView(const Struct::ViewData &data) {
    ViewCell<Struct, Struct::ViewData> &cell = structViews().acquire();
    new (cell.storage + ViewCell<Struct, Struct::ViewData>::kObjectOffset -
         sizeof(Struct::ViewData)) Struct::ViewData(data);
    return new (cell.storage + ViewCell<Struct, Struct::ViewData>::kObjectOffset)
        Struct(data.layout->fieldCount, Struct::kViewFlag);
}

Tuple *newTupleView(const Tuple::ViewData &data) {
    ViewCell<Tuple, Tuple::ViewData> &cell = tupleViews().acquire();
    new (cell.storage + ViewCell<Tuple, Tuple::ViewData>::kObjectOffset -
         sizeof(Tuple::ViewData)) Tuple::ViewData(data);
    return new (cell.storage + ViewCell<Tuple, Tuple::ViewData>::kObjectOffset)
        Tuple(data.layout->fieldCount, Tuple::kViewFlag);
}

// A slot-shaped element is read one field at a time and never nests a view inside itself, so a
// single reusable view per kind is enough for the whole loop: only the bytes pointer changes.
ViewCell<Struct, Struct::ViewData> &reusedStructCell() {
    static thread_local ViewCell<Struct, Struct::ViewData> cell{};
    return cell;
}

ViewCell<Tuple, Tuple::ViewData> &reusedTupleCell() {
    static thread_local ViewCell<Tuple, Tuple::ViewData> cell{};
    return cell;
}

Struct *reusedStructView(const Struct::ViewData &data) {
    ViewCell<Struct, Struct::ViewData> &cell = reusedStructCell();
    new (cell.storage + ViewCell<Struct, Struct::ViewData>::kObjectOffset -
         sizeof(Struct::ViewData)) Struct::ViewData(data);
    return new (cell.storage + ViewCell<Struct, Struct::ViewData>::kObjectOffset)
        Struct(data.layout->fieldCount, Struct::kViewFlag);
}

Tuple *reusedTupleView(const Tuple::ViewData &data) {
    ViewCell<Tuple, Tuple::ViewData> &cell = reusedTupleCell();
    new (cell.storage + ViewCell<Tuple, Tuple::ViewData>::kObjectOffset -
         sizeof(Tuple::ViewData)) Tuple::ViewData(data);
    return new (cell.storage + ViewCell<Tuple, Tuple::ViewData>::kObjectOffset)
        Tuple(data.layout->fieldCount, Tuple::kViewFlag);
}

bool isViewPointer(const void *pointer) {
    if (pointer == nullptr) {
        return false;
    }
    const auto address = reinterpret_cast<uintptr_t>(pointer);
    // The address of a view object is one cell's object offset in this thread's ring of its kind,
    // or the object offset of the cell a slot-shaped element reuses. The rings are arrays this
    // file owns, so no other allocation can name one of those addresses.
    const auto inCell = [address](const auto &cells, size_t cellBytes, size_t objectOffset) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(cells.data());
        const uintptr_t span = cellBytes * cells.size();
        return address >= base && address < base + span &&
               (address - base) % cellBytes == objectOffset;
    };
    if (inCell(
            structViews().cells,
            sizeof(ViewCell<Struct, Struct::ViewData>),
            ViewCell<Struct, Struct::ViewData>::kObjectOffset)) {
        return true;
    }
    if (inCell(
            tupleViews().cells,
            sizeof(ViewCell<Tuple, Tuple::ViewData>),
            ViewCell<Tuple, Tuple::ViewData>::kObjectOffset)) {
        return true;
    }
    return address == reinterpret_cast<uintptr_t>(reusedStructCell().storage) +
                          ViewCell<Struct, Struct::ViewData>::kObjectOffset ||
           address == reinterpret_cast<uintptr_t>(reusedTupleCell().storage) +
                          ViewCell<Tuple, Tuple::ViewData>::kObjectOffset;
}

slot_t pureViewOf(
    const std::byte *bytes, const type::Type *type, const type::DataLayout *layout,
    size_t stride) {
    GUARD(
        bytes != nullptr && type != nullptr && layout != nullptr && layout->aggregate,
        "A view is a pure-data aggregate, and this call did not pass bytes, a type and an "
        "aggregate layout together: the view would read a value through elements it does not "
        "describe");
    if (type->code() == type::TypeCode::Struct) {
        return toSlot(
            layout->slotShaped ? reusedStructView({bytes, layout, type, stride})
                               : newStructView({bytes, layout, type, stride}));
    }
    GUARD(
        type->code() == type::TypeCode::Tuple,
        "A pure-data aggregate is a struct or tuple, and this one is neither: its bytes would be "
        "read as a tuple with this layout's field count");
    return toSlot(
        layout->slotShaped ? reusedTupleView({bytes, layout, type, stride})
                           : newTupleView({bytes, layout, type, stride}));
}


slot_t materializeIfView(slot_t value, const type::Type *type) {
    return materializeIfViewAt(std::source_location{}, value, type);
}

slot_t materializeIfViewAt(const std::source_location &site, slot_t value, const type::Type *type) {
    if (value == NullSlot || type == nullptr) {
        return value;
    }
    if (type->code() == type::TypeCode::Struct) {
        Struct *object = fromSlot<Struct *>(value);
        if (object == nullptr || !object->isView()) {
            return value;
        }
        return toSlot(materializeAggregateAt(
            site,
            object->viewData()->bytes,
            type,
            camel::rt::detail::valueAllocator()));
    }
    if (type->code() == type::TypeCode::Tuple) {
        Tuple *object = fromSlot<Tuple *>(value);
        if (object == nullptr || !object->isView()) {
            return value;
        }
        return toSlot(materializeAggregateAt(
            site,
            object->viewData()->bytes,
            type,
            camel::rt::detail::valueAllocator()));
    }
    return value;
}

slot_t readPureComplexAt(
    const std::source_location &site, const std::byte *bytes, type::TypeCode code,
    camel::core::mm::IAllocator &allocator) {
    if (code == type::TypeCode::Complex64) {
        float real = 0.0f, imaginary = 0.0f;
        std::memcpy(&real, bytes, sizeof(real));
        std::memcpy(&imaginary, bytes + sizeof(real), sizeof(imaginary));
        return toSlot(Complex::createAt(site, real, imaginary, code, allocator));
    }
    GUARD(code == type::TypeCode::Complex128, "A complex code is c64 or c128, and this one is neither: the two components would be read as one value");
    double real = 0.0, imaginary = 0.0;
    std::memcpy(&real, bytes, sizeof(real));
    std::memcpy(&imaginary, bytes + sizeof(real), sizeof(imaginary));
    return toSlot(Complex::createAt(site, real, imaginary, code, allocator));
}

slot_t readPureComplex(const std::byte *bytes, type::TypeCode code) {
    return readPureComplexAt(
        std::source_location{},
        bytes,
        code,
        camel::rt::detail::valueAllocator());
}

bool isViewSlot(slot_t slot, const type::Type *type) {
    if (slot == NullSlot || type == nullptr) {
        return false;
    }
    return isViewValue(slot, type->code());
}

void assertStoredValueIsNotView(slot_t slot, const type::Type *type, std::string_view where) {
    GUARD(
        !isViewSlot(slot, type),
        std::format(
            "A compact element view escaped into {} ({}). A view is tied to the thread-local "
            "view ring and must be materialised before it is stored.",
            where,
            type != nullptr ? type->toString() : "unknown"));
}

} // namespace camel::core::rtdata