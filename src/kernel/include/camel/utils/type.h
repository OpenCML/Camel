// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/assert.h"
#include "camel/utils/debug.h"

#include <format>
#include <memory>
#include <type_traits>
#include <typeinfo>

namespace TypeTraits {

template <typename Target, typename Source> bool is_instance_of(Source *ptr) {
    static_assert(std::has_virtual_destructor_v<Source>, "Source must be a polymorphic type");
    return dynamic_cast<Target *>(ptr) != nullptr;
}

template <typename Target, typename Source> Target *as_ptr(Source *ptr) {
    static_assert(std::has_virtual_destructor_v<Source>, "Source must be a polymorphic type");

    EXEC_WHEN_DEBUG({
        if (dynamic_cast<Target *>(ptr) == nullptr) {
            ASSERT(
                false,
                std::format(
                    "Pointer type cast failed: cannot cast from {} to {}",
                    typeid(Source).name(),
                    typeid(Target).name()));
        }
    });

    return static_cast<Target *>(ptr);
}

template <typename Target, typename Source>
bool is_shared_instance_of(const std::shared_ptr<Source> &ptr) {
    return std::dynamic_pointer_cast<Target>(ptr) != nullptr;
}

/// A static cast, checked in a Debug build: a `Source` that is not also a `Target` stops there
/// rather than reading the wrong object after the cast.
template <typename Target, typename Source>
std::shared_ptr<Target> as_shared(const std::shared_ptr<Source> &ptr) {
    EXEC_WHEN_DEBUG({
        if (!is_shared_instance_of<Target, Source>(ptr)) {
            ASSERT(
                false,
                std::format(
                    "Shared pointer type cast failed: cannot cast from {} to {}",
                    typeid(Source).name(),
                    typeid(Target).name()));
        }
    });
    return std::static_pointer_cast<Target>(ptr);
}

template <template <typename...> class Template, typename T>
struct is_instance_of_template : std::false_type {};

template <template <typename...> class Template, typename... Args>
struct is_instance_of_template<Template, Template<Args...>> : std::true_type {};

} // namespace TypeTraits

namespace tt = TypeTraits;
