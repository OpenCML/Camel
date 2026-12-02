// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Snapshot all leaves before CUDA calls; no moving-heap pointers cross that boundary.

#include "tiles/internal/tree_transfer.h"
#include "camel/core/mm/gen.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/tree.h"
#include "src/stdlib/tensor/tensor.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/dtype_map.h"
#include <cstring>
#include <utility>

namespace camel::tiles {
using namespace core::type;
namespace td = core::rtdata;
Type *transferTreeType(Type *type, bool upload) {
    return core::type::tree::mapLeaves(type, [&](const std::string &, Type *leaf) -> Type * {
        if (!upload) {
            const auto *device = asDeviceType(leaf);
            return device ? device->hostType() : nullptr;
        }
        if (deviceScalarDType(leaf))
            return DeviceType::get(leaf);
        const tensor::TensorFacts facts = tensor::tensorFactsOf(leaf);
        // A tensor leaf a device can hold is one whose elements it has a width for: f32 and, since
        // a position is an index, i64.
        const bool carried =
            !facts.dtype || *facts.dtype == TypeCode::Float32 || *facts.dtype == TypeCode::Int64;
        return tensor::isTensorType(leaf) && carried ? DeviceType::get(leaf) : nullptr;
    });
}
HostLeafSnapshot snapshotHostLeaf(Type *type, slot_t value) {
    if (const auto dtype = deviceScalarDType(type)) {
        HostLeafSnapshot out{.dtype = *dtype};
        out.bytes.resize(dtypeWidth(*dtype));
        const auto save = [&](auto scalar) {
            std::memcpy(out.bytes.data(), &scalar, sizeof(scalar));
        };
        if (*dtype == DType::F32)
            save(td::fromSlot<float>(value));
        else if (*dtype == DType::F64)
            save(td::fromSlot<double>(value));
        else
            save(td::fromSlot<int64_t>(value));
        return out;
    }
    if (!tensor::isTensorType(type))
        throw std::runtime_error("upload requires a supported scalar or tensor leaf");
    const auto *array = td::fromSlot<tensor::Array *>(value);
    if (!array)
        throw std::runtime_error("upload requires a tensor value");
    const auto dtype = dtypeOfElementType(array->dtype());
    if (dtype != DType::F32 && dtype != DType::I64)
        throw std::runtime_error("upload currently requires f32 or i64 tensor leaves");
    HostLeafSnapshot out{.shape = array->shapeVector(), .dtype = *dtype};
    out.bytes.resize(bytes(Node{.shape = out.shape, .dtype = out.dtype}));
    if (!out.bytes.empty())
        std::memcpy(out.bytes.data(), array->rawData(), out.bytes.size());
    return out;
}

slot_t hostLeafValue(Type *type, const Shape &shape, DType dtype, std::span<const std::byte> data) {
    // The readback of one leaf: what a download returned becomes the host value of the element type
    // the leaf says it holds. The leaf is read by the dtype it carries, not by the type the caller
    // expected, so the two are compared instead of one being assumed.
    if (const auto scalar = deviceScalarDType(type)) {
        if (dtype != *scalar || !shape.empty() || data.size() != dtypeWidth(dtype))
            throw std::runtime_error("download scalar type mismatch");
        const auto decode = [&](auto value) {
            std::memcpy(&value, data.data(), sizeof(value));
            return td::toSlot(value);
        };
        if (dtype == DType::F32)
            return decode(float{});
        if (dtype == DType::F64)
            return decode(double{});
        return decode(int64_t{});
    }
    // A tensor leaf answers in its own element type (design principles 5.1): f32 and, since a
    // position is an index, i64. A wider float leaf is not something this device produces, so it is
    // refused here rather than read at the wrong width.
    if (dtype != DType::F32 && dtype != DType::I64)
        throw std::runtime_error("download tensor type mismatch");
    const auto element  = elementTypeOf(dtype);
    const auto expected = tensor::tensorFactsOf(type);
    if (!tensor::isTensorType(type) || (expected.dtype && expected.dtype != element) ||
        data.size() != bytes(Node{.shape = shape, .dtype = dtype}))
        throw std::runtime_error("download tensor type mismatch");
    auto *out = tensor::createTensor(element, shape, core::mm::autoSpace());
    if (!data.empty())
        std::memcpy(out->rawData(), data.data(), data.size());
    return td::toSlot(out);
}
namespace {
struct Leaf {
    Shape shape;
    DType dtype;
    std::vector<std::byte> bytes;
    std::shared_ptr<DeviceValue> device;
};
template <class F> slot_t walk(Type *type, slot_t value, F &leaf) {
    if (type->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(type);
        auto *input = td::fromSlot<::Tuple *>(value);
        for (size_t i = 0; i < tuple->size(); ++i)
            walk(tuple->typeAt(i), input->get<slot_t>(i), leaf);
    } else if (type->code() == TypeCode::Struct) {
        auto *record = static_cast<StructType *>(type);
        auto *input  = td::fromSlot<::Struct *>(value);
        for (size_t i = 0; i < record->size(); ++i)
            walk(record->typeAt(i), input->get<slot_t>(i), leaf);
    } else {
        leaf(type, value);
    }
    return value;
}
template <class F> slot_t rebuild(Type *type, F &leaf) {
    if (type->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(type);
        auto *out   = ::Tuple::create(tuple->size(), core::mm::autoSpace());
        for (size_t i = 0; i < tuple->size(); ++i)
            out->set(i, rebuild(tuple->typeAt(i), leaf), tuple);
        return td::toSlot(out);
    }
    if (type->code() == TypeCode::Struct) {
        auto *record = static_cast<StructType *>(type);
        auto *out    = ::Struct::create(record->size(), core::mm::autoSpace());
        for (size_t i = 0; i < record->size(); ++i)
            out->set(i, rebuild(record->typeAt(i), leaf), record);
        return td::toSlot(out);
    }
    return leaf(type);
}
} // namespace
slot_t transferTree(ArgsView &norm, bool upload) {
    auto *outputType = transferTreeType(norm.type(0), upload);
    if (!outputType)
        throw std::runtime_error("unsupported transfer tree type");
    std::vector<Leaf> leaves;
    {
        core::mm::NoCollectionScope guard;
        auto snapshot = [&](Type *type, slot_t value) {
            Leaf out{};
            if (!upload) {
                auto *wrapper = td::fromSlot<td::ForeignResourceObject *>(value);
                out.device    = *wrapper->resourceAs<std::shared_ptr<DeviceValue>>();
                out.shape     = out.device->shape;
                out.dtype     = out.device->dtype;
            } else {
                auto host = snapshotHostLeaf(type, value);
                out.dtype = host.dtype;
                out.shape = std::move(host.shape);
                out.bytes = std::move(host.bytes);
            }
            leaves.push_back(std::move(out));
        };
        walk(norm.type(0), norm.slot(0), snapshot);
    }
    // The forest moves as one batch: one stream, one pinned staging region and
    // one synchronisation per direction. Each leaf keeps its own device block,
    // and result order is the walk order used by `materialize` below.
    if (upload) {
        std::vector<HostLeaf> batch;
        batch.reserve(leaves.size());
        for (const auto &leaf : leaves)
            batch.push_back(HostLeaf{leaf.shape, leaf.dtype, leaf.bytes});
        auto placed = uploadValues(batch);
        if (placed.size() != leaves.size())
            throw std::runtime_error("device upload returned the wrong leaf count");
        for (size_t i = 0; i < leaves.size(); ++i) {
            leaves[i].device = std::move(placed[i]);
            leaves[i].bytes.clear();
        }
    } else {
        std::vector<const DeviceValue *> batch;
        batch.reserve(leaves.size());
        for (const auto &leaf : leaves)
            batch.push_back(leaf.device.get());
        auto downloaded = downloadValues(batch);
        if (downloaded.size() != leaves.size())
            throw std::runtime_error("device download returned the wrong leaf count");
        for (size_t i = 0; i < leaves.size(); ++i)
            leaves[i].bytes = std::move(downloaded[i]);
    }
    core::mm::NoCollectionScope guard;
    size_t index     = 0;
    auto materialize = [&](Type *type) -> slot_t {
        auto &leaf = leaves.at(index++);
        if (upload) {
            auto owner = std::make_unique<std::shared_ptr<DeviceValue>>(std::move(leaf.device));
            td::ForeignResourceDescriptor descriptor;
            descriptor.kind    = "tiles.Device";
            descriptor.deleter = [](void *p) {
                delete static_cast<std::shared_ptr<DeviceValue> *>(p);
            };
            auto *wrapper = td::ForeignResourceObject::create(
                core::mm::autoSpace(),
                std::move(descriptor),
                owner.get());
            owner.release();
            return td::toSlot(wrapper);
        }
        // The readback of one leaf, in the same function a resident leaf reaches without a device.
        return hostLeafValue(type, leaf.shape, leaf.dtype, leaf.bytes);
    };
    return rebuild(outputType, materialize);
}
} // namespace camel::tiles
