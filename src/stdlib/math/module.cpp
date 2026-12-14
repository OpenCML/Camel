// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/data/primary.h"
#include "camel/core/derivative.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/type.h"
#include "camel/core/type/resolver.h"
#include "executor.h"
#include "numeric.h"
#include "operators.h"
#include "semantics.h"

#include "camel/core/operator_names.h"
#include "registrations.gen.h"
#include <array>
#include <limits>
#include <numbers>
#include <optional>

using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::type;
using camel::core::data::DoubleData;

namespace {
// sqrt accepts integer primals as well, but only floating inputs have a tangent.
// For y = sqrt(x), the VJP is (dy * 0.5) / y, in the primal's float width.
void sqrtVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    using namespace camel::core;
    using namespace camel::core::rtdata;
    if (!camel::core::machineryTangentTypeOf(builder.nodeType(call.inputs[0]))) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        Type *type        = builder.nodeType(call.output);
        const bool narrow = type->code() == TypeCode::Float32;
        const auto half =
            builder.addStatic(narrow ? toSlot<Float32>(0.5f) : toSlot<Float64>(0.5), type);
        const std::array<vjp_node_t, 2> scaleInputs{*dy, half};
        const auto scaled = builder.addOper(
            type,
            narrow ? camel::core::coreOperatorUri("op/mul_f")
                   : camel::core::coreOperatorUri("op/mul_d"),
            scaleInputs);
        const std::array<vjp_node_t, 2> divideInputs{scaled, call.output};
        const auto dx = builder.addOper(
            type,
            narrow ? camel::core::coreOperatorUri("op/div_f")
                   : camel::core::coreOperatorUri("op/div_d"),
            divideInputs);
        builder.accumulateGradient(call.inputs[0], dx);
    }
}

// For y = erf(x), the VJP is dy * 2 / sqrt(pi) * exp(-x * x), in the primal's float width; erfc
// is its negation.
template <bool Complement>
void erfVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    using namespace camel::core;
    using namespace camel::core::rtdata;
    if (!camel::core::machineryTangentTypeOf(builder.nodeType(call.inputs[0]))) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        Type *type              = builder.nodeType(call.output);
        const bool narrow       = type->code() == TypeCode::Float32;
        const std::string mul   = narrow ? camel::core::coreOperatorUri("op/mul_f")
                                         : camel::core::coreOperatorUri("op/mul_d");
        constexpr double kScale = 1.1283791670955126 * (Complement ? -1.0 : 1.0);
        const auto x            = call.inputs[0];
        const std::array<vjp_node_t, 2> squareInputs{x, x};
        const auto square = builder.addOper(type, mul, squareInputs);
        const std::array<vjp_node_t, 1> negInputs{square};
        const auto negated = builder.addOper(
            type,
            narrow ? camel::core::coreOperatorUri("op/neg_f")
                   : camel::core::coreOperatorUri("op/neg_d"),
            negInputs);
        const auto bell    = builder.addOper(
            type,
            narrow ? "math:exp_f" : "math:exp_d",
            std::array<vjp_node_t, 1>{negated});
        const auto scale = builder.addStatic(
            narrow ? toSlot<Float32>(static_cast<Float32>(kScale)) : toSlot<Float64>(kScale),
            type);
        const std::array<vjp_node_t, 2> scaled{*dy, scale};
        const auto weighted = builder.addOper(type, mul, scaled);
        const std::array<vjp_node_t, 2> product{weighted, bell};
        builder.accumulateGradient(call.inputs[0], builder.addOper(type, mul, product));
    }
}

