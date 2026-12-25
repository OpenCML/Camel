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
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/each_body.h"
#include "camel/runtime/stream_constructs.h"
#include "camel/runtime/terminal_readers.h"
#include "camel/runtime/writings.h"
#include "camel/utils/type.h"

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

/// The four transforms share one body: `grad(f)` is `gradFunction` with no value and no aux, and
/// `with_grad`, `grad(has_aux: true)` and `with_grad(has_aux: true)` are the other three flags.
slot_t gradFunction(ArgsView &norm, Context &ctx, bool withValue, bool hasAux) {
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "autodiff: grad needs a function value");
    }
    // Every derivative reads only fused streams (streams note 2.10/R7). Running the library pass
    // is the caller's step (`opt::fuse` or `std::opt`): the entry does not run it, and a stream
    // construct still in the graph is refused with the pass to run first. A loop that delivers
    // only to terminal readers is carried as its final state, so the shared reader question is
    // asked here and in the JVP entry.
    // The value decides what its graphs are: its own graph, the graphs its calls read, and the
    // tables those calls resolve in -- not every graph the program happens to hold.
    const camel::runtime::GCGraph *graph = function->graph();
    camel::runtime::requireSingleWriting(*function, ctx, withValue ? "with_grad" : "grad");
    // The derivative carries a delivered loop's sequence itself: its run of the states after each
    // round is read by `last`, `collect` and `fold`, not only by the terminal readers. A loop that
    // delivers a stream is therefore not the fusion wall here; the reverse walk refuses the
    // consumers it has no rule for (a computed EACH at its call).
    if (const auto stream = camel::runtime::firstStreamConstructForDerivative(
            *graph,
            *function,
            &ctx.factsStore(),
            /*loopsAreReadable=*/true);
        stream.found()) {
        // A call whose callee reads the stream with a computing EACH is refused by name at the call
        // (stage one). This is the last point the call is still a call: the gradient's inlining
        // replaces it with the callee's body, and the EACH that would then be met has no name.
        const camel::runtime::GCNode *wall = graph->node(stream.node);
        if (wall != nullptr && (wall->kind == camel::runtime::GCNodeKind::Func ||
                                wall->kind == camel::runtime::GCNodeKind::Call)) {
            const camel::runtime::Program *program = function->program();
            const camel::runtime::GCGraph *callee =
                program == nullptr
                    ? nullptr
                    : program->calleeOf(program->tableForGraph(*graph), *graph, stream.node);
            if (callee != nullptr && camel::runtime::hasComputedEach(callee->view())) {
                const auto *streamType = camel::core::type::asStreamType(stream.type);
                refuseStreamCallAt(
                    graph->nodeOrigin(stream.node),
                    callee->name(),
                    streamType == nullptr ? nullptr : streamType->elemType());
            }
        }
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::string("autodiff: grad cannot differentiate ") + stream.construct +
                ": the stream is not fused -- run the function through `opt::fuse` (or "
                "`std::opt`) first; a derivative reads only fused streams (streams note 2.10/R7)");
    }
    const auto gradient = buildGradientGraph(ctx.shared_from_this(), function, withValue, hasAux);
    // The gradient graph keeps f's closure: it reads the same captured values. It also keeps f's
    // table: the names its calls use are the ones the value it was made from resolved them in.
    auto *result = ::Function::create(
        gradient.program,
        gradient.graph,
        function->tupleType(),
        mm::autoSpace(),
        function->envTable());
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
