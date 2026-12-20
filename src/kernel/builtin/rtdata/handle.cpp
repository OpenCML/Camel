// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/handle.h"

#include "camel/rt/core.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/type/composite/array.h"

#include <span>
#include <string>
#include <vector>

namespace camel::rt::heap::detail {

template <typename T> T *Access<T>::from(Object *object) noexcept {
    return static_cast<T *>(object);
}

template <typename T> Object *Access<T>::to(T *value) noexcept {
    return static_cast<Object *>(value);
}

template struct Access<::String>;
template struct Access<::camel::core::rtdata::BytesObject>;
template struct Access<::Array>;
template struct Access<::Function>;
template struct Access<::camel::core::rtdata::RefBox>;
template struct Access<::camel::core::rtdata::Table>;
template struct Access<::Struct>;
template struct Access<::camel::core::rtdata::ForeignResourceObject>;

[[noreturn]] void indexOutOfRange(const Site &site, int64_t index, size_t length) {
    camel::rt::fault(site, {std::to_string(index), "an array", std::to_string(length)});
}

namespace {

std::vector<int64_t> extentsOf(const ::Array *array) { return array->shapeVector(); }

const camel::core::type::ArrayType *arrayTypeOf(const ::Array *array) {
    const camel::core::type::Type *elementType = array->elemType();
    if (elementType == nullptr) {
        return nullptr;
    }
    const std::vector<int64_t> extents = extentsOf(array);
    return camel::core::type::ArrayType::create(
        const_cast<camel::core::type::Type *>(elementType),
        std::span<const int64_t>(extents));
}

::Array *copyUntyped(const ::Array *array) {
    const std::vector<int64_t> extents = extentsOf(array);
    ::Array *copy                      = ::Array::create(
        camel::core::mm::autoSpace(),
        static_cast<const camel::core::type::ArrayType *>(nullptr),
        std::span<const int64_t>(extents));
    const uint64_t count = array->numel();
    for (uint64_t i = 0; i < count; ++i) {
        copy->setSlot(i, array->getSlot(i), nullptr);
    }
    return copy;
}

} // namespace

::Array *setElement(::Array *array, size_t index, slot_t value) {
    const camel::core::type::ArrayType *arrayType = arrayTypeOf(array);
    if (array->count() == 1 && array->writableInPlace()) {
        array->setSlot(index, value, arrayType);
        return array;
    }

    ::Array *copy =
        arrayType != nullptr
            ? static_cast<::Array *>(array->clone(camel::core::mm::autoSpace(), arrayType, false))
            : copyUntyped(array);
    copy->setSlot(index, value, arrayType);
    return copy;
}

} // namespace camel::rt::heap::detail