// For y = tanh(x), the VJP is dy * (1 - y * y): the slope is one minus the output squared, the
// law the array width's `tanhVjp` writes (`stdlib/tensor/ops/elementwise_ops.cpp`), and the
// tangent multiplies it second, in that order.
void tanhVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    using namespace camel::core;
    using namespace camel::core::rtdata;
    if (!camel::core::machineryTangentTypeOf(builder.nodeType(call.inputs[0]))) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        Type *type         = builder.nodeType(call.output);
        const bool narrow  = type->code() == TypeCode::Float32;
        const std::string mul = narrow ? camel::core::coreOperatorUri("op/mul_f")
                                       : camel::core::coreOperatorUri("op/mul_d");
        const std::string sub = narrow ? camel::core::coreOperatorUri("op/sub_f")
                                       : camel::core::coreOperatorUri("op/sub_d");
        const vjp_node_t y = call.output;
        const std::array<vjp_node_t, 2> squareInputs{y, y};
        const auto square = builder.addOper(type, mul, squareInputs);
        const auto one =
            builder.addStatic(narrow ? toSlot<Float32>(1.0f) : toSlot<Float64>(1.0), type);
        const std::array<vjp_node_t, 2> slopeInputs{one, square};
        const auto slope = builder.addOper(type, sub, slopeInputs);
        const std::array<vjp_node_t, 2> product{*dy, slope};
        builder.accumulateGradient(call.inputs[0], builder.addOper(type, mul, product));
    }
}

// For y = exp(x), the VJP is dy * y: the value the operator already produced multiplies the
// tangent, the law the array width's `expVjp` writes.
void expScalarVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    using namespace camel::core;
    if (!camel::core::machineryTangentTypeOf(builder.nodeType(call.inputs[0]))) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        Type *type         = builder.nodeType(call.output);
        const bool narrow  = type->code() == TypeCode::Float32;
        const std::string mul = narrow ? camel::core::coreOperatorUri("op/mul_f")
                                       : camel::core::coreOperatorUri("op/mul_d");
        const vjp_node_t y = call.output;
        const std::array<vjp_node_t, 2> product{*dy, y};
        builder.accumulateGradient(call.inputs[0], builder.addOper(type, mul, product));
    }
}

// For y = max(a, b), the gradient goes to the operand the maximum took, and a tie takes the left
// one -- the choice the array width's `extremumVjp` makes (stdlib/tensor/ops/elementwise_ops.cpp:
// `ge` of the two inputs for a maximum, `le` for a minimum), so the scalar and the array answers
// pick the same operand wherever the two meet. Writing the pick is a branch, which the graph has as
// a node kind: `if a >= b then dy else 0` for the left input and `if a >= b then 0 else dy` for the
// right one. `min` is the same with `le` and the arms the other way round.
template <bool Max>
void extremumScalarVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    using namespace camel::core;
    using namespace camel::core::rtdata;
    if (!camel::core::machineryTangentTypeOf(builder.nodeType(call.inputs[0]))) {
        return;
    }
    auto dy = builder.gradientOf(call.output);
    if (!dy) {
        return;
    }
    Type *type         = builder.nodeType(call.output);
    std::string narrow;
    switch (type->code()) {
    case TypeCode::Float32:
        narrow =
            Max ? camel::core::coreOperatorUri("op/ge_f") : camel::core::coreOperatorUri("op/le_f");
        break;
    case TypeCode::BFloat16:
        narrow = Max ? camel::core::coreOperatorUri("op/ge_bf")
                     : camel::core::coreOperatorUri("op/le_bf");
        break;
    case TypeCode::Float16:
        narrow = Max ? camel::core::coreOperatorUri("op/ge_f6")
                     : camel::core::coreOperatorUri("op/le_f6");
        break;
    default:
        narrow =
            Max ? camel::core::coreOperatorUri("op/ge_d") : camel::core::coreOperatorUri("op/le_d");
        break;
    }
    const std::array<vjp_node_t, 2> compared{call.inputs[0], call.inputs[1]};
    const vjp_node_t condition = builder.addOper(Type::Bool(), narrow, compared);
    const vjp_node_t zero      = builder.addStatic(
        type->code() == TypeCode::Float32 ? toSlot<Float32>(0.0f) : toSlot<Float64>(0.0),
        type);
    const vjp_node_t tangent = *dy;
    // Arm 0 is the arm the condition selects; the left input takes the condition's own arm and the
    // right input the other one, so a tie cannot hand the cotangent to both or to neither.
    const auto armValue = [tangent, zero](bool left) {
        return [tangent, zero, left](size_t arm) -> vjp_node_t {
            return (arm == 0) == left ? tangent : zero;
        };
    };
    builder.accumulateGradient(
        call.inputs[0],
        builder.addBranch(type, condition, 2, armValue(true)));
    builder.accumulateGradient(
        call.inputs[1],
        builder.addBranch(type, condition, 2, armValue(false)));
}

} // namespace

