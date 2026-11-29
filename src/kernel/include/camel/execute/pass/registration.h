// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The registry of pass kernels: **the operator's URI -> the C++ implementation**.
 *
 * A pass is a function of the standard library (design principles 9.3): its name, its
 * documentation and its parameters are one body-less declaration in `stdlib/<module>.cml`, and
 * the pipeline resolves a name by module and function. What C++ contributes is the implementation
 * and nothing else, and it contributes it from the file that implements the pass:
 *
 *     // src/passes/trans/stats/stats.cpp
 *     const camel::execute::PassKernel statsKernel(
 *         "std:stats", camel::execute::makePass<GraphStatsPass>());
 *
 * The string is the operator's URI, not the source name a pipeline writes: `std::opt` is the name,
 * `std:opt` is the URI, and `std::cxx::cse` is the name of the URI `std:cxx::cse` (only the first
 * `::` is the module separator, so the rest of the name keeps its `::`). The declaration is the one
 * place a name and a URI meet (`#op('module:name')`, pass_declarations.h), and the kernel is filed
 * on the operator's entry: one table of what an operator is, and no registry of implementations
 * beside it. A pass whose name no declaration covers -- a test-only pass, a pass written in Camel
 * -- names its operator by its own `module:name`.
 */

#pragma once

#include "params.h"
#include "sched.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace camel::execute {

/// Registers the implementation of the pass whose operator URI is `operatorUri` (`std:gir`,
/// `tensor:fuse`, `test:bounds_flip`) on that operator's entry. One operator, one kernel: a second
/// registration of the same URI is ignored (`registerModulePass`, camel/execute/pass/params.h).
///
/// `scheduling` says the implementation is a `GraphSchedulePass`: the pass executes the program and
/// is a step of the pipeline, which is the fact the compiler reads where a program writes the name
/// as a function (operator_table.h, `isSchedulingPass`). `PassKernel` derives it from the maker's
/// return type, so a registration does not state it twice.
///
/// This is what `PassKernel` calls; it is public because a file that has to decide at run time
/// which implementation it registers (the Camel pass of a module, `src/execute/camel_pass.cpp`)
/// cannot use the load-time object.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make, bool readsTags = false,
    bool scheduling = false);

/// Registers a pass whose parameters are a list in C++ and not a declaration: a test-only pass
/// (`test::params`), the one list the pass-declaration guard allows and pins by count. The name
/// and the implementation are registered the same way as any other kernel.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make, std::vector<PassParam> params,
    bool scheduling = false);

/// Registers a pass that refuses some values its declaration's type accepts: the pipeline asks
/// `checkParams` when it reads a call of the pass, before the pass is built.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make,
    std::function<std::optional<ParamRefusal>(const PassArgs &)> checkParams,
    bool scheduling = false);

/// Registers a pass that both checks its parameters and reads tag facts.
void registerPassKernel(
    const std::string &operatorUri, PassMaker make,
    std::function<std::optional<ParamRefusal>(const PassArgs &)> checkParams, bool readsTags,
    bool scheduling);

namespace detail {

/// The pass a maker's type names: the pointee of what calling it answers (`unique_ptr<X>` -> `X`),
/// and `void` when the type says nothing about the pass -- a `PassMaker`, whose return is the
/// erased `GraphIRPass`, or a type that is not callable with a context and a parameter list.
template <class Maker, class = void> struct MakerPointee {
    using type = void;
};

template <class Maker>
struct MakerPointee<
    Maker,
    std::void_t<typename std::invoke_result_t<
        Maker &, const camel::core::context::context_ptr_t &, const PassArgs &>::element_type>> {
    using type = typename std::invoke_result_t<
        Maker &, const camel::core::context::context_ptr_t &, const PassArgs &>::element_type;
};

} // namespace detail

/// Whether a maker built by `makePass<X>(...)`, or a lambda that returns `std::unique_ptr<X>`,
/// names a scheduling pass: `X` is a `GraphSchedulePass`. The question is asked of the type the
/// implementation wrote, so the fact is stated once -- where the pass is implemented -- and the
/// descriptors (`PassDescriptor::scheduling`) and the operator entry's flag are read from it
/// (design principles 9.1).
template <class Maker> constexpr bool describesSchedulingPass() {
    return std::is_base_of_v<GraphSchedulePass, typename detail::MakerPointee<Maker>::type>;
}

