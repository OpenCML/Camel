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
/// `makeSizedAt` (camel/core/rt/make.h) is the sized entry a value factory uses: it takes the
/// storage size and alignment the factory chose, not sizeof(T), and keeps the class's private
/// constructor and invariants inside the factory. `makeAt` is the fixed-size form with a site the
/// caller already has; `make` is the convenience form whose site is the call into this header.
/// A variadic function cannot take a defaulted `std::source_location` after its pack, so a caller
/// that wants its own site passes it to `makeAt`.
template <typename T, typename... Args>
T *makeAt(const std::source_location &site, Args &&...args) {
    static_assert(
        std::is_base_of_v<camel::core::rtdata::Object, T>,
        "rt::make allocates a runtime value, which derives from rtdata::Object");
    return makeSizedAt<T>(site, sizeof(T), alignof(T), [&](void *memory) -> T * {
        return new (memory) T(std::forward<Args>(args)...);
    });
}

template <typename T, typename... Args> T *make(Args &&...args) {
    return makeAt<T>(std::source_location::current(), std::forward<Args>(args)...);
}

} // namespace camel::rt