MathModule::MathModule(context_ptr_t ctx) : BuiltinModule("math", ctx) {
    // Every signature is a declaration of `stdlib/math.cml`: the fixed ones and the ones whose
    // result type C++ computed before (`sqrt`, `shl`, `shr`, written out per spelling). The C++
    // side keeps the kernels, the executor, the operator traits, the numeric
    // semantics and the values.
    // The constants are values (design principles 10.1): `math::pi`, written without
    // parentheses, is the constant itself where it is used. (They were functions of no
    // arguments, `pi()`, while a module could export nothing but functions and types.)
    exportValue(Reference("pi"), std::make_shared<DoubleData>(std::numbers::pi));
    exportValue(Reference("e"), std::make_shared<DoubleData>(std::numbers::e));
    exportValue(
        Reference("inf"),
        std::make_shared<DoubleData>(std::numeric_limits<double>::infinity()));
    exportValue(
        Reference("nan"),
        std::make_shared<DoubleData>(std::numeric_limits<double>::quiet_NaN()));
}

module_ptr_t MathModule::create(context_ptr_t ctx) { return std::make_shared<MathModule>(ctx); }

bool MathModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::math::installExecutorFactories(context_);
    // Every math operator is a function of its arguments.
    for (const auto &[name, op] : getMathOpsMap()) {
        camel::core::OperatorTable::instance().set(
            "math:" + name,
            {.pure = true, .elementwise = false});
    }
    // Their numeric semantics (design principles 7.1): after the traits, which the table checks
    // a declaration against.
    declareMathOperatorSemantics();
    camel::core::DerivativeRegistry::instance().setRule("math:sqrt", &sqrtVjp);
    camel::core::DerivativeRegistry::instance().setRule("math:sqrt_d", &sqrtVjp);
    for (const char *uri : {"math:erf_f", "math:erf_d"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &erfVjp<false>);
    }
    for (const char *uri : {"math:erfc_f", "math:erfc_d"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &erfVjp<true>);
    }
    // `math:abs_d` holds no rule, and the reason is upstream of it: on a float `abs` is
    // `max(x, -x)` (`stdlib/math.cml`), so a differentiated `abs` reaches `math:max_d`, whose own
    // law would be a choice between two values -- and the scalar graph has no select/where to
    // write one with (no bool-to-float conversion either). A rule on `abs_d` would answer nothing
    // here, and the quotient `x / abs(x)` is not a substitute: at zero it answers nothing where
    // the array width's `absVjp` answers the cotangent.
    for (const char *uri : {"math:tanh_d"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &tanhVjp);
    }
    for (const char *uri : {"math:exp_d"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &expScalarVjp);
    }
    // A maximum and a minimum pick one of their two operands, so their rule is a branch per input
    // (see `extremumScalarVjp`). With this, a differentiated `abs` -- `max(x, -x)` in
    // `stdlib/math.cml` -- reaches a rule instead of the "no derivative rule" refusal, and a
    // `relu`, which is `max(x, 0)`, differentiates too.
    for (const char *uri : {"math:max_d", "math:max_f", "math:max_bf", "math:max_f6"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &extremumScalarVjp<true>);
    }
    for (const char *uri : {"math:min_d", "math:min_f", "math:min_bf", "math:min_f6"}) {
        camel::core::DerivativeRegistry::instance().setRule(uri, &extremumScalarVjp<false>);
    }
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_math(Context *ctx) { return new MathModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(math, "math", createMathExecutor);