/// One kernel, registered when the program loads, from the source file that implements the pass.
/// The object is the whole of what a pass contributes from C++: `operatorUri` is the operator's URI
/// (`std:stats`, not the source name `std::stats` a pipeline writes), `make` builds the
/// implementation from the parameters the declaration resolved, and `readsTags` says the pass
/// reads tag facts (so a tag's `read_by` may name it).
///
/// Whether the pass is a scheduling pass is not written beside the implementation: it is the type
/// of what the maker builds (`describesSchedulingPass`), so `PassKernel("std:fvm",
/// makePass<FastVMSchedPass>())` says "a scheduling pass" by the class it names and a kernel cannot
/// state it wrongly. A maker whose type says nothing -- a `PassMaker` -- states it with the
/// `scheduling` argument instead.
class PassKernel {
  public:
    /// A kernel whose maker names its pass in its return type (`makePass<X>()`, or a lambda that
    /// returns `std::unique_ptr<X>`): the pass is a scheduling pass exactly when `X` is a
    /// `GraphSchedulePass`.
    template <
        class Maker,
        class = std::enable_if_t<
            !std::is_same_v<std::decay_t<Maker>, PassMaker> &&
            std::is_invocable_v<
                Maker &, const camel::core::context::context_ptr_t &, const PassArgs &>>>
    PassKernel(const char *operatorUri, Maker make) {
        registerPassKernel(
            operatorUri, PassMaker(std::move(make)), false, describesSchedulingPass<Maker>());
    }
    /// The same, for a kernel that reads tag facts.
    template <
        class Maker,
        class = std::enable_if_t<
            !std::is_same_v<std::decay_t<Maker>, PassMaker> &&
            std::is_invocable_v<
                Maker &, const camel::core::context::context_ptr_t &, const PassArgs &>>>
    PassKernel(const char *operatorUri, Maker make, bool readsTags) {
        registerPassKernel(
            operatorUri, PassMaker(std::move(make)), readsTags, describesSchedulingPass<Maker>());
    }
    PassKernel(
        const char *operatorUri, PassMaker make, bool readsTags = false, bool scheduling = false) {
        registerPassKernel(operatorUri, std::move(make), readsTags, scheduling);
    }
    PassKernel(
        const char *operatorUri, PassMaker make, std::vector<PassParam> params,
        bool scheduling = false) {
        registerPassKernel(operatorUri, std::move(make), std::move(params), scheduling);
    }
    /// The pass refuses some values its declaration's type accepts, and says so here, beside the
    /// implementation: the pipeline asks this while it reads the call, so the refusal lands on the
    /// parameter word and the pass is never built with a value it refuses (Params.h,
    /// `ParamRefusal`).
    PassKernel(
        const char *operatorUri, PassMaker make,
        std::function<std::optional<ParamRefusal>(const PassArgs &)> checkParams,
        bool scheduling = false) {
        registerPassKernel(operatorUri, std::move(make), std::move(checkParams), scheduling);
    }
    /// Both facts at once: the pass refuses some values its declaration's type accepts and it reads
    /// tag facts (see the two constructors above). `scheduling` has no default here: a four-argument
    /// call is the constructor above, and a default would make `(name, make, checkParams, true)`
    /// mean two things.
    PassKernel(
        const char *operatorUri, PassMaker make,
        std::function<std::optional<ParamRefusal>(const PassArgs &)> checkParams, bool readsTags,
        bool scheduling) {
        registerPassKernel(
            operatorUri, std::move(make), std::move(checkParams), readsTags, scheduling);
    }
};

/// The maker of a pass constructed as `Pass(context, args...)`: the implementation's constructor
/// takes the context and whatever a `with`-parameter list was read into (`makePass<GcTupleMembers>(
/// true)`). A pass whose maker reads its parameters is written as the lambda itself:
///
///     PassKernel profileKernel("std:profile", [](const context_ptr_t &ctx, const PassArgs &args) {
///         ...
///     });
///
/// The return type is the concrete pass, not the erased `GraphIRPass` every caller reads the maker
/// through: it is what `PassKernel` reads to learn whether the pass is a scheduling pass
/// (`describesSchedulingPass`), so the answer is the class the implementation names and not a
/// second statement beside it. A `PassMaker` still takes the lambda (a `std::unique_ptr<X>`
/// converts to `std::unique_ptr<GraphIRPass>`).
template <class Pass, class... Args> auto makePass(Args &&...args) {
    return [arguments = std::tuple<Args...>(std::forward<Args>(args)...)](
               const camel::core::context::context_ptr_t &ctx,
               const PassArgs &) -> std::unique_ptr<Pass> {
        return std::apply(
            [&](const auto &...unpacked) { return std::make_unique<Pass>(ctx, unpacked...); },
            arguments);
    };
}

/// A file a pass writes to is a `string?` parameter: null (left out) writes none, which the passes
/// read as the empty path.
std::string pathArgument(const PassArgs &args, const std::string &name);

/// The `constant_budget` parameter of the passes that fold (design principles 9.6): the bytes of
/// constants folding may materialize in a graph. A negative value is read as 0, which materializes
/// none of them. Its declaration is in stdlib/std.cml.
size_t constantBudgetOf(const PassArgs &args);

/// The `settle_runs` parameter of `std::opt`: how many runs of the rewrite in a row may each change
/// the same graph before the pass reports that the rewrite does not settle (see SettleStreak in
/// camel/passes/opt/config.h).
size_t settleRunsOf(const PassArgs &args);

} // namespace camel::execute
