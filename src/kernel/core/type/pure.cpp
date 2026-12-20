// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/pure.h"

#include "camel/core/type/composite/struct.h"
#include "camel/core/type/intern.h"
#include "camel/utils/assert.h"
#include "camel/core/type/composite/tuple.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace camel::core::type {

namespace {

// A narrow integer is pure data of its own width: one, two or four bytes, not a slot's eight, so
// an array of it is compact (elementSize is its width) and a value in a slot is its low bytes.
const DataLayout kInt8{1, 1, false, TypeCode::Int8, 0, nullptr, true, false};
const DataLayout kInt16{2, 2, false, TypeCode::Int16, 0, nullptr, true, false};
const DataLayout kInt32{4, 4, false, TypeCode::Int32, 0, nullptr, true, false};
const DataLayout kInt64{8, 8, false, TypeCode::Int64, 0, nullptr, true, false};
const DataLayout kUInt8{1, 1, false, TypeCode::UInt8, 0, nullptr, true, false};
const DataLayout kUInt16{2, 2, false, TypeCode::UInt16, 0, nullptr, true, false};
const DataLayout kUInt32{4, 4, false, TypeCode::UInt32, 0, nullptr, true, false};
const DataLayout kUInt64{8, 8, false, TypeCode::UInt64, 0, nullptr, true, false};
const DataLayout kFloat32{4, 4, false, TypeCode::Float32, 0, nullptr, true, false};
const DataLayout kFloat64{8, 8, false, TypeCode::Float64, 0, nullptr, true, false};
const DataLayout kBool{1, 1, false, TypeCode::Bool, 0, nullptr, true, false};
// A bf16 or f16 is two bytes of pure data. It is not a slot's bytes (elementSize is 2), so the
// element accessors go through the slow path; nothing about it holds a reference.
const DataLayout kBFloat16{2, 2, false, TypeCode::BFloat16, 0, nullptr, true, false};
const DataLayout kFloat16{2, 2, false, TypeCode::Float16, 0, nullptr, true, false};
// A complex number is pure data, but its compact bytes are two floating-point numbers, not the
// bytes of a slot: it is not slot-resident. c64 is 8 bytes and would pass a size-only test;
// the type-level flag is what keeps `{x: c64}` from taking the bulk-copy path.
const DataLayout kComplex64{8, 4, false, TypeCode::Complex64, 0, nullptr, false, false};
const DataLayout kComplex128{16, 8, false, TypeCode::Complex128, 0, nullptr, false, false};

size_t alignUp(size_t value, size_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

// The answer is cached per canonical type id (camel/core/type/intern.h): two spellings of one
// type (the same shape under other dimension names) share an entry, and no entry is ever removed.
// A result that was computed from something still being defined is not cached (below). The cache
// is a side table rather than fields on Type: a Type is allocated in the permanent space, and
// growing every type object would shift the point at which that space is exhausted (a diagnostic
// the tests pin down).
struct CacheEntry {
    const DataLayout *layout = nullptr;
    int8_t pure              = 0; // 0 unknown, 1 pure, -1 not pure
};

std::mutex &cacheMutex() {
    static auto *mutex = new std::mutex();
    return *mutex;
}

std::unordered_map<TypeId, CacheEntry> &cache() {
    static auto *map = new std::unordered_map<TypeId, CacheEntry>();
    return *map;
}

/// The key of a type in the cache, or kNoTypeId for a type the table does not hold (nothing about
/// such a type is cached).
TypeId cacheKey(const Type *type) { return TypeTable::instance().canonicalId(type); }

/// Set while the answer being computed leans on something that is not finished: a field whose
/// type is not known yet (a struct read while its declaration is still being read, a reference
/// to a type that is not resolved), or a cycle the walk cut. Such an answer holds only while the
/// walk is unfinished, so it is returned and never cached.
thread_local bool unfinished = false;

// Guards the structural walk against a cycle of pure types (a recursive struct whose fields
// are references is already rejected by the field codes; this is belt and braces).
thread_local std::vector<const Type *> visiting;

bool computePure(const Type *type) {
    if (std::find(visiting.begin(), visiting.end(), type) != visiting.end()) {
        unfinished = true;
        return false;
    }
    switch (type->code()) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::BFloat16:
    case TypeCode::Float16:
    case TypeCode::Complex64:
    case TypeCode::Complex128:
        return true;
    case TypeCode::Struct:
    case TypeCode::Tuple: {
        // A tagged tuple's null/failure distinction and a cell's identity live outside the
        // field list, so their bytes alone do not describe the value.
        if (type->code() == TypeCode::Tuple) {
            const auto *tuple = static_cast<const TupleType *>(type);
            if (tuple->isTagged() || tuple->isCell()) {
                return false;
            }
        }
        if (type->code() == TypeCode::Struct && !static_cast<const StructType *>(type)->resolved()) {
            unfinished = true;
        }
        visiting.push_back(type);
        const size_t size = type->code() == TypeCode::Struct
                                ? static_cast<const StructType *>(type)->size()
                                : static_cast<const TupleType *>(type)->size();
        for (size_t i = 0; i < size; ++i) {
            const Type *field = type->code() == TypeCode::Struct
                                    ? static_cast<const StructType *>(type)->typeAt(i)
                                    : static_cast<const TupleType *>(type)->typeAt(i);
            if (!isPureDataType(field)) {
                visiting.pop_back();
                return false;
            }
        }
        visiting.pop_back();
        return true;
    }
    case TypeCode::Ref:
        // A name that is not resolved yet: what it stands for decides.
        unfinished = true;
        return false;
    default:
        // Strings, arrays, functions, enums, references and tagged forms hold references.
        return false;
    }
}

const DataLayout *computeLayout(const Type *type) {
    if (const DataLayout *scalar = scalarDataLayout(type->code())) {
        return scalar;
    }
    if (type->code() != TypeCode::Struct && type->code() != TypeCode::Tuple) {
        return nullptr;
    }
    if (!isPureDataType(type)) {
        return nullptr;
    }
    const size_t fieldCount = type->code() == TypeCode::Struct
                                  ? static_cast<const StructType *>(type)->size()
                                  : static_cast<const TupleType *>(type)->size();
    size_t offset        = 0;
    size_t alignment     = 1;
    size_t *fieldOffsets = fieldCount > 0 ? new size_t[fieldCount] : nullptr;
    bool slotShaped      = fieldCount > 0;
    for (size_t i = 0; i < fieldCount; ++i) {
        const Type *field = type->code() == TypeCode::Struct
                                ? static_cast<const StructType *>(type)->typeAt(i)
                                : static_cast<const TupleType *>(type)->typeAt(i);
        const DataLayout *fieldLayout = pureDataLayout(field);
        GUARD(fieldLayout != nullptr, "A pure-data field has a layout");
        // Type-level, not size-level: a field takes part in the slot-shaped bulk copy only when
        // its own bytes are a slot's bytes (slotResident) and it fills a slot exactly. A c64
        // field is 8 bytes but is not slot-resident, so `{x: c64}` is not slot-shaped.
        slotShaped      = slotShaped && fieldLayout->slotResident && !fieldLayout->aggregate &&
                     fieldLayout->size == sizeof(int64_t) &&
                     offset == i * sizeof(int64_t);
        offset          = alignUp(offset, fieldLayout->alignment);
        alignment       = std::max(alignment, fieldLayout->alignment);
        fieldOffsets[i] = offset;
        offset += fieldLayout->size;
    }
    auto *layout         = new DataLayout{};
    layout->size         = alignUp(offset, alignment);
    layout->alignment    = alignment;
    layout->aggregate    = true;
    layout->scalar       = TypeCode::Void;
    layout->fieldCount   = fieldCount;
    layout->fieldOffsets = fieldOffsets;
    layout->slotShaped   = slotShaped;
    return layout;
}

} // namespace

