// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * DLPack import and export without a copy. See the header for the ownership rules.
 */

#include "camel/core/array/dlpack.h"

#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/type/composite/array.h"
#include "camel/utils/assert.h"

#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace camel::core::array {

using camel::core::mm::Block;
using camel::core::mm::BlockRelease;
using camel::core::type::TypeCode;

namespace {

DLDataType toDLPackType(TypeCode code) {
    switch (code) {
    case TypeCode::Float32:
        return DLDataType{2, 32, 1};
    case TypeCode::Float64:
        return DLDataType{2, 64, 1};
    case TypeCode::Int32:
        return DLDataType{0, 32, 1};
    case TypeCode::Int64:
        return DLDataType{0, 64, 1};
    case TypeCode::Bool:
        return DLDataType{6, 8, 1};
    case TypeCode::Complex64:
        return DLDataType{5, 64, 1};
    case TypeCode::Complex128:
        return DLDataType{5, 128, 1};
    default:
        throw std::invalid_argument("Unsupported dtype for DLPack export");
    }
}

TypeCode fromDLPackType(const DLDataType &dtype) {
    if (dtype.lanes != 1) {
        throw std::invalid_argument("Only lanes=1 DLPack tensors are supported");
    }
    if (dtype.code == 2 && dtype.bits == 32) {
        return TypeCode::Float32;
    }
    if (dtype.code == 2 && dtype.bits == 64) {
        return TypeCode::Float64;
    }
    if (dtype.code == 0 && dtype.bits == 32) {
        return TypeCode::Int32;
    }
    if (dtype.code == 0 && dtype.bits == 64) {
        return TypeCode::Int64;
    }
    if (dtype.code == 6 && dtype.bits == 8) {
        return TypeCode::Bool;
    }
    if (dtype.code == 5 && dtype.bits == 64) {
        return TypeCode::Complex64;
    }
    if (dtype.code == 5 && dtype.bits == 128) {
        return TypeCode::Complex128;
    }
    throw std::invalid_argument("Unsupported DLPack dtype");
}

uint64_t numelOf(std::span<const int64_t> extents) {
    uint64_t total = 1;
    for (int64_t extent : extents) {
        if (extent < 0) {
            throw std::invalid_argument("DLPack shape cannot contain negative extents");
        }
        if (extent && total > std::numeric_limits<uint64_t>::max() / extent)
            throw std::invalid_argument("DLPack element count overflows");
        total *= static_cast<uint64_t>(extent);
    }
    return total;
}

// What DLPack's `strides` says about the memory. The field has the two states the spec allows:
// null, which is the producer vouching for a compact row-major tensor, and one step per dimension.
// Every producer in use writes the explicit form even for a compact tensor -- NumPy 2 reports a
// step of 1 for a one-dimensional array, PyTorch does the same -- so testing the pointer for null
// refused exactly the arrays this function exists for, and only the hand-built capsules in the
// tests were ever null. What can be adopted here is the layout the steps describe: a compact block
// (one element, then one row, one plane, ...) is taken as it is, and a view with a hole, a
// transpose or a reversed axis is still refused, because adopting that as a compact array would
// read the wrong elements without saying so.
bool isCompactLayout(const DLTensor &tensor, std::span<const int64_t> shape) {
    if (tensor.strides == nullptr) {
        return true;
    }
    int64_t step = 1;
    for (size_t dim = shape.size(); dim-- > 0;) {
        if (tensor.strides[dim] != step) {
            return false;
        }
        if (dim > 0) {
            if (shape[dim] && step > std::numeric_limits<int64_t>::max() / shape[dim])
                return false;
            step *= shape[dim];
        }
    }
    return true;
}

struct ExportContext {
    Block *block   = nullptr;
    int64_t *shape = nullptr;
};

void releaseExport(DLManagedTensor *self) {
    if (self == nullptr) {
        return;
    }
    auto *context = static_cast<ExportContext *>(self->manager_ctx);
    if (context != nullptr) {
        if (context->block != nullptr) {
            context->block->release();
        }
        delete[] context->shape;
        delete context;
    }
    delete self;
}

struct ImportContext {
    const DLManagedTensor *managed = nullptr;
};

void releaseImport(void *raw) noexcept {
    auto *context = static_cast<ImportContext *>(raw);
    if (context != nullptr) {
        if (context->managed != nullptr && context->managed->deleter != nullptr) {
            context->managed->deleter(const_cast<DLManagedTensor *>(context->managed));
        }
        delete context;
    }
}

} // namespace

