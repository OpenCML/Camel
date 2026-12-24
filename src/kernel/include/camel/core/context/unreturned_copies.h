// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame.h"

#include <atomic>
#include <cstdint>

namespace camel::core::context {

// C-560 removes this helper together with the unreturned-copy mechanism. The counts live in the
// frame's dynamic tail and two branch chains of one frame (a forkShared value) apply their ref rows
// to the same counts concurrently: the frame-return wait keeps the frame alive until its chains
// have joined, but it does not serialize the two writers (the retain and consume rows in
// exec_plan.cpp and the take at release in exec_plan_store.cpp). Keep the operations atomic until
// the mechanism itself goes away; the zero-crash acceptance criterion needs this and the wait.

inline bool hasUnreturnedCopySlot(const Frame &frame, data_idx_t slot) noexcept {
    const type::TupleType *layout = frame.runtimeDataLayout();
    return slot > 0 && layout != nullptr && static_cast<size_t>(slot) < layout->size();
}

inline uint32_t *unreturnedCopiesBase(Frame &frame) noexcept {
    const type::TupleType *layout = frame.runtimeDataLayout();
    const size_t slots =
        layout != nullptr && layout->size() != 0 ? static_cast<size_t>(layout->size()) : size_t{1};
    return reinterpret_cast<uint32_t *>(frame.slotBase() + slots);
}

inline void retainUnreturnedCopies(Frame &frame, data_idx_t slot, uint32_t count) noexcept {
    if (count == 0 || !hasUnreturnedCopySlot(frame, slot)) {
        return;
    }
    std::atomic_ref<uint32_t> copies(unreturnedCopiesBase(frame)[static_cast<size_t>(slot)]);
    copies.fetch_add(count, std::memory_order_relaxed);
}

inline void consumeUnreturnedCopies(Frame &frame, data_idx_t slot, uint32_t count) noexcept {
    if (count == 0 || !hasUnreturnedCopySlot(frame, slot)) {
        return;
    }
    std::atomic_ref<uint32_t> copies(unreturnedCopiesBase(frame)[static_cast<size_t>(slot)]);
    uint32_t seen = copies.load(std::memory_order_acquire);
    while (seen != 0) {
        const uint32_t next = seen > count ? seen - count : 0;
        if (copies.compare_exchange_weak(
                seen,
                next,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            return;
        }
    }
}

inline uint32_t takeUnreturnedCopies(Frame &frame, data_idx_t slot) noexcept {
    if (!hasUnreturnedCopySlot(frame, slot)) {
        return 0;
    }
    std::atomic_ref<uint32_t> copies(unreturnedCopiesBase(frame)[static_cast<size_t>(slot)]);
    return copies.exchange(0, std::memory_order_acq_rel);
}

} // namespace camel::core::context