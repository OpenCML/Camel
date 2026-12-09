// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "module.h"

namespace camel::core::module {

/// The built-in modules a context can load by name, each as the function that makes it. The
/// kernel owns the table and no module in it; the layer that owns the modules fills it while the
/// program loads (src/stdlib/std/builtin/modules/factories.cpp).
std::unordered_map<
    std::string, std::function<std::shared_ptr<Module>(camel::core::context::context_ptr_t ctx)>> &
builtinModuleFactories();

/// The macro a built-in module's factory is written with. A unit that fills the table above writes
/// one `CAMEL_BUILTIN_MODULE` per module it carries, and `scripts/gen-registrations.mjs` collects
/// them into that unit's `registrations.gen.*` table, which the unit's install entry walks:
///
///     CAMEL_BUILTIN_MODULE(globals, "", GlobalsBuiltinModule::create);
///
/// `protocol` is the name a program loads the module by, and `make` is called with the context the
/// module is built for. The macro defines a function, and nothing fills the table while the library
/// loads, so a module is in the table exactly when the code that makes it is compiled in.
#define CAMEL_BUILTIN_MODULE(name, protocol, ...)                                                  \
    namespace camel::builtin_modules {                                                             \
    void camelBuiltinModule_##name() {                                                             \
        ::camel::core::module::builtinModuleFactories()[protocol] =                                \
            [](::camel::core::context::context_ptr_t ctx) { return __VA_ARGS__(ctx); };            \
    }                                                                                              \
    }

class BuiltinModule : public Module {
  public:
    BuiltinModule(const std::string &name, camel::core::context::context_ptr_t ctx)
        : Module(name, "", ctx) {}
    virtual ~BuiltinModule() = default;

    virtual bool load() = 0;
};

} // namespace camel::core::module
