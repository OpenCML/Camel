// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once
#include "camel/core/module/builtin.h"
class DebugModule : public camel::core::module::BuiltinModule {
  public:
    DebugModule(camel::core::context::context_ptr_t ctx);
    ~DebugModule() override = default;
    bool load() override;
    static camel::core::module::module_ptr_t create(camel::core::context::context_ptr_t ctx);
};