// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <cstddef>
#include <cstdint>

namespace camel::core::rtdata {

/// State the size a value of `kind` is allocated with. Called once per value a class makes (the
/// base constructor passes its own `sizeof`), so a kind is stated by the class that makes it and
/// cannot lag behind the first value of that kind.
void noteKindSize(ValueKind kind, uint32_t size) noexcept;

} // namespace camel::core::rtdata

namespace camel::core::mm {

inline constexpr size_t kValueKindCount =
    static_cast<size_t>(rtdata::ValueKind::StaticProgramFunction) + 1;

/// State a kind's size from `rtdata::noteKindSize`, which is what a value's constructor calls.
/// Declared here so the table and the function that fills it live in one translation unit.
void stateKindSize(rtdata::ValueKind kind, uint32_t size) noexcept;

/// The payload bytes to state when a value is released: the size derived for it, from its kind and
/// its own fields. The kind's entry is the class's `sizeof`; the kinds whose payload varies add
/// what that value's fields say (a string's length, an array's rank and the inline bytes it was
/// created with, a table's slot count). No value records its own size, and the block header the
/// allocator wrote is the second, independent answer the release compares this one against
/// (mm/alloc/free_list.h).
uint32_t sizeForFree(rtdata::ValueKind kind, const rtdata::Object *object);

/// The size a value of `kind` is allocated with: the class's `sizeof`, which is the fixed part of
/// every answer above and the whole answer for a kind that does not vary. A kind nobody stated is
/// an error rather than a guess -- kind 0 included, so an object that is not a value (a `Program`,
/// a frame) is refused loudly instead of being sized.
uint32_t sizeForKind(rtdata::ValueKind kind);

/// Whether the kernel's own kinds all have a size. Called before the first sweep: a missing
/// registration is otherwise neither a compile error nor a run error until a rare path asks for
/// that kind, which is the wrong time to learn it. Module kinds are stated by their own classes at
/// construction, so a module that has not made a value yet has none to size.
void requireKernelKindsSized();

} // namespace camel::core::mm
