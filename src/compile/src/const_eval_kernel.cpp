// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The runtime-kernel face of compile-time evaluation (see const_eval_kernel.h).
 */

#include "const_eval_kernel.h"

#include "const_eval.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/rule_templates.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/conv.h"
#include "camel/execute/executor.h"

#include <deque>
#include <memory>
#include <string>
#include <vector>

using namespace camel::core::data;
using namespace camel::core::error;
using namespace camel::core::type;

namespace camel::compile::const_eval {

namespace {

/// The operands of an operator whose values are static slots of the constants the build holds:
/// the argument view a kernel reads at run time, with the result layout the resolved signature
/// gives. The call has no `with` operands here; a signature that has any is refused before a
/// kernel is asked.
class StaticKernelArgs final : public ArgsView {
  public:
    StaticKernelArgs(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    camel::core::type::TypeCode code(size_t index) const override { return types_[index]->code(); }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

} // namespace

data_ptr_t invokeOperatorKernel(
    const GCT::TypedTree::ResolvedOperator &identity, const std::vector<data_ptr_t> &arguments,
    const ConstEvalRuntime &runtime) {
    const auto refuse = [](std::string why) -> void {
        throw EvalFailure{EvalProblem::Construct, {}, std::move(why)};
    };
    if (!identity.native) {
        refuse("its operator is not a native operator");
    }
    if (identity.uri.empty() || identity.oper == camel::core::kNoOper) {
        refuse("its operator has no resolved kernel identity");
    }
    if (runtime.context == nullptr) {
        refuse("the build has no runtime context for its operator kernel");
    }
    const FunctionType *signature = identity.funcType;
    if (signature == nullptr || !signature->hasExitType()) {
        refuse("its operator has no resolved result type");
    }
    if (signature->withTypesCount() != 0) {
        refuse("its operator takes `with` values, which a constant operator call does not have");
    }
    if (signature->normTypesCount() != arguments.size()) {
        refuse("its operator does not take the arguments the call gives");
    }
    Type *resultType = signature->exitType();
    if (resultType == nullptr) {
        refuse("its operator has no resolved result type");
    }
    if (camel::core::OperatorTable::instance().effectOf(identity.oper) !=
        camel::core::sem::Effect::Pure) {
        refuse("its operator is not declared pure, so the build does not compute it");
    }
    const auto kernel = runtime.context->execMgr().find(identity.uri);
    if (!kernel.has_value() || *kernel == nullptr) {
        refuse("its operator has no runtime kernel");
    }

    std::vector<slot_t> slots;
    std::vector<Type *> types;
    slots.reserve(arguments.size());
    types.reserve(arguments.size());
    // The static slots may name objects in the runtime space; root each while the kernel and the
    // result conversion can collect. The kernel's output follows the same rule before it is read.
    std::deque<camel::core::mm::RootHandle> rootedArguments;
    for (const data_ptr_t &argument : arguments) {
        if (argument == nullptr || argument->type() == nullptr) {
            refuse("one of its arguments is not a constant value");
        }
        Type *argumentType = argument->type();
        if (!argumentType->isPrimitive() && !argumentType->isGCTraced()) {
            refuse("one of its arguments is not a value the runtime kernel can read");
        }
        const slot_t slot = camel::compile::gir::DraftGraphBuilder::makeStaticSlot(
            argument,
            camel::core::mm::autoSpace());
        slots.push_back(slot);
        types.push_back(argumentType);
        if (argumentType->isGCTraced() && slot != NullSlot) {
            auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slot);
            if (object != nullptr) {
                rootedArguments.emplace_back(
                    camel::core::mm::autoSpace(),
                    object,
                    argumentType,
                    "const_eval.operator.argument");
            }
        }
    }

    StaticKernelArgs with({}, {});
    StaticKernelArgs norm(std::move(slots), std::move(types));
    with.setResultType(resultType);
    norm.setResultType(resultType);
    setCallOperator(with, norm, identity.oper);

    slot_t result = NullSlot;
    try {
        result = (*kernel)(with, norm, *runtime.context);
    } catch (const RuntimeFault &fault) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            camel::core::error::runtimeDiagMessage(fault.diag(), fault.formatArgs())};
    } catch (const std::exception &failure) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            "the operator's runtime kernel raised an error: " + std::string(failure.what())};
    } catch (...) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            "the operator's runtime kernel raised an error"};
    }

    std::unique_ptr<camel::core::mm::RootHandle> rootedResult;
    if (resultType->isGCTraced() && result != NullSlot) {
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
        if (object != nullptr) {
            rootedResult = std::make_unique<camel::core::mm::RootHandle>(
                camel::core::mm::autoSpace(),
                object,
                resultType,
                "const_eval.operator.result");
            result = camel::core::rtdata::toSlot(rootedResult->get());
        }
    }
    data_ptr_t data = camel::compile::gir::dataOfConstantSlot(result, resultType);
    if (data == nullptr) {
        throw EvalFailure{
            EvalProblem::ResultNotConstantKind,
            {},
            "the operator's result is not a kind a compile-time constant can hold"};
    }
    if (identity.negated) {
        if (resultType->code() != TypeCode::Bool) {
            throw EvalFailure{
                EvalProblem::Construct,
                {},
                "a negated operator's result is not a bool"};
        }
        bool value = false;
        if (!asBool(data, value)) {
            throw EvalFailure{
                EvalProblem::Construct,
                {},
                "a negated operator's result is not a bool"};
        }
        data = makeBool(!value);
    }
    return data;
}

} // namespace camel::compile::const_eval