const DataLayout *scalarDataLayout(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
        return &kInt8;
    case TypeCode::Int16:
        return &kInt16;
    case TypeCode::Int32:
        return &kInt32;
    case TypeCode::Int64:
        return &kInt64;
    case TypeCode::UInt8:
        return &kUInt8;
    case TypeCode::UInt16:
        return &kUInt16;
    case TypeCode::UInt32:
        return &kUInt32;
    case TypeCode::UInt64:
        return &kUInt64;
    case TypeCode::Float32:
        return &kFloat32;
    case TypeCode::Float64:
        return &kFloat64;
    case TypeCode::Bool:
        return &kBool;
    case TypeCode::BFloat16:
        return &kBFloat16;
    case TypeCode::Float16:
        return &kFloat16;
    case TypeCode::Complex64:
        return &kComplex64;
    case TypeCode::Complex128:
        return &kComplex128;
    default:
        return nullptr;
    }
}

bool isPureDataType(const Type *type) {
    if (type == nullptr) {
        unfinished = true;
        return false;
    }
    // Numeric leaves are the common case and need no cache lookup or lock.
    if (scalarDataLayout(type->code()) != nullptr) {
        return true;
    }
    const TypeId key = cacheKey(type);
    if (key != kNoTypeId) {
        std::lock_guard<std::mutex> lock(cacheMutex());
        const auto it = cache().find(key);
        if (it != cache().end() && it->second.pure != 0) {
            return it->second.pure == 1;
        }
    }
    const bool outer = unfinished;
    unfinished       = false;
    const bool pure  = computePure(type);
    const bool tainted = unfinished;
    unfinished         = outer || tainted;
    if (key != kNoTypeId && !tainted) {
        std::lock_guard<std::mutex> lock(cacheMutex());
        cache()[key].pure = pure ? 1 : -1;
    }
    return pure;
}

const DataLayout *pureDataLayout(const Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    if (const DataLayout *scalar = scalarDataLayout(type->code())) {
        return scalar;
    }
    const TypeId key = cacheKey(type);
    if (key != kNoTypeId) {
        std::lock_guard<std::mutex> lock(cacheMutex());
        const auto it = cache().find(key);
        if (it != cache().end() && it->second.layout != nullptr) {
            return it->second.layout;
        }
    }
    const bool outer = unfinished;
    unfinished       = false;
    if (!isPureDataType(type)) {
        unfinished = outer || unfinished;
        return nullptr;
    }
    const DataLayout *layout = computeLayout(type);
    const bool tainted       = unfinished;
    unfinished               = outer || tainted;
    if (layout != nullptr && key != kNoTypeId && !tainted) {
        std::lock_guard<std::mutex> lock(cacheMutex());
        CacheEntry &entry = cache()[key];
        if (entry.layout == nullptr) {
            entry.layout = layout;
        }
    }
    return layout;
}

} // namespace camel::core::type
