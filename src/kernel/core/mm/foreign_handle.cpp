// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm/foreign_handle.h"

#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/view.h"

#include <stdexcept>
#include <utility>

// The handle implementation is intentionally small: lifetime is still owned by the tracing GC, and
// handles only describe what native code may safely do with the pointed-to Camel object.

namespace camel::core::mm {

ForeignRootedHandle::ForeignRootedHandle(
    GenerationalAllocatorWithGC &allocator, rtdata::Object *object, const type::Type *type,
    std::string name)
    : root_(allocator, object, type, name.empty() ? "ForeignRootedHandle" : std::move(name)) {
    // A handle outlives the read that produced the object: a compact
    // element view cannot be handed to native code, which may keep it.
    CAMEL_ASSERT_NOT_VIEW(rtdata::toSlot(object), type, "a foreign rooted handle");
    rtdata::noteForeignRootedHandleCreated();
}

ForeignRootedHandle::~ForeignRootedHandle() { rtdata::noteForeignRootedHandleDestroyed(); }

ForeignPinnedHandle::ForeignPinnedHandle(
    GenerationalAllocatorWithGC &allocator, rtdata::Object *object, const type::Type *type,
    std::string name)
    : root_(allocator, object, type, name.empty() ? "ForeignPinnedHandle" : std::move(name)) {
    CAMEL_ASSERT_NOT_VIEW(rtdata::toSlot(object), type, "a foreign pinned handle");
    // Every address is stable in this heap, so what this handle promises is what a rooted handle
    // promises. The class stays because native code asks for a pinned handle by name.
    pinnedAddress_ = object;
    rtdata::noteForeignPinnedHandleCreated();
}

ForeignPinnedHandle::~ForeignPinnedHandle() { rtdata::noteForeignPinnedHandleDestroyed(); }

namespace {

struct CountingResource {
    int value         = 0;
    int *disposeCount = nullptr;
};

rtdata::ForeignResourceDescriptor selfTestDescriptor() {
    return rtdata::ForeignResourceDescriptor{
        .kind = "gc.foreign_resource.selftest",
        .deleter =
            [](void *resource) {
                auto *counter = static_cast<CountingResource *>(resource);
                if (counter->disposeCount) {
                    ++*counter->disposeCount;
                }
                delete counter;
            },
        .clone = {},
        .trace = {},
        .containsCamelReferences = false,
        .finalizable             = true,
        .movable                 = true,
        .pinned                  = false,
    };
}

} // namespace

bool debugRunForeignResourceSelfTest(GenerationalAllocatorWithGC &allocator) {
    rtdata::resetForeignResourceStatsForTests();

    int disposeCount = 0;
    auto *resource   = new CountingResource{
        .value        = 7,
        .disposeCount = &disposeCount,
    };
    // The count looks for the kind the state module's reference descriptor carries, so a block of
    // any other kind must not be counted: this is the half of the check that a Ref-only program
    // cannot give, because such a program has nothing else to mistake for a box.
    const rtdata::ForeignResourceStats beforeCounted = rtdata::foreignResourceStats();
    rtdata::ForeignResourceObject *object =
        rtdata::ForeignResourceObject::create(allocator, selfTestDescriptor(), resource);
    const rtdata::ForeignResourceStats afterCounted = rtdata::foreignResourceStats();
    if (afterCounted.createdControlBlocks != beforeCounted.createdControlBlocks + 1) {
        throw std::runtime_error("foreign resource self-test did not make one control block");
    }
    if (afterCounted.createdCountedBlocks != beforeCounted.createdCountedBlocks) {
        throw std::runtime_error(
            "foreign resource self-test counted a block whose kind is not the reference's");
    }

    {
        ForeignRootedHandle rooted(
            allocator,
            object,
            nullptr,
            "GC.foreign_resource.selftest.rooted");

        // The heap never moves a value, so the object a rooted handle names is at the same
        // address after a collection as it was before it. The test runs one anyway: that
        // property is what the pinned handle below is allowed to assume.
        allocator.majorGC();

        object = rooted.getAs<rtdata::ForeignResourceObject>();
        if (!object || object->resourceAs<CountingResource>()->value != 7) {
            throw std::runtime_error("foreign resource self-test lost the native payload");
        }
        if (disposeCount != 0) {
            throw std::runtime_error("foreign resource self-test disposed during wrapper move");
        }

        ForeignPinnedHandle pinned(
            allocator,
            object,
            nullptr,
            "GC.foreign_resource.selftest.pinned");
        void *stableAddress = pinned.address();
        allocator.majorGC();
        if (pinned.address() != stableAddress || pinned.get() != stableAddress) {
            throw std::runtime_error("foreign resource self-test moved a pinned object");
        }

        object = pinned.getAs<rtdata::ForeignResourceObject>();
        object->dispose();
        object->dispose();
        if (disposeCount != 1) {
            throw std::runtime_error("foreign resource self-test dispose was not idempotent");
        }

        bool accessFailed = false;
        try {
            (void)object->resource();
        } catch (const std::runtime_error &) {
            accessFailed = true;
        }
        if (!accessFailed) {
            throw std::runtime_error("foreign resource self-test allowed disposed access");
        }
    }

    allocator.majorGC();

    const rtdata::ForeignResourceStats stats = rtdata::foreignResourceStats();
    if (stats.createdControlBlocks != 1 || stats.disposedResources != 1 ||
        stats.finalizedWrappers != 1 || stats.releasedControlBlocks != 1 ||
        stats.liveControlBlocks != 0 || stats.activeRootedHandles != 0 ||
        stats.activePinnedHandles != 0 || stats.createdRootedHandles != 1 ||
        stats.createdPinnedHandles != 1) {
        throw std::runtime_error("foreign resource self-test stats did not match lifecycle");
    }

    return true;
}

} // namespace camel::core::mm
