// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/module/builtin.h"

namespace camel::core::module {

std::unordered_map<
    std::string, std::function<std::shared_ptr<Module>(camel::core::context::context_ptr_t ctx)>> &
builtinModuleFactories() {
    static std::unordered_map<
        std::string,
        std::function<std::shared_ptr<Module>(camel::core::context::context_ptr_t)>>
        factories;
    return factories;
}

} // namespace camel::core::module
