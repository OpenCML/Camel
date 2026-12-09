// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The module declares nothing: the unordered counterparts of `foreach` and `reduce` that it used to
 * hold are written by the program itself, as an `each` (the design names the old spelling in
 * `docs/design/repetition/README.cn.md`). It registers no operator, has no kernel, no executor and
 * no resource of its own, and its whole content is `stdlib/para.cml`, the declaration module beside
 * it (design principles 6.4), which is now a page of text. It stays registered so that `import
 * para` resolves and the standard library's module list keeps its row; `rendezvous`, the one
 * operator that did have a kernel here, left for `test_support`.
 */

#include "module.h"

using namespace camel::core::context;
using namespace camel::core::module;

ParaModule::ParaModule(context_ptr_t ctx) : BuiltinModule("para", ctx) {}

module_ptr_t ParaModule::create(context_ptr_t ctx) { return std::make_shared<ParaModule>(ctx); }

bool ParaModule::load() {
    if (loaded_)
        return true;
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_para(Context *ctx) { return new ParaModule(ctx->shared_from_this()); }
}