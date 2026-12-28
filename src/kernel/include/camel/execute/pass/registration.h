// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The registry of pass kernels: **the operator's URI -> the C++ implementation**.
 *
 * A pass is a function of the standard library (design principles 10.1): its name, its
 * documentation and its parameters are one body-less declaration in `stdlib/<module>.cml`, and
 * the pipeline resolves a name by module and function. What C++ contributes is the implementation
 * and nothing else, and it contributes it from the file that implements the pass, as a
 * `CAMEL_PASS_KERNEL` invocation:
 *
 *     // src/stdlib/std/stats/stats.cpp
 *     CAMEL_PASS_KERNEL(statsKernel, "std:stats", camel::execute::makePass<GraphStatsPass>());
 *
 * Nothing registers while the library loads. The build step collects the macros into one table per
 * loader -- `camel::boot()` walks the kernel's, and the standard module's `load()`
 * walks the ones under `src/stdlib/std` -- so a table is exactly the kernels of the library that
 * carries it.
 *
 * The string is the operator's URI, not the source name a pipeline writes: `std::opt` is the name,
 * `std:opt` is the URI, and `std::cxx::cse` is the name of the URI `std:cxx::cse` (only the first
 * `::` is the module separator, so the rest of the name keeps its `::`). The declaration is the one
 * place a name and a URI meet (`from 'module:name'`, pass_declarations.h), and the kernel is filed
 * on the operator's entry: one table of what an operator is, and no registry of implementations
 * beside it. A pass whose name no declaration covers -- a test-only pass, a pass written in Camel
 * -- names its operator by its own `module:name`.
 */

#pragma once

#include "params.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace camel::execute {

/// The pass's own reading of a parameter value its declaration's type accepted (`ParamRefusal`):
/// the pipeline asks it while it reads the call, before the pass is built. A named type, and not
/// the `std::function` spelled out at each parameter that carries one, because the flag beside it
/// is a `bool`: a function written in that position converts to `bool` too, so an overload that
/// takes both reads the check as the flag. That is how `PassKernel("std:opt", maker,
/// settleRunsRefusal)` came to register the pass as reading tag facts and without its refusal, and
/// `settle_runs=0` reached the engine instead of being refused where it is written. The templates
/// below read a check from a parameter a `bool` cannot bind, and `PassParamCheck` is what they hand
/// it to.
using PassParamCheck = std::function<std::optional<ParamRefusal>(const PassArgs &)>;

/// Registers the implementation of the pass whose operator URI is `operatorUri` (`std:gir`,
/// `tensor:fuse`, `test:bounds_flip`) on that operator's entry. One operator, one kernel: a second
/// registration of the same URI is ignored (`registerModulePass`, camel/execute/pass/params.h).
///
/// This is what `PassKernel` calls; it is public because a file that has to decide at run time
/// which implementation it registers (the Camel pass of a module,
/// `src/kernel/execute/camel_pass.cpp`) cannot use the load-time object.
void registerPassKernel(const std::string &operatorUri, PassMaker make, bool readsTags = false);

/// Registers a pass whose parameters are a list in C++ and not a declaration: a test-only pass
/// (`test::params`), the one list the pass-declaration guard allows and pins by count. The name
/// and the implementation are registered the same way as any other kernel.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make, std::vector<PassParam> params);

/// Registers a pass that refuses some values its declaration's type accepts: the pipeline asks
/// `checkParams` when it reads a call of the pass, before the pass is built.
void registerPassKernel(const std::string &operatorUri, PassMaker make, PassParamCheck checkParams);

/// Registers a pass that both checks its parameters and reads tag facts.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make, PassParamCheck checkParams, bool readsTags);

/// The same, for a check written where it is registered (a free function named beside the
/// implementation, or a lambda). A template that a `bool` and a `PassParamCheck` cannot bind, so
/// the overloads above stay the only reading of a check: a check written as a function is an exact
/// match here, while the `bool` overload above would need a conversion to see it -- which is how
/// `PassKernel("std:opt", maker, settleRunsRefusal)` was read as `readsTags`.
template <
    class Check, class = std::enable_if_t<
                     !std::is_same_v<std::decay_t<Check>, PassParamCheck> &&
                     !std::is_same_v<std::decay_t<Check>, bool> &&
                     std::is_invocable_r_v<std::optional<ParamRefusal>, Check &, const PassArgs &>>>
void registerPassKernel(
    const std::string &operatorUri, PassMaker make, Check checkParams, bool readsTags = false) {
    registerPassKernel(
        operatorUri,
        std::move(make),
        PassParamCheck(std::move(checkParams)),
        readsTags);
}