namespace {

/// The shape and the block an export holds: what both structures' deleters give back.
ExportContext *exportContext(Array *tensor) {
    ASSERT(tensor != nullptr, "Cannot export a null array");
    ASSERT(tensor->isCompact(), "Only a compact pure-data array can be exported through DLPack");
    ASSERT(
        camel::core::type::isCompactElementType(tensor->dtype()),
        "Only an array of numeric scalars can be exported through DLPack");
    tensor->ensureBlock();
    Block *block = tensor->block();
    ASSERT(block != nullptr, "A block-backed array has a block");
    if (block->device().device_type != kDLCPU)
        throw std::invalid_argument("Only CPU arrays can be exported through DLPack");
    auto *context  = new ExportContext();
    context->block = block;
    block->retain();
    const size_t rank = tensor->rank();
    context->shape    = rank > 0 ? new int64_t[rank] : nullptr;
    for (size_t i = 0; i < rank; ++i) {
        context->shape[i] = tensor->dim(i);
    }
    return context;
}

void releaseVersionedExport(DLManagedTensorVersioned *self) {
    if (self == nullptr) {
        return;
    }
    auto *context = static_cast<ExportContext *>(self->manager_ctx);
    if (context != nullptr) {
        if (context->block != nullptr) {
            context->block->release();
        }
        delete[] context->shape;
        delete context;
    }
    delete self;
}

struct LegacyOfVersioned {
    DLManagedTensorVersioned *versioned;
};

void releaseLegacyOfVersioned(DLManagedTensor *self) {
    if (self == nullptr) {
        return;
    }
    auto *context = static_cast<LegacyOfVersioned *>(self->manager_ctx);
    if (context != nullptr) {
        if (context->versioned != nullptr && context->versioned->deleter != nullptr) {
            context->versioned->deleter(context->versioned);
        }
        delete context;
    }
    delete self;
}

} // namespace

DLManagedTensorVersioned *toDLPackVersioned(Array *tensor) {
    ExportContext *context = exportContext(tensor);
    auto *managed          = new DLManagedTensorVersioned{};
    managed->version       = DLPackVersion{1, 0};
    managed->manager_ctx   = context;
    managed->deleter       = &releaseVersionedExport;
    managed->flags         = kDLPackFlagBitmaskReadOnly;
    managed->dl_tensor.data        = tensor->rawData();
    managed->dl_tensor.device      = context->block->device();
    managed->dl_tensor.ndim        = static_cast<int32_t>(tensor->rank());
    managed->dl_tensor.dtype       = toDLPackType(tensor->dtype());
    managed->dl_tensor.shape       = context->shape;
    managed->dl_tensor.strides     = nullptr;
    managed->dl_tensor.byte_offset = 0;
    return managed;
}

DLManagedTensor *toLegacyDLPack(DLManagedTensorVersioned *versioned) {
    ASSERT(versioned != nullptr, "Cannot convert a null tensor");
    auto *managed        = new DLManagedTensor{};
    managed->dl_tensor   = versioned->dl_tensor;
    managed->manager_ctx = new LegacyOfVersioned{versioned};
    managed->deleter     = &releaseLegacyOfVersioned;
    return managed;
}

