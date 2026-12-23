// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared plumbing for operator definitions:
 *   - reading runtime arguments out of an ArgsView (tensors, scalars, shapes);
 *   - `runKernel`, which maps kernel exceptions onto runtime diagnostics;
 *   - static inference helpers that mirror kernel shape rules on possibly
 *     unknown shapes.
 */

#pragma once

#include "../dtype.h"
#include "../kernels/elementwise.h"
#include "camel/core/error/runtime.h"
#include "op_def.h"

#include <utility>

namespace camel::tensor::ops {

// ---------------------------------------------------------------- runtime args

/// A tensor argument read out of a call: the slot's own array when the argument is already a
/// tensor (borrowed, its count untouched), or the tensor a numeric array or scalar was converted
/// into for this call (owned, released once when the last holder goes). A borrowed argument is
/// never released by the holder; a result that answers its input unchanged shares it explicitly.
class TensorArg {
  public:
    TensorArg() noexcept = default;
    TensorArg(Array *borrowed) noexcept : ptr_(borrowed) {}

    static TensorArg own(Tensor tensor) noexcept {
        TensorArg arg;
        arg.ptr_   = tensor.get();
        arg.owned_ = std::move(tensor);
        return arg;
    }

    TensorArg(TensorArg &&other) noexcept : ptr_(other.ptr_), owned_(std::move(other.owned_)) {
        other.ptr_ = nullptr;
    }
    TensorArg &operator=(TensorArg &&other) noexcept {
        if (this != &other) {
            owned_     = std::move(other.owned_);
            ptr_       = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }
    TensorArg(const TensorArg &)            = delete;
    TensorArg &operator=(const TensorArg &) = delete;

    Array *get() const noexcept { return ptr_; }
    Array *operator->() const noexcept { return ptr_; }
    operator Array *() const noexcept { return ptr_; }

    /// The owner `wrap` takes: a conversion this call made is handed over, a borrowed tensor is
    /// shared so the operator stays a producer with its own count.
    Tensor handOver() noexcept {
        if (owned_) {
            return std::move(owned_);
        }
        return Tensor::share(ptr_);
    }

  private:
    Array *ptr_ = nullptr;
    Tensor owned_;
};

/// Tensor argument; numeric arrays are converted when `allowArray` is set.
TensorArg tensorMetadataArg(ArgsView &args, size_t index, bool allowArray = false);
TensorArg tensorArg(ArgsView &args, size_t index, bool allowArray = false);

/// Tensor, numeric array, or scalar operand. `storage` keeps a scalar alive for the operand's
/// lifetime; `tensor` keeps a converted array's tensor alive for the same time.
struct OperandArg {
    TensorArg tensor;
    kernels::Operand operand;

    operator kernels::Operand() const noexcept { return operand; }
};
OperandArg operandArg(ArgsView &args, size_t index, kernels::ScalarOperand &storage);

int64_t intArg(ArgsView &args, size_t index);
double numberArg(ArgsView &args, size_t index);
bool boolArg(ArgsView &args, size_t index);
std::string stringArg(ArgsView &args, size_t index);
Shape shapeArg(ArgsView &args, size_t index);

/// True when an element-type code is an integer, or states none at all (the `Tensor` spelling whose
/// element type is not fixed yet, which design principles 5.4 reads as "whichever one it is").
bool isIntegerCode(const std::optional<type::TypeCode> &code);

/// True when a type is an integer, or an array of integers.
bool isIntegerType(const type::Type *type);

/// An integer list argument: an int array or a rank-1 integer tensor, read as int64.
std::vector<int64_t> intListArg(ArgsView &args, size_t index, std::string_view op);

/**
 * The extents a **stated** operator carries are the value's own: everything `at` holds from
 * `offset` on is compared with `value`'s shape, and a list that disagrees is a shape refusal naming
 * `op`.
 *
 * This is the one check the stated twins owe. Their value is the operation without the extents -- a
 * `sum_stated` sum is a sum -- and the extents are there for the reverse law, which builds its
 * zeros from them and reads nothing of the operand the cotangent comes back through. An extent
 * nobody compared would be a gradient of the wrong shape, so it is a fault and not a silently
 * reshaped answer (`tensor:pick_at`, the first of these twins, checks its length the same way).
 */
void checkStatedExtents(
    const Array *value, const std::vector<int64_t> &at, size_t offset, std::string_view op);

/**
 * The arguments of a call as the kernel of an operator registered with `withAfterNorm` reads
 * them: the ordinary arguments, then the with-arguments. The graph keeps the with-arguments on
 * their own edges; this view is only what the kernel is handed.
 */
class JoinedArgs final : public ArgsView {
  public:
    JoinedArgs(ArgsView &norm, ArgsView &with) : norm_(norm), with_(with) {
        setResultType(norm.resultType());
        setAttrs(norm.attrs());
        setOper(norm.oper());
    }
    size_t size() const override { return norm_.size() + with_.size(); }
    slot_t slot(size_t index) const override {
        return index < norm_.size() ? norm_.slot(index) : with_.slot(index - norm_.size());
    }
    void setSlot(size_t index, slot_t value) override {
        index < norm_.size() ? norm_.setSlot(index, value)
                             : with_.setSlot(index - norm_.size(), value);
    }
    type::TypeCode code(size_t index) const override {
        return index < norm_.size() ? norm_.code(index) : with_.code(index - norm_.size());
    }
    type::Type *type(size_t index) const override {
        return index < norm_.size() ? norm_.type(index) : with_.type(index - norm_.size());
    }

