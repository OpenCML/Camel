// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Operators of the autodiff module (see operators.h).
 */

#include "operators.h"
#include "camel/core/operator_table.h"

#include "pullback.h"

#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/execute/pass/base.h"
#include "camel/runtime/stream_constructs.h"
#include "camel/utils/type.h"

#include <sstream>
#include <string>

namespace camel::autodiff {

namespace {

namespace mm = camel::core::mm;
using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::SemanticDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::toSlot;
using type::FunctionType;
using type::Type;
using type::type_vec_t;
using type::TypeCode;

/// grad and with_grad: (f) => the gradient function of f, and (f, has_aux) => the same for a
/// function whose result is the pair `(value, aux)` when `has_aux` is `true`, or the plain
/// transform written out when it is `false` (see stdlib/signatures/autodiff.cml).
/// `argnums` is not a parameter: what is differentiated is the first `with` parameter (design
/// principles 9.9), and that stays the one way to choose it.
class GradResolver final : public type::FuncTypeResolver {
  public:
    explicit GradResolver(bool withValue, bool hasAux, bool requiresNoAux = false)
        : withValue_(withValue), hasAux_(hasAux), requiresNoAux_(requiresNoAux) {}

    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        const auto gradient = signatureOf(with, norm, /*statesSplit=*/hasAux_);
        if (!gradient) {
            return std::nullopt;
        }
        return FunctionType::create({}, {{norm[0], false}}, gradient->functionType);
    }

    /// The value names the implementation the call reaches, and the three writings are three rules
    /// of the name: the plain one (one parameter, `autodiff:grad`), the split one (`has_aux` is
    /// `true`, `autodiff:grad_aux`) and the plain one written out (`has_aux` is `false`,
    /// `autodiff:grad_noaux`, whose kernel is the plain kernel). A name may stand for more than one
    /// implementation and each has its own URI (design principles 5.1); the value choosing between
    /// them is a compile-time value (`constas`), read where the call is compiled -- so a value the
    /// program computes names no implementation and is refused with the reason below.
    std::optional<FunctionType *> resolveWith(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t statics) const override {
        if (hasAux_) {
            if (staticBool(statics) != std::optional<bool>(true)) {
                return std::nullopt;
            }
        } else if (requiresNoAux_) {
            if (staticBool(statics) != std::optional<bool>(false)) {
                return std::nullopt;
            }
        }
        return resolve(with, norm);
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        if (!with.empty() || norm.empty() || norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        if (norm.size() != expectedNormCount() ||
            ((hasAux_ || requiresNoAux_) && norm[1]->code() != TypeCode::Bool)) {
            return std::nullopt;
        }
        const std::optional<bool> constant = staticBool(normStatics);
        if ((hasAux_ || requiresNoAux_) && !constant) {
            // Whether the call has a compile-time value for the parameter is not this rule's
            // question to answer, and its answer is not this rule's to word: see
            // explainCallRejection, which reports it as every other `constas` parameter's.
            return std::nullopt;
        }
        if (requiresNoAux_) {
            if (*constant) {
                return std::string(
                    "`has_aux` is `true`: this rule is the plain implementation, and `true` is the "
                    "split one");
            }
            return differentiationRefusal(tt::as_ptr<FunctionType>(norm[0]), false);
        }
        if (hasAux_) {
            if (!*constant) {
                return std::string(
                    "`has_aux` is false: this rule is the split implementation, so its value has "
                    "to be `true` -- `false` is the plain implementation, which the call writes as "
                    "`grad(f)` (or `with_grad(f)`) with no value at all");
            }
            return differentiationRefusal(tt::as_ptr<FunctionType>(norm[0]), true);
        }
        // The whole reason, naming the condition that failed; reported as NotDifferentiable.
        return differentiationRefusal(tt::as_ptr<FunctionType>(norm[0]), false);
    }

    /// A call that hands over no compile-time value for `has_aux` is refused the way every
    /// `constas` parameter is: one sentence, naming the parameter and the type it was declared
    /// over, whichever list the declaration wrote it in. `has_aux` is a parameter of the
    /// declaration's, and the rule only says which implementation a value reaches.
    std::optional<Rejection> explainCallRejection(
        const type_vec_t &types, Type *expectedResult, const type_vec_t &with,
        const type_vec_t &norm, type::static_args_t normStatics) const override {
        (void)expectedResult;
        if (!types.empty()) {
            return std::nullopt;
        }
        if ((hasAux_ || requiresNoAux_) && with.empty() && !norm.empty() &&
            norm[0]->code() == TypeCode::Function && norm.size() == expectedNormCount() &&
            norm[1]->code() == TypeCode::Bool && !staticBool(normStatics)) {
            return Rejection{
                "`has_aux` is not a value the call knows",
                SemanticDiag::ConstasValueNotConstant,
                {"has_aux", norm[1]->toString()}};
        }
        if (auto reason = explainRejection(with, norm, normStatics)) {
            return Rejection{std::move(*reason), std::nullopt, {}};
        }
        return std::nullopt;
    }

    std::optional<SemanticDiag> rejectionDiag() const override {
        return SemanticDiag::NotDifferentiable;
    }

    /// What a named argument binds to: `f`, and -- of the `has_aux` form -- `has_aux`. A rule
    /// whose signature is computed has no signature object to answer from, and a call to
    /// `grad(f, argnums: 0)` must be refused as the unknown parameter it is, not bound to a
    /// position this rule does not name.
    bool
    parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm) const override {
        with.clear();
        norm = (hasAux_ || requiresNoAux_) ? std::vector<std::string>{"f", "has_aux"}
                                           : std::vector<std::string>{"f"};
        return true;
    }