DLManagedTensor *toDLPack(Array *tensor) {
    ExportContext *context         = exportContext(tensor);
    auto *managed              = new DLManagedTensor{};
    managed->manager_ctx       = context;
    managed->deleter           = &releaseExport;
    managed->dl_tensor.data    = tensor->rawData();
    managed->dl_tensor.device      = context->block->device();
    managed->dl_tensor.ndim        = static_cast<int32_t>(tensor->rank());
    managed->dl_tensor.dtype   = toDLPackType(tensor->dtype());
    managed->dl_tensor.shape   = context->shape;
    managed->dl_tensor.strides = nullptr;
    managed->dl_tensor.byte_offset = 0;
    return managed;
}

Array *fromDLPack(
    const DLManagedTensor *managed, camel::core::mm::IAllocator &allocator) {
    if (managed == nullptr) {
        throw std::invalid_argument("Null DLPack tensor");
    }
    if (managed->dl_tensor.device.device_type != kDLCPU) {
        throw std::invalid_argument("Only CPU DLPack tensors are supported");
    }
    if (managed->dl_tensor.ndim < 0) {
        throw std::invalid_argument("DLPack tensor has a negative rank");
    }
    if (managed->dl_tensor.byte_offset < 0) {
        throw std::invalid_argument("DLPack tensor has a negative byte offset");
    }
    const TypeCode dtype = fromDLPackType(managed->dl_tensor.dtype);
    std::vector<int64_t> shape;
    if (managed->dl_tensor.ndim > 0) {
        if (managed->dl_tensor.shape == nullptr) {
            throw std::invalid_argument("DLPack tensor has no shape");
        }
        shape.assign(managed->dl_tensor.shape, managed->dl_tensor.shape + managed->dl_tensor.ndim);
    }
    const uint64_t elements = numelOf(shape);
    if (!isCompactLayout(managed->dl_tensor, shape)) {
        throw std::invalid_argument("Only contiguous DLPack tensors are supported");
    }
    const size_t elementSize = type::arrayElementSize(dtype);
    if (elementSize && elements > std::numeric_limits<size_t>::max() / elementSize)
        throw std::invalid_argument("DLPack byte size overflows");
    const size_t bytes       = static_cast<size_t>(elements) * elementSize;

    const type::ArrayType *arrayType = type::ArrayType::create(type::Type::create(dtype));

    const auto offset = managed->dl_tensor.byte_offset;
    if ((bytes || offset) && managed->dl_tensor.data == nullptr) {
        throw std::invalid_argument("DLPack tensor has no data");
    }
    constexpr auto maxOffset = static_cast<uint64_t>(std::numeric_limits<std::ptrdiff_t>::max());
    if (offset > maxOffset || bytes > maxOffset - offset)
        throw std::invalid_argument("DLPack byte range overflows");
    // The tensor's first element sits `byte_offset` bytes into the producer's buffer, and the block
    // adopted below starts there. The producer's deleter -- which the block calls when it goes --
    // owns the allocation, not this pointer, so starting inside it changes nothing about ownership.
    auto *data = static_cast<uint8_t *>(managed->dl_tensor.data);
    if (offset)
        data += static_cast<std::ptrdiff_t>(offset);

    if (&allocator != &camel::core::mm::autoSpace()) {
        // This heap cannot run the array's finalizer, so sharing the producer's memory would
        // leak its reference. Copy instead, as the tensor module's import always did.
        Array *copy = Array::create(allocator, arrayType, shape, false);
        if (bytes > 0) {
            std::memcpy(copy->rawData(), data, bytes);
        }
        return copy;
    }

    auto context = std::make_unique<ImportContext>();
    auto drop    = [](Block *block) { block->release(); };
    std::unique_ptr<Block, decltype(drop)> block(
        Block::adoptExternal(
            data,
            bytes,
            BlockRelease{&releaseImport, context.get()},
            managed->dl_tensor.device),
        drop);
    auto *owner  = context.release();
    Array *array = Array::wrap(allocator, arrayType, shape, block.get());
    // On success the array holds the block, and the block owns the capsule's reference.
    owner->managed = managed;
    return array;
}

} // namespace camel::core::array
