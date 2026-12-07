// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The lock set of an Atomic region, stored as the region's ports and parameter type (see the
// header).

#include "camel/runtime/atomic_region.h"

#include "camel/core/type/composite/func.h"

namespace camel::runtime {

namespace {

using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::Type;
using camel::core::type::TypeCode;

std::vector<AtomicLock>
readLocks(const GCRegion &region, std::span<const gc_node_ref_t> ports, auto alive) {
    std::vector<AtomicLock> locks;
    const FunctionType *params = region.params;
    if (params == nullptr || params->normTypesCount() != ports.size()) {
        return locks;
    }
    for (size_t i = 0; i < ports.size(); ++i) {
        AtomicLock lock;
        lock.name    = std::string(params->argNameAt(i));
        lock.ambient = params->normTypeAt(i)->code() == TypeCode::Void;
        lock.value   = ports[i];
        lock.type    = params->normTypeAt(i);
        if (!lock.ambient && !alive(lock.value)) {
            continue; // a rewrite removed the value: nothing is left to lock
        }
        locks.push_back(std::move(lock));
    }
    return locks;
}

} // namespace

std::vector<AtomicLock> atomicLocksOf(const GCGraph &graph, uint32_t region) {
    const GCRegion *record = graph.region(region);
    if (record == nullptr || record->kind != GCRegionKind::Atomic) {
        return {};
    }
    return readLocks(*record, graph.regionPorts(region), [&](gc_node_ref_t ref) {
        return ref != kInvalidNodeRef && graph.containsNodeRef(ref);
    });
}

std::vector<AtomicLock> atomicLocksOf(const GraphDraft &draft, uint32_t region) {
    const GCRegion &record = draft.region(region);
    if (record.kind != GCRegionKind::Atomic) {
        return {};
    }
    return readLocks(record, draft.regionPortsOf(region), [&](gc_node_ref_t ref) {
        return ref != kInvalidNodeRef && draft.alive(ref);
    });
}

void setAtomicLocks(GraphDraft &draft, uint32_t region, std::span<const AtomicLock> locks) {
    FunctionTypeFactory params;
    std::vector<gc_node_ref_t> ports;
    ports.reserve(locks.size());
    for (const AtomicLock &lock : locks) {
        params.addNormArg(lock.name, lock.ambient ? Type::Void() : lock.type, false);
        ports.push_back(lock.ambient ? kInvalidNodeRef : lock.value);
    }
    params.setExitType(Type::Void());
    draft.setRegionPorts(region, ports);
    draft.setRegionParams(region, params.build());
}

uint32_t atomicRegionAround(const GCGraph &graph, uint32_t region) {
    for (uint32_t steps = 0; region != 0 && steps <= graph.regionCount(); ++steps) {
        const GCRegion *record = graph.region(region);
        if (record == nullptr) {
            break;
        }
        if (record->kind == GCRegionKind::Atomic) {
            return region;
        }
        region = record->parent;
    }
    return 0;
}

std::string atomicLocksText(std::span<const AtomicLock> locks) {
    std::string text = "[";
    for (size_t i = 0; i < locks.size(); ++i) {
        text += (i == 0 ? "" : ", ") + locks[i].name;
    }
    return text + "]";
}

std::optional<AtomicPlacement> atomicRegionOutsideEachBody(const GCGraph &graph) {
    for (uint32_t region = 1; region < graph.regionCount(); ++region) {
        const GCRegion *record = graph.region(region);
        if (record == nullptr || record->kind != GCRegionKind::Atomic) {
            continue;
        }
        // The place a region that only says where code came from (`Block`, `Inline`) does not
        // decide: the first control region around the block does.
        uint32_t around = record->parent;
        bool inEachBody = false;
        for (uint32_t steps = 0; around != 0 && steps <= graph.regionCount(); ++steps) {
            const GCRegion *one = graph.region(around);
            if (one == nullptr) {
                break;
            }
            if (one->kind == GCRegionKind::EachBody) {
                inEachBody = true;
                break;
            }
            if (isControlRegionKind(one->kind)) {
                break;
            }
            around = one->parent;
        }
        if (!inEachBody) {
            return AtomicPlacement{.region = region, .around = record->parent};
        }
    }
    return std::nullopt;
}

} // namespace camel::runtime
