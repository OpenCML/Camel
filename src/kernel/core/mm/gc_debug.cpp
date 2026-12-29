// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"
#include "camel/core/mm/value_size.h"

#include "camel/core/mm/root_handle.h"

#include <algorithm>
#include <format>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

// Debug configuration, heap verification, and diagnostic formatting for the
// generational GC. Keeping this separate from gen.cpp keeps the allocator hot path
// easier to inspect while preserving private invariant checks in one place.

namespace camel::core::mm {

void GenerationalAllocatorWithGC::configureDebug(DebugConfig config) {
    std::lock_guard<std::mutex> lock(mutex_);
    debugConfig_                = config;
    recordLayouts_              = recordLayouts_ || config.verifyBeforeGC || config.verifyAfterGC;
    // A diagnostic that walks the values, or runs a stress collection from an allocation, needs
    // every value allocation to be exclusive with that walk: the count path then takes the
    // allocator lock, as the mark-sweep path does.
    countLocked_ = countMode_ && (heapLimitBytes_ != 0 || config.stressEveryNAllocations != 0 ||
                                  config.stressEveryNSafepoints != 0 || config.verifyBeforeGC ||
                                  config.verifyAfterGC || config.checkMarks || config.checkCounts);
    pendingSafepointCollection_ = CollectionKind::None;
    explicitCollectionPending_.store(false, std::memory_order_relaxed);
    // GC stress deliberately turns normal safepoints into collection opportunities. Keep the
    // runtime-visible slow-path flag in sync so schedulers can stay cheap when diagnostics are off.
    publishSafepointSlowPathUnlocked();
}

GenerationalAllocatorWithGC::DebugConfig GenerationalAllocatorWithGC::debugConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return debugConfig_;
}

GenerationalAllocatorWithGC::RuntimeStats GenerationalAllocatorWithGC::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    RuntimeStats result          = stats_;
    result.largeLiveBytes        = largeLiveBytes_;
    result.largeBudgetBytes      = largeObjBudget_;
    result.largeGrowthPercent    = largeObjGrowthPercent_;
    result.elderLiveBytes        = elderLiveBytes_;
    result.elderBudgetBytes      = elderBudget_;
    result.elderBlockLiveBytes   = elderBlockLiveBytes_;
    result.elderBlockBudgetBytes = elderBlockBudget_;
    if (countMode_) {
        // Count mode's values live in the count space, and their large ones in the large-object
        // space: the elder reading is the count space's pages and segments, so a statistics line
        // says what this mode holds instead of the empty elder free list.
        const GradedReadings count = countValues_.readings();
        result.elderLiveBytes      = count.handedOutBytes;
        result.elderReservedBytes  = count.mappedBytes;
        result.elderSegments       = count.segments;
        result.elderBytesAllocated = count.requestedBytes;
    } else {
        const SpaceUsage elder    = elderGenSpace_.usage();
        result.elderReservedBytes = elder.reservedBytes;
        result.elderSegments      = elder.segments;
    }
    result.rootSourceCount   = rootSourceCountUnlocked();
    return result;
}

std::vector<std::string> GenerationalAllocatorWithGC::rootSourceDescriptions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> sources;
    for (const ObjectRootSetEntry &entry : objectRootSets_) {
        const size_t held = entry.set == nullptr ? 0 : entry.set->size();
        sources.push_back(std::format("{}({})", entry.name, held));
    }
    for (const auto &entry : externalRootTracers_) {
        sources.push_back(entry.name);
    }
    for (RootHandle *handle = rootHandles_; handle != nullptr; handle = handle->next_) {
        sources.push_back(handle->name());
    }
    return sources;
}

std::vector<std::string> GenerationalAllocatorWithGC::graphSweeperDescriptions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> sweepers;
    sweepers.reserve(graphSweepers_.size());
    for (const GraphSweeperEntry &entry : graphSweepers_) {
        sweepers.push_back(entry.name);
    }
    return sweepers;
}

std::vector<GenerationalAllocatorWithGC::HeapVerificationIssue>
GenerationalAllocatorWithGC::verifyHeap() {
    std::lock_guard<std::mutex> lock(mutex_);
    return verifyHeapUnlocked();
}

void GenerationalAllocatorWithGC::verifyHeapOrThrow(std::string_view where) {
    std::lock_guard<std::mutex> lock(mutex_);
    throwIfVerificationFailed(verifyHeapUnlocked(), where);
}

size_t GenerationalAllocatorWithGC::rootSourceCountUnlocked() const {
    return objectRootSets_.size() + externalRootTracers_.size() + rootHandleCount_;
}

