// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The test channel: the passes a plan names as `test::<name>`, which no program can reach.
 *
 * These passes used to be compiled into libcamel, by the `lib_module` block's glob over
 * this directory. That put the whole test surface inside the language's own library: every one of
 * them shipped with every program, and a symbol one of them needed became an export of libcamel
 * whether or not anything in the language used it. They are their own `.cmo` now, on the same
 * footing as `test_support`, and libcamel carries none of them.
 *
 * Two things make that safe, and neither is a registration written here:
 *
 *   * the passes register themselves when this library is loaded -- each implementation file ends
 *     with a `PassKernel` in an anonymous namespace, whose constructor calls
 *     `registerModulePass("test:<name>", ...)` against libcamel's registry, and a `.cmo` is a
 *     shared library whose static initialisers run when it is opened;
 *   * the pipeline opens it on demand: a pass name of the form `<module>::<pass>` that no loaded
 *     implementation answers is looked up by importing that module and asking again
 *     (`src/kernel/execute/pass.cpp#resolvePassWithModule`). So `camel program.cml
 *     test::bounds_flip` loads `test.cmo` the same way `tiles::compile` loads `tiles.cmo`, and a
 *     program that names no `test::` pass never loads it.
 *
 * This module declares nothing. The passes are not names a program exports into a module, no `.cml`
 * declares them, and the pass-declaration check exempts the `test` module for exactly that reason:
 * `isTestOnly` reads the module name (`test/tools/check-pass-declarations.mjs`). A `.cml` here
 * would have to spell out fifty signatures that exist to be called by a plan and nothing else.
 *
 * Two of the passes are not here, and they are the ones a case gives a `.cml` of its own:
 * `test::params` and `test::declared` are compiled into libcamel, from
 * `src/stdlib/std/selftest/params_test_passes.cpp`. A case runs them with `-I .` and its own
 * `test.cml`, which declares the parameters, and a declaration in one place is paired with an
 * implementation in another only when the kernel is already registered -- in this library, opening
 * `test.cmo` answers the name with the case's declaration module, which declares the pass and
 * exports nothing, so the pipeline refuses it. The comment on that file says the same thing from
 * its side.
 */

#include "pass_kernels.test.generated.h"
#include "registrations.gen.h"
#include "camel/core/context/context.h"
#include "camel/core/module/builtin.h"

using namespace camel::core::context;
using namespace camel::core::module;

#if defined(CAMEL_TEST_WITH_TENSOR)
namespace camel::tensor::passes {
void registerTensorIndexEvalTestPass();
}
#endif
#if defined(CAMEL_TEST_WITH_GRAPH)
namespace camel::graphmod {
void registerGraphProbeTestPass();
}
#endif
#if defined(CAMEL_TEST_WITH_TILES)
namespace camel::tiles {
void registerTilesRegionTestPasses();
}
#endif

namespace {

class TestPassesModule final : public BuiltinModule {
  public:
    explicit TestPassesModule(context_ptr_t ctx) : BuiltinModule("test", ctx) {}
    ~TestPassesModule() override = default;

    /// Nothing to set up: the passes are in this library's static initialisers, and this module
    /// exists so the loader has a name to answer and a file to open. It is not a formality -- the
    /// load is what the loader counts as "this module is usable", and a `test::` name that resolves
    /// to a module which refused to load is an error the pipeline reports, not a pass it skips.
    bool load() override {
        // The passes moved so far are registered by the table generated from the macros in this
        // directory, walked here: nothing registers while the library loads.
        ::camel::pass_kernels::test::installAll();
        // The passes moved here from the modules they test: they are registered by name, without a
        // `.cml` declaration, and only when the module that supplies their callbacks is built.
#if defined(CAMEL_TEST_WITH_TENSOR)
        camel::tensor::passes::registerTensorIndexEvalTestPass();
#endif
#if defined(CAMEL_TEST_WITH_GRAPH)
        camel::graphmod::registerGraphProbeTestPass();
#endif
#if defined(CAMEL_TEST_WITH_TILES)
        // The region passes outline calls to callbacks that the tiles module owns, and the
        // scheduler resolves those calls through that module's executor. The module has to be
        // loaded before the run, not discovered while executing an outlined call.
        context_->importModule("tiles");
        camel::tiles::registerTilesRegionTestPasses();
#endif
        // The executor factories this module's passes answer protocols with, from the table the
        // macros in this directory generate: a protocol appears when this module is installed, and
        // the registration names this module as its owner.
        ::camel::registrations::test::installExecutorFactories(context_);
        loaded_ = true;
        return true;
    }
};

} // namespace

extern "C" {
Module *camel_module_create_test(Context *ctx) { return new TestPassesModule(ctx->shared_from_this()); }
}