// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/module/builtin.h"
#include "camel/core/operator_names.h"

class GlobalsBuiltinModule : public camel::core::module::BuiltinModule {
  public:
    GlobalsBuiltinModule(camel::core::context::context_ptr_t ctx);
    virtual ~GlobalsBuiltinModule() = default;

    virtual bool load() override;

    /// The protocol this module answers on: the one the core names its operators with
    /// (`kCoreOperatorProtocol`, `std`), and no other. The core's operators are this module's, so
    /// the name they carry is answered here and nowhere else: a module of its own that writes it
    /// names an operator it does not implement, and the declaration is refused.
    std::vector<std::string> operatorProtocols() const override {
        return {std::string(camel::core::kCoreOperatorProtocol)};
    }

    void exportBinaryOp(const std::string &name, const std::string &uri);
    void exportAssnOp(const std::string &name, const std::string &uri);

    static camel::core::module::module_ptr_t create(camel::core::context::context_ptr_t ctx);
};