std::string
GenerationalAllocatorWithGC::formatVerificationIssue(const HeapVerificationIssue &issue) {
    std::ostringstream os;
    os << issue.message;
    if (!issue.path.empty()) {
        os << " | path=" << issue.path;
    }
    if (!issue.owner.empty()) {
        os << " | owner=" << issue.owner;
    }
    if (!issue.slotType.empty()) {
        os << " | slotType=" << issue.slotType;
    }
    if (!issue.region.empty()) {
        os << " | region=" << issue.region;
    }
    if (issue.object != 0) {
        os << " | object=0x" << std::hex << issue.object << std::dec;
    }
    if (issue.target != 0) {
        os << " | target=0x" << std::hex << issue.target << std::dec;
    }
    return os.str();
}

GenerationalAllocatorWithGC::HeapVerificationIssue GenerationalAllocatorWithGC::makeIssue(
    std::string message, std::string path, std::string owner, std::string slotType,
    std::string region, uintptr_t object, uintptr_t target) {
    return HeapVerificationIssue{
        std::move(message),
        std::move(path),
        std::move(owner),
        std::move(slotType),
        std::move(region),
        object,
        target};
}

void GenerationalAllocatorWithGC::throwIfVerificationFailed(
    const std::vector<HeapVerificationIssue> &issues, std::string_view where) const {
    if (issues.empty()) {
        return;
    }

    std::ostringstream os;
    os << "GC heap verification failed";
    if (!where.empty()) {
        os << " " << where;
    }
    os << " with " << issues.size() << " issue(s):";
    const size_t limit = std::min<size_t>(issues.size(), 8);
    for (size_t i = 0; i < limit; ++i) {
        os << "\n  - " << formatVerificationIssue(issues[i]);
    }
    if (issues.size() > limit) {
        os << "\n  - ...";
    }
    throw std::runtime_error(os.str());
}

bool GenerationalAllocatorWithGC::autoRegionContainsPayload(
    const GrowableFreeListAllocator &allocator, rtdata::Object *object, std::string_view regionName,
    std::vector<HeapVerificationIssue> &issues, std::string_view path) const {
    if (!allocator.contains(object)) {
        return false;
    }

    // The block is its payload now, so a payload inside the region is inside its block: there is
    // no separate record in front of it that could lie outside. What the space records is checked
    // by validateAllocatedHeaders below, over every block it has handed out.
    return true;
}

bool GenerationalAllocatorWithGC::autoRegionContainsPayload(
    const LargeObjectAllocator &allocator, rtdata::Object *object,
    std::vector<HeapVerificationIssue> &issues, std::string_view path) const {
    if (!allocator.contains(object)) {
        return false;
    }

    // A large object's block has no allocator header, so what is verified here is what the sweep
    // will read: the kind the object states, and the size that kind gives. A kind nobody stated, or
    // a size that is not slot-aligned, would make the release free the wrong number of bytes.
    if (object->kind() == camel::core::rtdata::ValueKind::Unknown) {
        issues.push_back(makeIssue(
            "Large object states no kind",
            std::string(path),
            {},
            {},
            "auto.large",
            reinterpret_cast<uintptr_t>(object),
            reinterpret_cast<uintptr_t>(object)));
        return true;
    }
    if (sizeForFree(object->kind(), object) % alignof(slot_t) != 0) {
        issues.push_back(makeIssue(
            "The size a large object kind states is not slot-aligned",
            std::string(path),
            {},
            {},
            "auto.large",
            reinterpret_cast<uintptr_t>(object),
            reinterpret_cast<uintptr_t>(object)));
    }
    return true;
}

bool GenerationalAllocatorWithGC::knownObjectPointer(
    rtdata::Object *object, std::vector<HeapVerificationIssue> &issues,
    std::string_view path) const {
    if (!object) {
        return true;
    }
    if (autoRegionContainsPayload(elderGenSpace_, object, "auto.elder", issues, path) ||
        autoRegionContainsPayload(largeObjSpace_, object, issues, path)) {
        return true;
    }
    // Count mode's values live in the count space: the verification walk reaches them the same
    // way it reaches the elder space's.
    if (countMode_ && countValues_.contains(object)) {
        return true;
    }

    if (graphSpace().contains(object) || permSpace().contains(object) ||
        metaSpace().contains(object)) {
        return true;
    }
    return false;
}

void GenerationalAllocatorWithGC::validateAllocatedHeaders(
    std::vector<HeapVerificationIssue> &issues, const GrowableFreeListAllocator &allocator,
    std::string_view regionName) const {
    allocator.iterateAllocated([&](void *payload, size_t blockBytes) {
        // The space's record is the only statement of a block's extent there is; a pointer the
        // space no longer holds, or a length that is not a whole number of slots, is a record that
        // drifted from what the allocation did.
        if (!allocator.contains(payload) || blockBytes % alignof(slot_t) != 0) {
            issues.push_back(makeIssue(
                "A recorded block is outside the region or is not slot-aligned",
                {},
                {},
                {},
                std::string(regionName),
                reinterpret_cast<uintptr_t>(payload)));
            return;
        }
    });
}

