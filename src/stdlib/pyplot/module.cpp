// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/other.h"
#include "camel/core/type/resolver.h"
#include "executor.h"
#include "operators.h"
#include "src/stdlib/python/embed.h"

#include "registrations.gen.h"
#include <exception>
#include <string>

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::type;

// The module exports no operator group of its own: `plot` is declared in `stdlib/pyplot.cml`,
// which is the one source of its signature (design principles 9.4).
// The C++ side keeps the kernel, the executor and the operator traits.
PyplotModule::PyplotModule(context_ptr_t ctx) : BuiltinModule("pyplot", ctx) {}

module_ptr_t PyplotModule::create(context_ptr_t ctx) { return std::make_shared<PyplotModule>(ctx); }

void ensurePyplotInterpreter() {
    try {
        camel::pyembed::ensureInitialized();
    } catch (const std::exception &e) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::string(
                "Failed to initialise pyplot's embedded Python interpreter at its first "
                "use: ") +
                e.what());
    }
}

bool PyplotModule::load() {
    if (loaded_)
        return true;
    // `import` executes no code (design principles 3.1): loading registers the executor and the
    // purity of the operator, which the declaration loader needs, and nothing that touches CPython.
    // The interpreter is created by the first `plot` (`ensurePyplotInterpreter`), or attached to
    // when `python` created it first.
    ::camel::registrations::pyplot::installExecutorFactories(context_);
    // The purity of the module's operator (design principles 3.3). `plot` writes an image file
    // (or opens a window when matplotlib shows one): no pass may fold, merge or drop the call.
    // Without this entry the declaration loader refuses a body-less declaration of `pyplot:plot`
    // (`Builder::declareNativeOperator`,
    // src/compile/src/gir/builder_modules.cpp#declareNativeOperator).
    camel::core::OperatorTable::instance().declare("pyplot", {{"plot", false}});
    // What it touches: the image file, which is the file system under the name the fs module
    // declares. The image is computed from the data it is handed, so the file is written and not
    // read (`uses var fs`): that the file it names may already be there does not make the call
    // read it. The window it opens instead when matplotlib shows one is the same statement for
    // the record: both are outside the program, and two calls keep the order they are written in.
    camel::core::OperatorTable::instance().declareResources(
        "pyplot",
        {{"plot", camel::core::sem::externalAmbient("fs", camel::core::sem::AccessMode::Write)}});
    loaded_ = true;
    return true;
}

extern "C" {

Module *camel_module_create_pyplot(Context *ctx) {
    return new PyplotModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(pyplot, "pyplot", createPyplotExecutor);
