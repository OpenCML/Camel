// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/base.h"

#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/mm/value_size.h"
#include "camel/core/rt/make.h"

#include <vector>

namespace camel::core::rtdata {

void markSharedTree(Object *object, const type::Type *type) noexcept {
    if (object == nullptr || object->countIsZero() || object->countIsShared()) {
        return;
    }
    object->markSharedCount();
    if (camel::core::mm::Block *block = object->heldBlock()) {
        block->markSharedAcrossTasks();
    }
    object->visitRefs(
        [](Object *child, const type::Type *childType, const RefTraceInfo &) {
            markSharedTree(child, childType);
        },
        type);
}

struct ReleaseQueue {
    std::vector<Object *> pending;
};

void dropCountedReference(Object *object, ReleaseQueue *queue) noexcept {
    if (object == nullptr) {
        return;
    }
    if (object->dropCount() && queue != nullptr) {
        queue->pending.push_back(object);
    }
}

bool releaseValuesAtZero() noexcept {
    // In mark-sweep the collector owns the value lifetime and a count reaching zero is only a
    // number the check mode reads. In count mode the count itself is the lifetime and release
    // starts the worklist below.
    return camel::core::mm::collectorMode() == camel::core::mm::CollectorMode::Count;
}

void Object::release() noexcept {
    if (count() != 0) {
        return;
    }
    ReleaseQueue queue;
    queue.pending.push_back(this);
    while (!queue.pending.empty()) {
        Object *object = queue.pending.back();
        queue.pending.pop_back();
        // A value is released exactly once: the drop that reached zero is the only one that queues
        // it. The count check keeps a second call from freeing a live value through a stale
        // pointer.
        if (object->count() != 0) {
            continue;
        }
        const uint32_t bytes = camel::core::mm::sizeForFree(object->kind(), object);
        if (object->isCountedAllocation()) {
            camel::rt::detail::noteCountedValueRelease();
        }
        object->dropReferences(&queue);
        object->releaseExternal();
        object->finalizeOnce();
        camel::core::mm::autoSpace().forgetFinalizable(object);
        camel::core::mm::autoSpace().free(object, bytes);
    }
}

void releaseRegionObjects(Object *const *objects, size_t count) noexcept {
    ReleaseQueue queue;
    // Every region object drops its references before the counted children they reach are
    // released: a child can be held by more than one of them, and releasing one early would
    // free it before the others drop their counts.
    for (size_t i = 0; i < count; ++i) {
        Object *object = objects[i];
        if (object == nullptr) {
            continue;
        }
        object->dropReferences(&queue);
        object->releaseExternal();
        object->finalizeOnce();
    }
    while (!queue.pending.empty()) {
        Object *child = queue.pending.back();
        queue.pending.pop_back();
        child->release();
    }
}

} // namespace camel::core::rtdata