void GenerationalAllocatorWithGC::validateAllocatedHeaders(
    std::vector<HeapVerificationIssue> &issues, const LargeObjectAllocator &allocator) const {
    allocator.iterateObjects([&](rtdata::Object *object) {
        if (object->kind() == camel::core::rtdata::ValueKind::Unknown) {
            issues.push_back(makeIssue(
                "Large object states no kind during large-object scan",
                {},
                {},
                {},
                "auto.large",
                reinterpret_cast<uintptr_t>(object)));
            return;
        }
        if (sizeForFree(object->kind(), object) % alignof(slot_t) != 0) {
            issues.push_back(makeIssue(
                "The size a large object kind states is not slot-aligned",
                {},
                {},
                {},
                "auto.large",
                reinterpret_cast<uintptr_t>(object)));
        }
    });
}

std::vector<GenerationalAllocatorWithGC::HeapVerificationIssue>
GenerationalAllocatorWithGC::verifyHeapUnlocked() {
    std::vector<HeapVerificationIssue> issues;
    // From the first verification on, layouts are recorded: the walk reaches every object
    // once, and what it found is what a later check compares against.
    recordLayouts_ = true;

    if (!elderGenSpace_.validate()) {
        issues.push_back(
            makeIssue("Elder-generation free-list structure is invalid", {}, {}, {}, "auto.elder"));
    }

    validateAllocatedHeaders(issues, elderGenSpace_, "auto.elder");
    validateAllocatedHeaders(issues, largeObjSpace_);

    struct PendingTrace {
        rtdata::Object *object = nullptr;
        const type::Type *type = nullptr;
        std::string path;
    };

    std::vector<PendingTrace> stack;
    std::unordered_set<rtdata::Object *> visited;
    uint64_t tracedRootRefs = 0;

    auto enqueueIfTraceable =
        [&](rtdata::Object *object, const type::Type *objectType, std::string path) {
            if (!object || !visited.insert(object).second) {
                return;
            }
            stack.push_back(PendingTrace{object, objectType, std::move(path)});
        };

    auto validateRef = [&](rtdata::Object *ref,
                           const type::Type *refType,
                           const rtdata::RefTraceInfo &info,
                           std::string path) -> rtdata::Object * {
        ++tracedRootRefs;
        if (!ref) {
            return nullptr;
        }

        const size_t issuesBefore = issues.size();
        if (!knownObjectPointer(ref, issues, path)) {
            issues.push_back(makeIssue(
                "GC-traced slot points outside managed object regions",
                std::move(path),
                info.describe(),
                refType ? refType->toString() : std::string{"<unknown>"},
                {},
                0,
                reinterpret_cast<uintptr_t>(ref)));
            return ref;
        }
        if (issues.size() != issuesBefore) {
            // The reference is broken (a stale address, a bad header): say where it was found
            // and do not walk into what it points at.
            issues.back().owner    = info.describe();
            issues.back().slotType = refType ? refType->toString() : std::string{"<unknown>"};
            return ref;
        }

        enqueueIfTraceable(ref, refType, std::move(path));
        return ref;
    };

    for (const ObjectRootSetEntry &entry : objectRootSets_) {
        if (entry.set == nullptr) {
            continue;
        }
        for (size_t i = 0; i < entry.set->size(); ++i) {
            rtdata::Object *root = (*entry.set)[i];
            if (!root) {
                continue;
            }
            std::string path = std::format("{}[{}]", entry.name, i);
            if (!knownObjectPointer(root, issues, path)) {
                issues.push_back(makeIssue(
                    "Root object points outside managed object regions",
                    path,
                    {},
                    {},
                    {},
                    0,
                    reinterpret_cast<uintptr_t>(root)));
                continue;
            }
            enqueueIfTraceable(root, nullptr, std::move(path));
        }
    }

    forEachRootSourceUnlocked(
        [&](std::string_view name, const std::function<void(const RefRelocator &)> &trace) {
            trace(
                [&](rtdata::Object *ref,
                    const type::Type *refType,
                    const rtdata::RefTraceInfo &info) -> rtdata::Object * {
                    std::string path(name);
                    std::string edge = info.describe();
                    if (!edge.empty()) {
                        path += " -> ";
                        path += edge;
                    }
                    return validateRef(ref, refType, info, std::move(path));
                });
        });

    while (!stack.empty()) {
        PendingTrace current = std::move(stack.back());
        stack.pop_back();
        if (!current.object) {
            continue;
        }
        recordObjectTypeUnlocked(current.object, current.type);
        current.object->updateRefs(
            [&](rtdata::Object *ref,
                const type::Type *refType,
                const rtdata::RefTraceInfo &info) -> rtdata::Object * {
                std::string path = current.path;
                std::string edge = info.describe();
                if (!edge.empty()) {
                    path += " -> ";
                    path += edge;
                }
                return validateRef(ref, refType, info, std::move(path));
            },
            current.type);
    }

    stats_.lastTracedRootReferenceCount = tracedRootRefs;
    return issues;
}

} // namespace camel::core::mm
