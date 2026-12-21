// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

namespace camel {

#ifdef NDEBUG
inline constexpr bool kDebugBuild = false;
#else
inline constexpr bool kDebugBuild = true;
#endif

} // namespace camel

#define EXEC_WHEN_DEBUG(code)                                                                      \
    do {                                                                                           \
        if constexpr (::camel::kDebugBuild) {                                                      \
            code;                                                                                  \
        }                                                                                          \
    } while (0)