  private:
    ArgsView &norm_;
    ArgsView &with_;
};

/// A kernel that reads its arguments as one list, run for an operator registered with
/// `withAfterNorm`: `.kernel = &positionally<reshapeKernel>`.
template <operator_t Kernel>
slot_t positionally(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    JoinedArgs joined(norm, with);
    return Kernel(with, joined, ctx);
}

/// True when optional argument `index` was supplied.
inline bool hasArg(ArgsView &args, size_t index) { return index < args.size(); }

/// Hands a kernel's result on in the representation its declared type asks for. `declared` is the
/// result type the caller reads the value by (the operator's own `infer`, the node's type in the
/// VM): a rank-0 result becomes the element slot only when that type says the element; under an
/// array type — including one whose rank the compiler could not fix, `Tensor` and `f32[..]` — the
/// rank-0 array stays an array, so the value never contradicts the type. A caller that declares
/// no result type reads the array: it cannot tell the element of a rank-0 tensor from a rank-0
/// array, so the array is what it gets.
slot_t wrap(type::Type *declared, Tensor tensor);

/// The allocator every tensor operator allocates results from.
mm::IAllocator &resultAllocator();

/**
 * Runs a kernel body and translates its exceptions: ShapeError becomes
 * RuntimeDiag::DimensionMismatch, other std::exceptions become
 * RuntimeDiag::RuntimeError. `op` names the operator in the message.
 */
template <typename Fn> slot_t runKernel(std::string_view op, Fn &&body);

[[noreturn]] void reportShapeError(std::string_view op, const char *detail);
[[noreturn]] void reportKernelError(std::string_view op, const char *detail);

template <typename Fn> slot_t runKernel(std::string_view op, Fn &&body) {
    try {
        return body();
    } catch (const ShapeError &e) {
        reportShapeError(op, e.what());
    } catch (const core::error::RuntimeFault &) {
        // A kernel that refuses an argument type raises a runtime fault already naming the
        // operator, the argument and what it takes; it passes through as it was raised.
        throw;
    } catch (const std::exception &e) {
        reportKernelError(op, e.what());
    }
}

// ---------------------------------------------------------------- inference

/// Tensor type from facts.
type::Type *tensorOf(const TensorFacts &facts);
/// "[2, 3]", for shape diagnostics: an extent nobody stated prints as "?".
std::string formatShape(std::span<const std::optional<int64_t>> shape);
/// The same, for a shape whose every extent is a value (the index evaluator's run-time shapes).
std::string formatShape(std::span<const int64_t> shape);
type::Type *tensorOf(std::optional<type::TypeCode> dtype, std::optional<StaticShape> shape);

/// The facts of a tensor state no element type. A tensor's type always states one (design
/// principles 5.1), so facts without one are a gap in what produced them and not a value a reader
/// may supply: `tensorOf` refuses in every build, and the reader names the operator and the node
/// it asked for. A release build used to read the empty optional here and take whatever the stack
/// held for the element type -- the language then reported an element type called 'unknown'.
class MissingElementType : public std::invalid_argument {
  public:
    MissingElementType()
        : std::invalid_argument(
              "the facts of a tensor state no element type, so there is no tensor element to "
              "name") {}
};

/// The element type two operands are computed in: the one element type they both state. An
/// element type the facts do not pin down is the other operand's.
std::optional<type::TypeCode>
commonElementType(std::optional<type::TypeCode> lhs, std::optional<type::TypeCode> rhs);

/// Refuses two operands that state different element types, with the reason the call gets: a
/// tensor operator computes in one element type, and there is no implicit conversion between
/// numeric types, so a pair that states two of them matches no arm and the program writes the
/// conversion that says which type it computes in (design principles 5.1). The operator's own
/// inference and the exporter's lowering of it both call this, so the two readers of a pair
/// cannot part ways.
void refuseMixedElementTypes(std::optional<type::TypeCode> lhs, std::optional<type::TypeCode> rhs);

/// Broadcast on possibly unknown shapes. Throws ShapeError on a certain conflict.
std::optional<StaticShape>
broadcast(const std::optional<StaticShape> &lhs, const std::optional<StaticShape> &rhs);

/// Shape after reducing `axis` (unknown axis => unknown rank result unless rank known and
/// keepDims).
std::optional<StaticShape>
reduceShape(const std::optional<StaticShape> &input, std::optional<int64_t> axis, bool keepDims);

/// The value of a constant argument (slot of type `type`) as seen by inference: integers,
/// numbers, bools, strings, and int arrays; nullopt for anything else.
std::optional<ConstArg> constArgOf(slot_t slot, type::Type *type);

/// The elements known of an int array written in place (`[n, 3]`), from what the compiler
/// knows about the argument; nullopt when it is not such an array.
std::optional<PartialInts> partialIntsOf(const type::StaticArg &arg, type::Type *type);

/// The constant arguments and the partly known int arrays of a call, for an InferContext.
struct StaticFacts {
    std::vector<std::optional<ConstArg>> constants;
    std::vector<std::optional<PartialInts>> partials;
    StaticFacts(std::span<type::Type *const> types, type::static_args_t statics);
};

/// True when at least one of the first `count` arguments is a tensor.
bool anyTensor(const InferContext &ctx, size_t count);
/// True when at least one of the first `count` arguments is a tensor or an array.
bool anyTensorLike(const InferContext &ctx, size_t count);

} // namespace camel::tensor::ops
