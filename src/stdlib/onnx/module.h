// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The onnx module: translates Camel functions into ONNX models.
 *
 *   onnx.model(fn, example[, dynamic_axes][, target])   the model, as a value
 *   onnx.save<out: path>(model)                         the model, written to a file
 *   onnx.run<model>(args)                               the model, run
 *   onnx.supported_operators()
 *
 * `model` translates `fn` applied to a tensor with `example`'s dtype and shape, leaving the
 * listed input axes dynamic. The translation is a value, and its bytes are the ONNX file (see
 * model.h): writing them is `save`'s business. The `onnx::export_model` pass writes the same bytes
 * for a program's entry function.
 */

#pragma once

#include "camel/core/module/builtin.h"

class OnnxModule : public camel::core::module::BuiltinModule {
  public:
    OnnxModule(camel::core::context::context_ptr_t ctx);
    ~OnnxModule() override = default;
    bool load() override;
    static camel::core::module::module_ptr_t create(camel::core::context::context_ptr_t ctx);
};