    std::string signature() const override {
        if (requiresNoAux_) {
            return withValue_
                       ? "(f: <W...>(N...) => float, has_aux: false) => <W...>(N...) => (float, "
                         "gradient of W0)"
                       : "(f: <W...>(N...) => float, constas has_aux: false) => <W...>(N...) => "
                         "gradient of W0";
        }
        if (!hasAux_) {
            return withValue_
                       ? "(f: <W...>(N...) => float) => <W...>(N...) => (float, gradient of W0)"
                       : "(f: <W...>(N...) => float) => <W...>(N...) => gradient of W0";
        }
        return withValue_
                   ? "(f: <W...>(N...) => (float, aux), has_aux: bool) => <W...>(N...) => ((float, "
                     "aux), gradient of W0)"
                   : "(f: <W...>(N...) => (float, aux), constas has_aux: bool) => <W...>(N...) => "
                     "(gradient of W0, aux)";
    }

  private:
    size_t expectedNormCount() const { return (hasAux_ || requiresNoAux_) ? 2 : 1; }

    /// Whether the `has_aux` argument of the call is a constant the compiler can read, and which
    /// one. It is the second parameter's value, and it is what picks the implementation the call
    /// reaches.
    static std::optional<bool> staticBool(type::static_args_t statics) {
        if (statics.size() < 2 || !statics[1].value.has_value()) {
            return std::nullopt;
        }
        return camel::core::rtdata::fromSlot<bool>(*statics[1].value);
    }

    std::optional<GradientSignature>
    signatureOf(const type_vec_t &with, const type_vec_t &norm, bool split) const {
        const bool twoParameters = hasAux_ || requiresNoAux_;
        if (!with.empty() || norm.size() != expectedNormCount() ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        if (twoParameters && norm[1]->code() != TypeCode::Bool) {
            return std::nullopt;
        }
        return gradientSignature(
            tt::as_ptr<FunctionType>(norm[0]),
            withValue_,
            twoParameters ? split : false);
    }

    bool withValue_;
    bool hasAux_;
    bool requiresNoAux_;
};

/// The `opt::fuse` stage's caller: a failure keeps the error value here and this kernel falls back
/// to the unfused graph, so the stream refusal below names what fusion could not reduce. A graph
/// with no stream is not refused for a fusion that did not run.
class GradFusionCaller final : public ::GraphIRPass {
  public:
    using ::GraphIRPass::GraphIRPass;
    const camel::runtime::Program *apply(const camel::runtime::Program *, std::ostream &) override {
        return nullptr;
    }
};

/// The four transforms share one body: `grad(f)` is `gradFunction` with no value and no aux, and
/// `with_grad`, `grad(has_aux: true)` and `with_grad(has_aux: true)` are the other three flags.
slot_t gradFunction(ArgsView &norm, Context &ctx, bool withValue, bool hasAux) {
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "autodiff: grad needs a function value");
    }
    // The fusion stage can run a library pass with safepoints while this kernel reads the function,
    // its graph and its program as raw slots. Nothing moves until the gradient graph and its value
    // are made; the allocation is bounded by the graphs the pass and the gradient build.
    camel::core::mm::NoCollectionScope noCollection;

