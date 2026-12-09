// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * SHA-256 of a binary value: the one operator `hash:sha256_bytes`. `sha256` of a text is written in
 * Camel in `stdlib/hash.cml`, as the digest of the text's UTF-8 bytes.
 *
 * The signatures are written once, in the declaration module `stdlib/hash.cml` (design principles
 * 6.4). What is left here is what only C++ knows: the kernels in
 * operators.cpp, the executor that runs them, and the purity declared at load. The
 * operator is pure: they read no clock, no file and no generator.
 */

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "executor.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

HashModule::HashModule(context_ptr_t ctx) : BuiltinModule("hash", ctx) {}

module_ptr_t HashModule::create(context_ptr_t ctx) { return std::make_shared<HashModule>(ctx); }

bool HashModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::hash::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3).
    camel::core::OperatorTable::instance().declare(
        "hash",
        {
            {"sha256_bytes", true},
        });
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_hash(Context *ctx) { return new HashModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(hash, "hash", createHashExecutor);
