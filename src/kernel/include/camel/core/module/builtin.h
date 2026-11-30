// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "module.h"

namespace camel::core::module {

/// The built-in modules a context can load by name, each as the function that makes it. The
/// kernel owns the table and no module in it; the layer that owns the modules fills it while the
/// program loads (src/stdlib/std/builtin/modules/factories.cpp).
std::unordered_map<
    std::string, std::function<std::shared_ptr<Module>(camel::core::context::context_ptr_t ctx)>>
    &builtinModuleFactories();

class BuiltinModule : public Module {
  public:
    BuiltinModule(const std::string &name, camel::core::context::context_ptr_t ctx)
        : Module(name, "", ctx) {}
    virtual ~BuiltinModule() = default;

    virtual bool load() = 0;
};

} // namespace camel::core::module