    // Every derivative reads only fused streams (streams note 2.10/R7). Fusion is the library pass
    // `opt::fuse` (stdlib/opt.cml), the same stage the C++ optimizer runs; the entry runs it here
    // so a function that was never put through `std::opt` still presents a fused graph to the
    // gradient build. The pass rewrites the program's root graph; a stream in a helper graph is
    // left as it is, and the refusal below names it. A function with no stream construct has
    // nothing fusion can join, and running the pass would load the library modules it imports:
    // their tensor tangent space names `tensor:zeros_like` and `tensor:row_add_at`, which is not
    // the array gradient's shape, so that case skips the stage.
    const camel::runtime::Program *program = function->program();
    const camel::runtime::GCGraph *graph   = function->graph();
    if (camel::runtime::firstStreamConstruct(*graph).found()) {
        std::ostringstream sink;
        GradFusionCaller caller(ctx.shared_from_this());
        const PassRunResult fused =
            applyRegisteredPass(program, "opt::fuse", ctx.shared_from_this(), sink, &caller);
        if (fused.program != nullptr && fused.changed) {
            if (const camel::runtime::GCGraph *next = fused.program->graph(graph->id());
                next != nullptr) {
                program = fused.program;
                graph   = next;
            }
        }
    }
    // What is left after fusion is a stream construct no derivative can read. The refusal names
    // the construct and the fact that fusion did not reduce it; the message is raised at this
    // entry, where the derivative was asked.
    if (const auto stream = camel::runtime::firstStreamConstruct(*graph); stream.found()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::string("autodiff: grad cannot differentiate ") + stream.construct +
                ": the stream is not fused -- fusion left its delivering construct or its stream "
                "iteration space in the graph, and a derivative reads only fused streams (streams "
                "note 2.10/R7)");
    }
    const auto gradient = buildGradientGraph(
        ctx.shared_from_this(),
        program,
        const_cast<camel::runtime::GCGraph *>(graph),
        withValue,
        hasAux);
    // The gradient graph keeps f's closure: it reads the same captured values.
    auto *result = ::Function::create(
        gradient.program,
        gradient.graph->id(),
        function->tupleType(),
        mm::autoSpace());
    if (::Tuple *closure = function->tuple()) {
        for (size_t i = 0; i < closure->size(); ++i) {
            result->tuple()->set<slot_t>(i, closure->get<slot_t>(i), function->tupleType());
        }
    }
    return toSlot<::Function *>(result);
}

slot_t gradKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    return gradFunction(norm, ctx, false, false);
}

slot_t valueAndGradKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    return gradFunction(norm, ctx, true, false);
}

/// The `has_aux` forms: the function's result is the pair `(value, aux)`, and the transform gives
/// `(gradient, aux)` for `grad`, `((value, aux), gradient)` for `with_grad`.
slot_t gradAuxKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    return gradFunction(norm, ctx, false, true);
}

slot_t valueAndGradAuxKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    return gradFunction(norm, ctx, true, true);
}

} // namespace

