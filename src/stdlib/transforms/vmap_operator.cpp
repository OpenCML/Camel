// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `vmap(f)` as an operator of the `transforms` module (see vmap.h).
 *
 * The wiring is `jvp`'s, copied rather than shared: a type resolver, a kernel and the two
 * registrations (module.cpp exports the group and declares the operator). What is *not* copied is
 * the work: the kernel calls `buildVmapGraph` (vmap.cpp), which is the one place that knows what
 * `reinterp<vmap>(f)` is, and answers with the function value naming the graph it built.
 */

#include "vmap_operator.h"

#include "lift.h"
#include "readings.h"
#include "refusal_text.h"
#include "reinterp_operator.h"
#include "vmap.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/writings.h"
#include "camel/utils/assert.h"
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
using camel::core::type::Type;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;

/// The type of `vmap(f)` for a function of this type: `(f: F) => Vmap<F>`, or nullptr when the
/// function is outside what the transform builds. The parameter is named, so the type prints the way
/// the declaration writes it.
FunctionType *vmapOperatorSignature(FunctionType *function) {
    if (function == nullptr) {
        return nullptr;
    }
    // What the operator answers is the batched signature: `vmapSignature` says which functions
    // batch (one ordinary parameter, or the ports of a function a forward transform lifted), and
    // the lifted one batches to the batch of its lifted signature.
    if (function->withTypesCount() != 0 || function->normTypesCount() == 0) {
        return nullptr;
    }
    FunctionType *lifted = vmapSignature(function);
    if (lifted == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(lifted);
    return factory.build();
}

/// vmap: (f: (f32) => f32) => (f32[]) => f32[]. The lifted function takes the batch of rows and
/// answers the batch of results: `Lift<T>` is `RowsOf<T>` in and out, except that a function value
/// lifts to its lifted self (`vmap.cpp#liftedTypeOf`), not to one row holding a function.
class VmapResolver final : public FuncTypeResolver {
  public:
    std::optional<FunctionType *> resolve(
        const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        FunctionType *lifted = vmapOperatorSignature(tt::as_ptr<FunctionType>(norm[0]));
        if (lifted == nullptr) {
            return std::nullopt;
        }
        return lifted;
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        (void)normStatics;
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        const auto *function = tt::as_ptr<FunctionType>(norm[0]);
        if (function->withTypesCount() != 0) {
            return std::string(
                "`vmap` takes a function without `with` parameters: the transform copies the body "
                "into a new graph, and the graph it builds is entered by the batch alone, so a "
                "value the call site would have to pass in has no port to enter it by (a value the "
                "function *captured* is part of the function value and is copied in as a constant)");
        }
        if (function->normTypesCount() != 1 && !isLiftedCalleeType(function)) {
            return std::string("`vmap` takes a function of exactly one parameter");
        }
        return std::nullopt;
    }

    /// The text is the one a declaration writes (`stdlib/signatures/transforms.cml`).
    std::string signature() const override {
        return "(f: (f32) => f32) => (f32[]) => f32[]";
    }

    bool parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm)
        const override {
        with.clear();
        norm = {"f"};
        return true;
    }
};

