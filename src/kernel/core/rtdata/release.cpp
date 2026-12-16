// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/base.h"

#include "camel/core/mm.h"
#include "camel/core/mm/value_size.h"

#include <vector>

namespace camel::core::rtdata {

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
    if (count_ != 0) {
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
        if (object->count_ != 0) {
            continue;
        }
        const uint32_t bytes = camel::core::mm::sizeForFree(object->kind(), object);
        object->dropReferences(&queue);
        object->releaseExternal();
        object->finalizeOnce();
        camel::core::mm::autoSpace().forgetFinalizable(object);
        camel::core::mm::autoSpace().free(object, bytes);
    }
}

} // namespace camel::core::rtdata