// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"

#include <new>
#include <source_location>
#include <type_traits>
#include <utility>

namespace camel::rt {

/// The runtime's value allocation entry (design value representation 1.4): allocate one value from
/// the non-moving heap the V1 collector leaves, construct it in place, and record the site in a
/// debug build. The value starts with one holder, so the caller owns one count.
///
/// `makeAt` is the entry with a site the caller already has (a factory that took a source_location
/// from its own caller); `make` is the convenience form whose site is the call into this header.
/// A variadic function cannot take a defaulted `std::source_location` after its pack, so a caller
/// that wants its own site passes it to `makeAt`.
template <typename T, typename... Args>
T *makeAt(const std::source_location &site, Args &&...args) {
    static_assert(
        std::is_base_of_v<camel::core::rtdata::Object, T>,
        "rt::make allocates a runtime value, which derives from rtdata::Object");
    camel::core::mm::IAllocator &allocator = camel::core::mm::autoSpace();
    void *memory                           = allocator.alloc(sizeof(T), alignof(T));
    if (!memory) {
        throw std::bad_alloc();
    }
    T *value = new (memory) T(std::forward<Args>(args)...);
#ifndef NDEBUG
    recordAllocation(value, site);
#else
    (void)site;
#endif
    return value;
}

template <typename T, typename... Args> T *make(Args &&...args) {
    return makeAt<T>(std::source_location::current(), std::forward<Args>(args)...);
}

} // namespace camel::rt