/// One kernel, registered when the program loads, from the source file that implements the pass.
/// The object is the whole of what a pass contributes from C++: `operatorUri` is the operator's URI
/// (`std:stats`, not the source name `std::stats` a pipeline writes), `make` builds the
/// implementation from the parameters the declaration resolved, and `readsTags` says the pass
/// reads tag facts (so a tag's `read_by` may name it).
class PassKernel {
  public:
    PassKernel(const char *operatorUri, PassMaker make, bool readsTags = false) {
        registerPassKernel(operatorUri, std::move(make), readsTags);
    }
    PassKernel(const char *operatorUri, PassMaker make, std::vector<PassParam> params) {
        registerPassKernel(operatorUri, std::move(make), std::move(params));
    }
    /// The pass refuses some values its declaration's type accepts, and says so here, beside the
    /// implementation: the pipeline asks this while it reads the call, so the refusal lands on the
    /// parameter word and the pass is never built with a value it refuses (Params.h,
    /// `ParamRefusal`).
    PassKernel(const char *operatorUri, PassMaker make, PassParamCheck checkParams) {
        registerPassKernel(operatorUri, std::move(make), std::move(checkParams));
    }
    /// Both facts at once: the pass refuses some values its declaration's type accepts and it reads
    /// tag facts (see the two constructors above).
    PassKernel(
        const char *operatorUri, PassMaker make, PassParamCheck checkParams, bool readsTags) {
        registerPassKernel(operatorUri, std::move(make), std::move(checkParams), readsTags);
    }
    /// A check written as a function, taken here and not by the `bool` constructor above, which a
    /// function would also fit: this is an exact match for the check and the `bool` one is a
    /// conversion.
    template <
        class Check,
        class = std::enable_if_t<
            !std::is_same_v<std::decay_t<Check>, PassParamCheck> &&
            !std::is_same_v<std::decay_t<Check>, bool> &&
            std::is_invocable_r_v<std::optional<ParamRefusal>, Check &, const PassArgs &>>>
    PassKernel(const char *operatorUri, PassMaker make, Check checkParams, bool readsTags = false) {
        registerPassKernel(
            operatorUri,
            std::move(make),
            PassParamCheck(std::move(checkParams)),
            readsTags);
    }
};

/// The maker of a pass constructed as `Pass(context, args...)`: the implementation's constructor
/// takes the context and whatever a `with`-parameter list was read into (`makePass<GcTupleMembers>(
/// true)`). A pass whose maker reads its parameters is written as the lambda itself:
///
///     PassKernel profileKernel("std:profile", [](const context_ptr_t &ctx, const PassArgs &args) {
///         ...
///     });
template <class Pass, class... Args> PassMaker makePass(Args &&...args) {
    return [arguments = std::tuple<Args...>(std::forward<Args>(args)...)](
               const camel::core::context::context_ptr_t &ctx,
               const PassArgs &) -> std::unique_ptr<GraphIRPass> {
        return std::apply(
            [&](const auto &...unpacked) { return std::make_unique<Pass>(ctx, unpacked...); },
            arguments);
    };
}

/// A file a pass writes to is a `string?` parameter: null (left out) writes none, which the passes
/// read as the empty path.
std::string pathArgument(const PassArgs &args, const std::string &name);

/// The `constant_budget` parameter of the passes that fold (design principles 10.5): the bytes of
/// constants folding may materialize in a graph. A negative value is read as 0, which materializes
/// none of them. Its declaration is in stdlib/std.cml.
size_t constantBudgetOf(const PassArgs &args);

/// The `settle_runs` parameter of `std::opt`: how many runs of the rewrite in a row may each change
/// the same graph before the pass reports that the rewrite does not settle (see SettleStreak in
/// camel/passes/opt/config.h).
size_t settleRunsOf(const PassArgs &args);

} // namespace camel::execute

/// A pass kernel, registered by the library's install entry and not while the library loads.
///
/// The object this replaces was a namespace-scope `const PassKernel`, whose constructor registered
/// the kernel as the library was loaded. That made what a library contributes depend on the linker:
/// a static library takes only the object files something references, so a pass nobody calls by
/// name contributed nothing, and it contributed nothing silently -- no error, no entry, just a pass
/// that was never there.
///
/// This macro defines a function instead, and nothing runs at load time. `scripts/generate-pass-
/// kernel-registry.mjs` reads every use of it under `src/` and writes one table per loader
/// (`pass_kernels.<table>.generated.h` / `.cpp`): the kernel's own table, which
/// `camel_install_kernel_analysis()` walks, and the standard module's, which `camel_install_std()`
/// walks; a module's table is walked by the module's own load entry. The macro is the whole of the
/// fact: there is no second list to keep in step, and a kernel
/// whose macro the table does not carry is a check failure rather than a pass that quietly is not
/// there.
///
///     CAMEL_PASS_KERNEL(gcSnapshotKernel, "std:gc::snapshot", makePass<GcSnapshotPass>());
///
/// The arguments after the URI are the ones `registerPassKernel` takes (`make`, `readsTags`,
/// `PassParamCheck`), so a kernel that refuses parameters says so here, the way it did in the
/// object.
#define CAMEL_PASS_KERNEL(name, uri, ...)                                                          \
    namespace camel::pass_kernels {                                                                \
    void camelRegisterPass_##name() {                                                              \
        ::camel::execute::registerPassKernel(uri __VA_OPT__(, ) __VA_ARGS__);                      \
    }                                                                                              \
    }