const std::vector<oper_group_ptr_t> &operatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        // `grad` and `with_grad` name more than one implementation, and each has its own URI:
        // `grad(f)` is the plain transform (one parameter), `grad(f, has_aux: true)` is the
        // transform of a function whose result is the pair `(value, aux)`, and
        // `grad(f, has_aux: false)` is the plain transform written out -- the value names which
        // implementation the call reaches, and each rule reads it where the call is compiled.
        // `argnums` is deliberately absent: the differentiated value is the first `with` parameter
        // (design principles 9.9), and a call that names `argnums` is refused as the unknown
        // parameter it is.
        OperatorGroup::create(
            "grad",
            {{"autodiff:grad", std::make_shared<GradResolver>(false, false)},
             {"autodiff:grad_noaux", std::make_shared<GradResolver>(false, false, true)},
             {"autodiff:grad_aux", std::make_shared<GradResolver>(false, true)}}),
        OperatorGroup::create(
            "with_grad",
            {{"autodiff:with_grad", std::make_shared<GradResolver>(true, false)},
             {"autodiff:with_grad_noaux", std::make_shared<GradResolver>(true, false, true)},
             {"autodiff:with_grad_aux", std::make_shared<GradResolver>(true, true)}}),
        // `stop_gradient` is not here either, and no longer in this module: its declaration, its
        // kernel and its rule are the `laws` module's (`stdlib/laws.cml`), which is where a
        // program that only writes Camel can keep it after this engine is gone.
    };
    return groups;
}

std::unordered_map<std::string, operator_t> operatorKernels() {
    return {
        {"grad", &gradKernel},
        {"grad_noaux", &gradKernel},
        {"grad_aux", &gradAuxKernel},
        {"with_grad", &valueAndGradKernel},
        {"with_grad_noaux", &valueAndGradKernel},
        {"with_grad_aux", &valueAndGradAuxKernel},
    };
}

void registerOperatorMetadata() {
    // The transformations take a function and give a function: the node builds the derived
    // function from the callee's graph and runs no body, so it writes nothing and is pure
    // (design principles 3.3: `pure` is about writes, and a read is a dependency, not an effect).
    // What a *call of the result* does is what the differentiated function does, and that effect
    // belongs to the call node, whose callee is a function value -- not to this node.
    //
    // Declaring these two as not pure is what `std::opt` could not survive: the effect analysis
    // reads an operator with no resource declaration as touching any resource it can reach
    // (NodeAccess::anyValue, ResourceClass::Unknown), so a `grad`/`with_grad` node met every
    // access of the graph it sat in. `test/cases/modules/autodiff/var_through_with_grad.cml`
    // under `std::opt` is the smallest witness: the pair of a `with_grad` node and the variable it
    // is handed are two operands of one call and have no path by construction, and the commit check
    // refused it
    // -- in the graph the front end wrote, not only in the one the optimizer made.
    camel::core::OperatorTable::instance().declare(
        "autodiff",
        {{"grad", true},
         {"grad_noaux", true},
         {"grad_aux", true},
         {"with_grad", true},
         {"with_grad_noaux", true},
         {"with_grad_aux", true}});
    // grad and with_grad differentiate the graph of the function value they receive: on a
    // back end that lowered loops in a private copy they are handed the program's own graph, so
    // they refuse a loop there as everywhere else (OperatorTraits::readsGraphs; op-semantics
    // 11.4). A custom rule is a declaration tag (`#vjp(rule)`), not an operator of this module.
    for (const char *name :
         {"autodiff:grad",
          "autodiff:grad_noaux",
          "autodiff:grad_aux",
          "autodiff:with_grad",
          "autodiff:with_grad_noaux",
          "autodiff:with_grad_aux"}) {
        camel::core::OperatorTable::instance().set(
            name,
            {.pure = true, .readsGraphs = true, .macro = true, .operandAsCompiled = true});
    }
    // `stop_gradient` used to be declared in `stdlib/autodiff.cml` with its kernel and its rule
    // here, which made deleting this engine delete a name a program can call. All three are the
    // `laws` module's now (`stdlib/laws.cml`, `laws:stop_gradient`); what is left in this engine is
    // the four transforms.
    //
    // The transforms say it the same way, because the table refuses any other answer: an
    // operator that is not pure must touch, allocate or affect something ("declare it pure
    // instead"), and these touch nothing -- returning a function value is not a touch.
    camel::core::OperatorTable::instance().declareResources(
        "autodiff",
        {{"grad", camel::core::sem::ResourceSpec{}},
         {"grad_noaux", camel::core::sem::ResourceSpec{}},
         {"grad_aux", camel::core::sem::ResourceSpec{}},
         {"with_grad", camel::core::sem::ResourceSpec{}},
         {"with_grad_noaux", camel::core::sem::ResourceSpec{}},
         {"with_grad_aux", camel::core::sem::ResourceSpec{}}});
}

} // namespace camel::autodiff