/// vmap(f) at run time: the new graph, as a function value. `f`'s graph is read, never changed.
slot_t vmapKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    // Which rules the walk asks is the call's own answer: the rule set value `reinterp` handed in
    // names the module in its type (`ruleFamilyOfCall`). `transforms:vmap` takes no `with`
    // parameter of its own, so a call of it that carries no rule set value asks the family the
    // registration below filed it under.
    const camel::core::RuleFamily family =
        ruleFamilyOfCall(with.size() == 1 ? with.type(0) : nullptr, &vmapKernel);
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "transforms: vmap needs a function value");
    }
    camel::runtime::requireSingleWriting(*function, ctx, "vmap");
    // The type the call was answered with: the lift's shared walk writes `transforms:vmap` on a
    // function value the body computes and types the node with the lifted signature of the value's
    // type (`vmapMemberSignature`, the signature a callee lifted by its code takes).
    // `buildVmapGraph` reads it only where the graph's own type names no batch signature -- a
    // source-written `vmap(f)` resolves through `vmapSignature` and is answered by that first.
    FunctionType *const answerSignature = tt::as_ptr<FunctionType>(norm.resultType());
    // The captures are the function *value*'s, not its graph's: they are handed to the build as the
    // constants the batched body reads.
    const VmapGraph built = buildVmapGraph(
        ctx.shared_from_this(),
        function,
        function->tuple(),
        readings(),
        family,
        answerSignature);
    if (built.graph == nullptr) {
        raiseRefusal(TransformName::Vmap, built.stop);
    }
    const std::string spelled = VmapResolver{}.signature();
    const auto resolved = VmapResolver{}.resolve({}, type_vec_t{function->graph()->funcType()});
    const std::string produced = resolved                     ? (*resolved)->toString()
                                 : answerSignature != nullptr ? answerSignature->toString()
                                                              : std::string("-");
    const std::string lifted   = (resolved && (*resolved)->hasExitType())
                                     ? (*resolved)->exitType()->toString()
                                 : answerSignature != nullptr ? answerSignature->toString()
                                                              : std::string("-");
    const std::string handedBack =
        built.graph->funcType() != nullptr ? built.graph->funcType()->toString() : "-";
    readings() << "REINTERP vmap op signature=" << spelled << " resolved=" << produced
              << " lifted=" << lifted << " graph=" << handedBack
              << " same=" << (lifted == handedBack ? "yes" : "no") << " asked=" << built.asked
              << " found=" << built.found << '\n';
    // The batched graph captures nothing: every capture of the source is a constant of it, so the
    // value made of it carries an empty closure -- a tuple of a layout the graph does not read
    // would be a capture the value claims and nothing binds. The value's table is the one that
    // records the batched graph in the program that holds it: every graph the group made or took
    // in is recorded in the program's root table (`GraphDraftGroup::encode`), which is the table a
    // group's own function values carry. The source value's module table is not that table when a
    // closure written in one module is held in another module's graph: its first member's table
    // (`vjp::seed_of`'s, in the batched lift of a gradient) is then a module the program never
    // records the batched graphs in, and a call of the value cannot reach the lifted callees
    // recorded beside it (`Program::holdClosureOf`).
    const camel::runtime::EnvTable *table =
        built.program != nullptr ? built.program->enclosingTable(built.graph) : nullptr;
    GUARD(table != nullptr, "the vmap value has no module table in the program it was made in");
    auto *result = ::Function::create(
        built.graph,
        camel::core::type::TupleType::create(std::vector<Type *>{}),
        mm::autoSpace(),
        table);
    return toSlot<::Function *>(result);
}

} // namespace

const std::vector<oper_group_ptr_t> &vmapOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        OperatorGroup::create("vmap", {{"transforms:vmap", std::make_shared<VmapResolver>()}}),
    };
    return groups;
}

std::unordered_map<std::string, operator_t> vmapOperatorKernels() {
    return {
        {"vmap", &vmapKernel},
    };
}

void registerVmapOperatorMetadata() {
    // The batching rule set, as a host of `reinterp`: `reinterp<vmap>(f)` is `vmap(f)`.
    registerReinterpHost(
        ReinterpHost{
            .family       = "rulesets.vmap",
            .typeFunction = "Vmap",
            .lifted       = [](FunctionType *function) -> std::optional<FunctionType *> {
                FunctionType *const op = vmapOperatorSignature(function);
                if (op == nullptr || op->exitType() == nullptr) {
                    return std::nullopt;
                }
                return tt::as_ptr<FunctionType>(op->exitType());
            },
            .explain = [](FunctionType *function) -> std::optional<std::string> {
                return VmapResolver{}.explainRejection({}, type_vec_t{function}, {});
            },
            .build = &vmapKernel});
    // It builds the batched graph out of the graph of the function value it is handed, and out of the
    // value's closure: what the function captured is handed to the build as the constants the
    // batched body reads. The batch element must not take the capture's place: dropping the
    // capture would make `x + c` answer `2x` in silence.
    //
    // It touches no resource: the graph it reads is a value's, and the batched graph it answers is
    // a value too, so `pure` is the whole statement (design principles 3.3: reading is a
    // dependency, not an effect). Pure is not foldable -- the call does something the compiler
    // cannot see from the arguments alone -- which is the pair `jvp` states above.
    camel::core::OperatorTable::instance().set(
        "transforms:vmap",
        {.pure = true, .readsGraphs = true, .macro = true, .foldable = false});
}

} // namespace camel::transforms