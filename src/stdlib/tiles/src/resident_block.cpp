// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Ordinary Array blocks retain native allocations without reading their payloads.

#include "tiles/internal/resident_block.h"
#include "camel/core/mm/block.h"
#include "camel/core/mm/gen.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/type/composite/array.h"
#include "tiles/internal/dtype_map.h"
#ifdef CAMEL_TILES_CUDA
#include "tiles/internal/cuda_backend.h"
#endif

#include <atomic>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <source_location>
#include <stdexcept>
#include <unordered_map>

namespace camel::tiles {
namespace {
namespace mm = core::mm;
namespace td = core::rtdata;

struct Owner {
    mm::Block *block = nullptr;
    DType dtype;
    uint64_t base;
    size_t size;
    std::shared_ptr<DeviceStorage> storage;
    std::shared_ptr<DeviceCompletion> completion;
    Owner *next       = nullptr;
    Owner *nextAtExit = nullptr;
};

struct Registry {
    std::mutex mutex;
    std::unordered_map<const mm::Block *, Owner *> owners;
    std::atomic<Owner *> retired{nullptr};
    std::atomic<bool> closing{false};
    std::atomic<unsigned> polls{0};
};

void reclaim(Registry &registry, bool closing) noexcept;
void closeRegistry(Registry &table) noexcept;

Registry &registry() {
    // DLPack and GC can release a Block after a Context ends. The process owns the
    // registration, and its exit pass drains entries retired by the last Context.
    static auto *table = [] {
        auto *result       = new Registry();
        const auto cleanup = [] { closeRegistry(registry()); };
        if (std::atexit(cleanup) != 0) {
            delete result;
            throw std::runtime_error("cannot register Tiles block cleanup");
        }
#ifdef CAMEL_TILES_CUDA
        cuda_detail::exchangePressureReclaimer(&pollRetiredBlocks);
#endif
        return result;
    }();
    return *table;
}

void enqueue(Registry &table, Owner *owner) noexcept {
    auto *head = table.retired.load(std::memory_order_relaxed);
    do {
        owner->next = head;
    } while (!table.retired.compare_exchange_weak(
        head,
        owner,
        std::memory_order_release,
        std::memory_order_relaxed));
}

void retire(void *opaque) noexcept {
    auto *owner = static_cast<Owner *>(opaque);
    auto &table = registry();
    {
        std::lock_guard lock(table.mutex);
        const auto found = table.owners.find(owner->block);
        if (found != table.owners.end() && found->second == owner)
            table.owners.erase(found);
        // Publish retirement before a shutdown snapshot can see this owner absent.
        enqueue(table, owner);
    }
}

void reclaim(Registry &table, bool closing) noexcept {
    do {
        auto *current = table.retired.exchange(nullptr, std::memory_order_acquire);
        if (!current)
            return;
        while (current) {
            auto *owner = current;
            current     = current->next;
            try {
                if (owner->completion) {
                    if (closing)
                        owner->completion->wait();
                    else if (!owner->completion->ready()) {
                        enqueue(table, owner);
                        continue;
                    }
                }
            } catch (...) {
                // A published submission records its fault for its observers.
                // Releasing an unobserved value cannot raise a new runtime fault.
            }
            delete owner;
        }
    } while (closing);
}

void closeRegistry(Registry &table) noexcept {
    // A poll may already own a retired list outside the registry mutex. Let it
    // finish before taking the snapshot; from here only this exit pass deletes
    // owners. Block finalization still enqueues normally, including during wait().
    table.closing.store(true);
    while (const auto active = table.polls.load())
        table.polls.wait(active);
    Owner *live = nullptr;
    {
        std::lock_guard lock(table.mutex);
        for (const auto &[block, owner] : table.owners) {
            if (owner->completion) {
                owner->nextAtExit = live;
                live              = owner;
            }
        }
    }
    // The last live Arrays may never be collected. Join their work without taking
    // the storage away from them or allocating during shutdown.
    for (auto *owner = live; owner; owner = owner->nextAtExit) {
        try {
            owner->completion->wait();
        } catch (...) {
            // A fault remains on its token for a caller that observes the result.
        }
    }
    reclaim(table, true);
}

std::shared_ptr<mm::Block> pin(mm::Block *block) {
    block->retain();
    return {block, [](mm::Block *p) { p->release(); }};
}

std::shared_ptr<mm::Block> adopt(const DeviceValue &value, size_t size) {
    auto &table = registry();
    if (!value.owner || (size && !value.address) || value.offset ||
        size > std::numeric_limits<uint64_t>::max() - value.address ||
        value.address > std::numeric_limits<uintptr_t>::max() ||
        size > std::numeric_limits<uintptr_t>::max() - value.address)
        throw std::invalid_argument("invalid allocated device block");
    auto owner  = std::make_unique<Owner>(Owner{
        .dtype      = value.dtype,
        .base       = value.address,
        .size       = size,
        .storage    = value.owner,
        .completion = value.completion});
    auto *block = mm::Block::adoptExternal(
        reinterpret_cast<void *>(static_cast<uintptr_t>(value.address)),
        size,
        {&retire, owner.get()},
        value.placement);
    auto *record  = owner.release();
    record->block = block;
    std::shared_ptr<mm::Block> pinned(block, [](mm::Block *p) { p->release(); });
    {
        std::lock_guard lock(table.mutex);
        if (!table.owners.emplace(block, record).second)
            throw std::logic_error("duplicate resident block");
    }
    return pinned;
}
} // namespace

void pollRetiredBlocks() noexcept {
    try {
        auto &table = registry();
        if (!table.retired.load(std::memory_order_acquire) || table.closing.load())
            return;
        table.polls.fetch_add(1);
        if (!table.closing.load())
            reclaim(table, false);
        if (table.polls.fetch_sub(1) == 1 && table.closing.load())
            table.polls.notify_all();
    } catch (...) {
        // No block can have been published if the registry could not be initialized.
    }
}

std::shared_ptr<DeviceValue> borrowResidentBlock(const Array &array) {
    auto *block = array.block();
    if (!block || block->device().device_type == core::array::kDLCPU)
        return {};
    auto retained      = pin(block);
    const Owner *owner = nullptr;
    {
        auto &table = registry();
        std::lock_guard lock(table.mutex);
        const auto found = table.owners.find(block);
        if (found != table.owners.end())
            owner = found->second;
    }
    if (!owner)
        throw std::invalid_argument("device array belongs to another backend");
    const auto dtype  = dtypeOfElementType(array.dtype());
    const auto offset = array.blockOffset();
    if (!array.isCompact() || !dtype || *dtype != owner->dtype ||
        array.elementSize() != dtypeWidth(*dtype))
        throw std::invalid_argument("invalid resident Array layout");
    auto shape        = array.shapeVector();
    const auto extent = bytes(Node{.shape = shape, .dtype = *dtype});
    if (block->bytes() != owner->size || offset % dtypeWidth(*dtype) || offset > owner->size ||
        extent > owner->size - offset)
        throw std::invalid_argument("resident Array view exceeds its block");
    return std::make_shared<DeviceValue>(DeviceValue{
        .shape      = std::move(shape),
        .dtype      = *dtype,
        .address    = owner->base + offset,
        .owner      = owner->storage,
        .completion = owner->completion,
        .placement  = block->device(),
        .block      = std::move(retained),
        .offset     = offset});
}

slot_t residentArrayValue(core::type::Type *type, const std::shared_ptr<DeviceValue> &value) {
    if (!value || !deviceArrayType(type) || value->placement.device_type == core::array::kDLCPU)
        throw std::invalid_argument("expected a resident Array");
    const auto element = elementTypeOf(value->dtype);
    const auto exact =
        core::type::ArrayType::create(core::type::Type::create(element), value->shape);
    if (!type->assignableFrom(exact))
        throw std::invalid_argument("resident Array does not match its declared type");
    const auto size = bytes(Node{.shape = value->shape, .dtype = value->dtype});
    auto block      = value->block ? value->block : adopt(*value, size);
    if (value->offset > block->bytes() || size > block->bytes() - value->offset)
        throw std::invalid_argument("resident Array result exceeds its block");
    return td::toSlot(
        Array::wrapAt(
            std::source_location::current(),
            mm::autoSpace(),
            static_cast<const core::type::ArrayType *>(exact),
            value->shape,
            block.get(),
            value->offset,
            value->offset != 0 || size != block->bytes()));
}

} // namespace camel::tiles
