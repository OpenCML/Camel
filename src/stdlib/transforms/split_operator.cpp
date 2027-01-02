// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `split(f)` as an operator of the `transforms` module (see split_operator.h).
 *
 * The wiring is `vmap`'s, copied rather than shared: a type resolver, a kernel and the two
 * registrations (module.cpp exports the group and declares the operator). What is *not* copied is
 * the work: the kernel calls `buildSplitGraph` (split.cpp), which is the one place that knows what
 * the two halves of a lifted function are, and answers with the pair of function values naming the
 * graphs it built.
 */

#include "split_operator.h"

#include "closure_table.h"
#include "readings.h"
#include "refusal_text.h"
#include "split.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/writings.h"
#include "camel/utils/type.h"

#include <format>
#include <iostream>
#include <optional>
#include <string>

namespace camel::transforms {

namespace {

namespace mm = camel::core::mm;
using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::toSlot;
using camel::core::type::FuncTypeResolver;
using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;

/// The type of `split(f)` for a function of this type: the call answers the forward half, whose own
/// call answers `(result, lin)` with `lin` an ordinary function of the tangents. nullptr when the
/// function is outside what the step takes. The residuals are `lin`'s closure, so no position in this
/// signature states them: with no graph there is nothing to name, and the count a reading states comes
/// from the graph (`residuals=`).
FunctionType *splitOperatorSignature(FunctionType *function, bool reverse) {
    if (function == nullptr) {
        return nullptr;
    }
    const SplitHalves halves = splitHalvesWith(function, nullptr);
    if (halves.pair == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    auto *forward = reverse ? reverseCutType(halves.forward, halves.backward) : halves.forward;
    if (!forward)
        return nullptr;
    factory.setExitType(forward);
    // The operator value is the callee of the call of the half it answers, and a call is judged by
    // the clause its callee states: the operator states the lifted function's own.
    return factory.build()->withResources(function->resources());
}

/// split: a lifted function in, its forward half out. `f`'s every parameter is `Lift<T> = (T, Tangent)`
/// and its result is `(result, tangent)`, so the forward half takes the values and answers
/// `(result, lin)`, where `lin` is the backward half closed over the residuals and takes the tangents.
class SplitResolver final : public FuncTypeResolver {
    bool reverse_;

  public:
    explicit SplitResolver(bool reverse = false) : reverse_(reverse) {}
    std::optional<FunctionType *> resolve(
        const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        FunctionType *signature =
            splitOperatorSignature(tt::as_ptr<FunctionType>(norm[0]), reverse_);
        if (signature == nullptr) {
            return std::nullopt;
        }
        return signature;
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        (void)normStatics;
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        // The reason only: no graph, so `lin` captures nothing and there is nothing to name.
        const SplitHalves halves = splitHalvesWith(tt::as_ptr<FunctionType>(norm[0]), nullptr);
        if (!halves.why.empty()) {
            return halves.why;
        }
        return std::nullopt;
    }

    /// The text is the one the declaration writes (`stdlib/signatures/transforms.cml`), and it is used
    /// for one thing: naming the overload in a refusal that lists what the operator accepts. No
    /// position in it states the residuals -- they are `lin`'s closure, and the count the step prints
    /// comes from the graph (`residuals=`).
    std::string signature() const override {
        if (reverse_)
            return "(f: (float, float) => (float, float)) => (float) => (float, (float) => "
                   "(float,))";
        return "(f: (float, float) => (float, float)) => (float, float) => (float, (float) => float)";
    }

    bool parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm)
        const override {
        with.clear();
        norm = {"f"};
        return true;
    }
};

/// split(f) at run time: the forward half, as a function value. `f`'s graph is read, never changed.
template <bool Reverse> slot_t splitKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "transforms: split needs a function value");
    }
    camel::runtime::requireSingleWriting(*function, ctx, Reverse ? "split_transpose" : "split");
    const SplitGraph built = buildSplitGraph(ctx.shared_from_this(), function, readings());
    if (built.forward == nullptr || built.backward == nullptr) {
        raiseRefusal(TransformName::Split, built.stop);
    }
    camel::runtime::ProgramHold forwardProgram(ctx, built.program);
    camel::runtime::GCGraph *forwardGraph = built.forward;
    if constexpr (Reverse) {
        StagedSplit staged = stageSplitPullback(ctx, built);
        forwardProgram     = std::move(staged.program);
        forwardGraph       = staged.forward;
    }
    // The reverse cut commits a version of the forward half of its own, and the function value
    // names the graph of the program it is made in: the graph that program holds, not the version
    // this build started from.
    // The external cut's forward half closes over every capture of the lifted value: the values and
    // the directions of a moved closure's captures alike -- both are values the call already holds,
    // and the directions close `lin` beside the residuals. The value it hands out
    // carries the source's closure tuple whole.
    const camel::core::type::TupleType *closureType = function->tupleType();
    // The forward half keeps the module names of the value it was made from, in the environment-
    // table set of the program its graph was built in.
    auto *forwardFunction = ::Function::create(
        forwardGraph,
        closureType,
        mm::autoSpace(),
        closureTableFor(
            forwardProgram,
            function,
            "the forward split value has no module table in the program it was made in"));
    if (::Tuple *closure = function->tuple()) {
        for (size_t i = 0; i < closure->size(); ++i) {
            forwardFunction->tuple()->set<slot_t>(i, closure->get<slot_t>(i), closureType);
        }
    }
    // The answer is the forward half alone: `fwd(x)` is `(y, lin)`, and `lin` is built inside that
    // graph, closed over the residuals the call computes. The backward
    // graph is reachable only through that `lin`, which is why the call hands out no second value.
    printSplitCallReading(readings(), function->graph()->name());
    return toSlot<::Function *>(forwardFunction);
}

} // namespace

const std::vector<oper_group_ptr_t> &splitOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        OperatorGroup::create("split", {{"transforms:split", std::make_shared<SplitResolver>()}}),
        OperatorGroup::create(
            "split_transpose",
            {{"transforms:split_transpose", std::make_shared<SplitResolver>(true)}}),
    };
    return groups;
}

void printSplitCallReading(std::ostream &os, std::string_view function) {
    os << "REINTERP split function=" << function << '\n';
}

std::unordered_map<std::string, operator_t> splitOperatorKernels() {
    return {
        {"split", &splitKernel<false>},
        {"split_transpose", &splitKernel<true>},
    };
}

void registerSplitOperatorMetadata() {
    for (const std::string name : {"split", "split_transpose"}) {
        const auto uri = "transforms:" + name;
        auto &table    = camel::core::OperatorTable::instance();
        table.set(uri, {.pure = true, .readsGraphs = true, .macro = true, .foldable = false});
        table.declareCallForm(
            uri,
            {.name = name, .minArgs = 1, .withCount = 0, .declaredByModule = true});
    }
}

} // namespace camel::transforms
