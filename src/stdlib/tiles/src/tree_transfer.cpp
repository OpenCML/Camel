// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Snapshot all leaves before CUDA calls; no moving-heap pointers cross that boundary.

#include "tiles/internal/tree_transfer.h"
#include "camel/core/mm/gen.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/native.h"
#include "camel/core/type/tree.h"
#include "src/stdlib/nn/state.h"
#include "src/stdlib/tensor/tensor.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/dtype_map.h"
#include "tiles/internal/resident_block.h"
#include <algorithm>
#include <cstring>
#include <optional>
#include <source_location>
#include <unordered_map>
#include <utility>

namespace camel::tiles {
using namespace core::type;
namespace td = core::rtdata;
namespace {
bool isOptimizerState(const Type *type) {
    return type && isOtherType(type->code()) && type == findNativeType("nn", "OptimizerState");
}

template <typename Leaf> Type *mapPlacementLeaves(Type *type, const Leaf &mapLeaf) {
    const auto members = tree::arity(type);
    if (!members || !tree::isInternal(type))
        return mapLeaf(type);
    type_vec_t fields;
    fields.reserve(*members);
    bool changed = false;
    for (size_t i = 0; i < *members; ++i) {
        auto *original = tree::childType(type, i);
        auto *mapped   = mapPlacementLeaves(original, mapLeaf);
        if (!mapped)
            return nullptr;
        changed |= mapped != original;
        fields.push_back(mapped);
    }
    // Ordinary Array placement changes the block, so an unchanged subtree keeps
    // its declared type identity even when a sibling scalar uses a private wrapper.
    if (!changed)
        return type;
    if (type->code() == TypeCode::Tuple)
        return TupleType::create(fields);
    StructTypeFactory record;
    for (size_t i = 0; i < fields.size(); ++i)
        record.add(tree::childName(type, i), fields[i]);
    return record.build();
}
} // namespace

Type *transferTreeType(Type *type, bool upload) {
    return core::type::tree::mapLeaves(type, [&](const std::string &, Type *leaf) -> Type * {
        if (!upload) {
            const auto *device = asDeviceType(leaf);
            return device ? device->hostType() : nullptr;
        }
        if (deviceScalarDType(leaf))
            return DeviceType::get(leaf);
        const tensor::TensorFacts facts = tensor::tensorFactsOf(leaf);
        const bool carried = !facts.dtype || *facts.dtype == TypeCode::Float32 ||
                             *facts.dtype == TypeCode::Int64 || *facts.dtype == TypeCode::Bool;
        return deviceArrayType(leaf) && carried ? DeviceType::get(leaf) : nullptr;
    });
}
Type *blockResidentType(Type *type) {
    return mapPlacementLeaves(type, [](Type *leaf) -> Type * {
        if (deviceScalarDType(leaf))
            return DeviceType::get(leaf);
        return deviceArrayType(leaf) ? leaf : nullptr;
    });
}
Type *blockDownloadType(Type *type) {
    return mapPlacementLeaves(type, [](Type *leaf) -> Type * {
        if (const auto *device = asDeviceType(leaf))
            return device->hostType();
        if (isOptimizerState(leaf))
            return leaf;
        if (leaf &&
            (deviceArrayType(leaf) || deviceScalarDType(leaf) || leaf->code() == TypeCode::Bool))
            return leaf;
        return nullptr;
    });
}
slot_t wrapDevice(std::shared_ptr<DeviceValue> value) {
    auto owner = std::make_unique<std::shared_ptr<DeviceValue>>(std::move(value));
    td::ForeignResourceDescriptor descriptor;
    descriptor.kind    = "tiles.Device";
    descriptor.deleter = [](void *p) { delete static_cast<std::shared_ptr<DeviceValue> *>(p); };
    auto *wrapper      = td::ForeignResourceObject::createAt(
        std::source_location::current(),
        core::mm::autoSpace(),
        std::move(descriptor),
        owner.get());
    owner.release();
    return td::toSlot(wrapper);
}
HostLeafSnapshot snapshotHostLeaf(Type *type, slot_t value, std::string_view op) {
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
    if (!deviceArrayType(type))
        throw std::runtime_error("upload requires a supported scalar or tensor leaf");
    const auto *array = td::fromSlot<tensor::Array *>(value);
    if (!array)
        throw std::runtime_error("upload requires a tensor value");
    array->requireHostElements(op);
    const auto dtype = dtypeOfElementType(array->dtype());
    if (dtype != DType::F32 && dtype != DType::I64 && dtype != DType::Bool)
        throw std::runtime_error("upload currently requires f32, i64 or bool tensor leaves");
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
    if (dtype != DType::F32 && dtype != DType::I64 && dtype != DType::Bool)
        throw std::runtime_error("download tensor type mismatch");
    const auto element  = elementTypeOf(dtype);
    const auto expected = tensor::tensorFactsOf(type);
    if (!deviceArrayType(type) || (expected.dtype && expected.dtype != element) ||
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
    std::unique_ptr<core::mm::RootHandle> original;
    std::optional<slot_t> scalar;
    std::optional<size_t> alias;
    bool statePayload = false;
    bool fresh        = false;
    slot_t restored{};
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
        auto *out   = ::Tuple::createAt(
            std::source_location::current(),
            tuple->size(),
            core::mm::autoSpace());
        for (size_t i = 0; i < tuple->size(); ++i)
            out->set(i, rebuild(tuple->typeAt(i), leaf), tuple);
        return td::toSlot(out);
    }
    if (type->code() == TypeCode::Struct) {
        auto *record = static_cast<StructType *>(type);
        auto *out    = ::Struct::createAt(
            std::source_location::current(),
            record->size(),
            core::mm::autoSpace());
        for (size_t i = 0; i < record->size(); ++i)
            out->set(i, rebuild(record->typeAt(i), leaf), record);
        return td::toSlot(out);
    }
    return leaf(type);
}
} // namespace
slot_t transferTree(ArgsView &norm, bool upload) {
    return transferTree(norm.type(0), norm.slot(0), upload);
}
namespace {
slot_t transfer(
    Type *inputType, slot_t value, bool upload, bool ordinary, bool useCuda,
    bool hostResult = false) {
    Type *outputType = nullptr;
    std::vector<Leaf> leaves;
    {
        core::mm::NoCollectionScope guard;
        if (hostResult)
            outputType = inputType;
        else if (ordinary && upload)
            outputType = blockResidentType(inputType);
        else if (ordinary)
            outputType = blockDownloadType(inputType);
        else
            outputType = transferTreeType(inputType, upload);
        if (!outputType)
            throw std::runtime_error("unsupported transfer tree type");
        const bool downloadBlocks = ordinary && !upload;
        // Track aliases by the value object, since different views may share a device block.
        std::unordered_map<const td::Object *, size_t> downloadedObjects;
        const auto repeat = [&](const td::Object *object, Leaf &leaf) {
            const auto [previous, inserted] = downloadedObjects.try_emplace(object, leaves.size());
            if (!inserted)
                leaf.alias = previous->second;
            return !inserted;
        };
        const auto keepHost = [](Leaf &leaf, td::Object *object, Type *type) {
            leaf.original = std::make_unique<core::mm::RootHandle>(
                core::mm::autoSpace(),
                object,
                type,
                "tiles.transfer.host_value");
        };
        auto snapshot = [&](Type *type, slot_t value) {
            Leaf out{};
            if (hostResult && !deviceArrayType(type)) {
                // The public transfer surface is T => T: a leaf that is not a device array is
                // already an ordinary value, so uploading or downloading it changes nothing.
                if (isGCTraced(type->code()))
                    keepHost(out, td::fromSlot<td::Object *>(value), type);
                else
                    out.scalar = value;
                leaves.push_back(std::move(out));
                return;
            }
            if (!upload && asDeviceType(type)) {
                auto *wrapper = td::fromSlot<td::ForeignResourceObject *>(value);
                out.device    = *wrapper->resourceAs<std::shared_ptr<DeviceValue>>();
            } else if (deviceArrayType(type)) {
                auto *array = td::fromSlot<Array *>(value);
                if (!array)
                    throw std::runtime_error("missing transfer Array");
                out.device = borrowResidentBlock(*array);
                if (out.device && downloadBlocks && repeat(array, out))
                    out.device.reset();
                if (!out.device && !out.alias && ordinary && (!upload || !useCuda))
                    keepHost(out, array, type);
            } else if (downloadBlocks) {
                if (isGCTraced(type->code()))
                    keepHost(out, td::fromSlot<td::Object *>(value), type);
                else
                    out.scalar = value;
            }
            if (out.device) {
                out.shape = out.device->shape;
                out.dtype = out.device->dtype;
            } else if (upload && !out.original) {
                auto host =
                    snapshotHostLeaf(type, value, ordinary ? "tiles:retain_block" : "tiles:upload");
                out.dtype = host.dtype;
                out.shape = std::move(host.shape);
                out.bytes = std::move(host.bytes);
            }
            leaves.push_back(std::move(out));
        };
        auto snapshotValue = [&](Type *type, slot_t value) {
            if (!downloadBlocks || !isOptimizerState(type)) {
                snapshot(type, value);
                return;
            }
            auto *state = td::fromSlot<nn::OptimizerStateObject *>(value);
            if (!state)
                throw std::runtime_error("missing transfer OptimizerState");
            const auto index = leaves.size();
            Leaf out{};
            if (repeat(state, out)) {
                leaves.push_back(std::move(out));
                return;
            }
            keepHost(out, state, type);
            leaves.push_back(std::move(out));
            walk(state->treesType(), td::toSlot(state->trees()), snapshot);
            if (auto *clock = state->clock())
                snapshot(nn::OptimizerStateObject::clockType(), td::toSlot(clock));
            // The nested leaves share the enclosing transfer batch, including any aliases
            // already visited in its other fields. A fully host state can be passed through.
            const auto needsDownload = [](const Leaf &leaf) { return leaf.device || leaf.alias; };
            if (std::ranges::any_of(std::span(leaves).subspan(index + 1), needsDownload))
                leaves[index].statePayload = true;
            else
                leaves.resize(index + 1);
        };
        walk(inputType, value, snapshotValue);
    }
    // The forest moves as one batch: one stream, one pinned staging region and
    // one synchronisation per direction. Each leaf keeps its own device block,
    // and result order is the walk order used by `materialize` below.
    if (upload) {
        std::vector<HostLeaf> batch;
        std::vector<size_t> uploads;
        for (size_t i = 0; i < leaves.size(); ++i) {
            auto &leaf = leaves[i];
            // An ordinary transfer (`T => T`, a block runner, a public result) keeps scalar
            // leaves as host values; only the internal resident form uploads them as devices.
            if (leaf.original || (leaf.scalar && ordinary))
                continue;
            if (leaf.device) {
                if (!useCuda)
                    throw std::runtime_error(
                        "a device Array needs an explicit download before host execution");
                // A registered ordinary block was already allocated by this run's backend.
                continue;
            }
            if (useCuda) {
                uploads.push_back(i);
                batch.push_back(HostLeaf{leaf.shape, leaf.dtype, leaf.bytes});
            } else {
                leaf.device = retainHostBytes(leaf.shape, leaf.dtype, std::move(leaf.bytes));
            }
        }
        if (!batch.empty()) {
            auto placed = uploadValues(batch);
            if (placed.size() != uploads.size())
                throw std::runtime_error("device upload returned the wrong leaf count");
            for (size_t i = 0; i < uploads.size(); ++i)
                leaves[uploads[i]].device = std::move(placed[i]);
        }
    } else {
        std::vector<const DeviceValue *> batch;
        std::vector<size_t> downloads;
        for (size_t i = 0; i < leaves.size(); ++i)
            if (leaves[i].device) {
                downloads.push_back(i);
                batch.push_back(leaves[i].device.get());
            }
        if (!batch.empty()) {
            auto downloaded = downloadValues(batch);
            if (downloaded.size() != downloads.size())
                throw std::runtime_error("device download returned the wrong leaf count");
            for (size_t i = 0; i < downloads.size(); ++i)
                leaves[downloads[i]].bytes = std::move(downloaded[i]);
        }
    }
    core::mm::NoCollectionScope guard;
    size_t index     = 0;
    const auto restore = [&](auto &self, Type *type) -> slot_t {
        auto &leaf = leaves.at(index++);
        if (leaf.alias)
            return leaves.at(*leaf.alias).restored;
        if (leaf.statePayload) {
            const auto *state = leaf.original->getAs<nn::OptimizerStateObject>();
            auto read         = [&](Type *part) { return self(self, part); };
            auto *trees       = td::fromSlot<::Tuple *>(rebuild(state->treesType(), read));
            const size_t clockLeaf = index;
            auto *clock = state->clock()
                              ? td::fromSlot<Array *>(read(nn::OptimizerStateObject::clockType()))
                              : nullptr;
            // The new state adopts its trees and clock instead of retaining them. The clock
            // leaf's count therefore belongs to the state and is not the rebuild's to release.
            if (state->clock()) {
                size_t adopted = clockLeaf;
                while (leaves[adopted].alias)
                    adopted = *leaves[adopted].alias;
                leaves[adopted].fresh = false;
            }
            // The clock may be the input state's own host array, which this state borrows: take
            // the count the new state keeps. A downloaded clock is fresh and gives its count.
            if (clock != nullptr && clock == state->clock())
                clock->retainCount();
            auto *host = nn::OptimizerStateObject::createAt(
                std::source_location::current(),
                trees,
                state->treesType(),
                state->step(),
                core::mm::autoSpace(),
                clock);
            leaf.fresh           = true;
            return leaf.restored = td::toSlot(host);
        }
        if (leaf.original)
            return leaf.restored = td::toSlot(leaf.original->get());
        if (leaf.scalar)
            return *leaf.scalar;
        if (upload) {
            if (ordinary && deviceArrayType(type))
                leaf.restored = residentArrayValue(type, leaf.device);
            else
                leaf.restored = wrapDevice(std::move(leaf.device));
            leaf.fresh = true;
            return leaf.restored;
        }
        // The readback of one leaf, in the same function a resident leaf reaches without a device.
        leaf.restored = hostLeafValue(type, leaf.shape, leaf.dtype, leaf.bytes);
        leaf.fresh    = deviceArrayType(type);
        return leaf.restored;
    };
    auto materialize = [&](Type *type) { return restore(restore, type); };
    const bool rootIsLeaf =
        outputType->code() != TypeCode::Tuple && outputType->code() != TypeCode::Struct;
    const auto result = rebuild(outputType, materialize);
    // A fresh leaf entered the rebuilt tree through a retaining set; the creator's count is
    // therefore the rebuild's to give back. A fresh root leaf is returned with that count.
    for (size_t i = 0; i < leaves.size(); ++i) {
        Leaf &leaf = leaves[i];
        if (!leaf.fresh || (rootIsLeaf && i == 0))
            continue;
        if (auto *object = td::fromSlot<td::Object *>(leaf.restored);
            object != nullptr && object->isCountedAllocation())
            object->releaseCount();
    }
    return result;
}
} // namespace

slot_t transferTree(Type *inputType, slot_t value, bool upload) {
    return transfer(inputType, value, upload, false, true);
}

slot_t transferHostTree(ArgsView &norm, bool upload) {
    return transfer(norm.type(0), norm.slot(0), upload, true, true, true);
}

slot_t transferHostResultTree(Type *type, slot_t value, bool upload) {
    return transfer(type, value, upload, true, true, true);
}

slot_t transferBlockTree(Type *type, slot_t value, bool upload, bool useCuda) {
    return transfer(type, value, upload, true, useCuda);
}
} // namespace camel::tiles
