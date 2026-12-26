// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/mm/block.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/slot.h"
#include "camel/core/type/base.h"

#include <vector>

// A value another task may read while this one holds it: the parallel scheduler hands slots to
// EACH blocks, to callee activations and to forked chains without retaining them. The counts stay
// at one while two tasks hold the same value, so both tasks answer "alone" and both write in
// place. Marking the value and every block it reaches moves the counts to their shared state and
// makes every later change atomic; it is done once, before the second task can see the value.
namespace camel::prl::handed_over {

/// Marks what a value handed to another task holds: the value's own count goes shared (design:
/// value representation, section 2.3, `Object::markSharedCount`) and every block the value reaches
/// keeps the bit `Block::unique` and `Block::appendOnlyShared` read. The walk stops at a value
/// already shared and at one that is not counted at all (a static value, an object of the graph or
/// of a type), so a value handed over twice is marked once and data that points at itself cannot
/// run the walk away.
inline void markHandedOverTree(
    camel::core::rtdata::Object *object, const camel::core::type::Type *type,
    std::vector<camel::core::rtdata::Object *> &seen) {
    if (object == nullptr) {
        return;
    }
    if (object->countIsZero()) {
        // A static value is not counted, but a static container can hold a counted value the other
        // task writes: the container is not shared, so its counted children must be reached and
        // marked individually. `seen` stops a static value that points at itself.
        for (camel::core::rtdata::Object *visited : seen) {
            if (visited == object) {
                return;
            }
        }
        seen.push_back(object);
        object->visitRefs(
            [&seen](
                camel::core::rtdata::Object *child,
                const camel::core::type::Type *childType,
                const camel::core::rtdata::RefTraceInfo &) {
                markHandedOverTree(child, childType, seen);
            },
            type);
        return;
    }
    if (object->countIsShared()) {
        return;
    }
    camel::core::rtdata::markSharedTree(object, type);
    // `markSharedTree` stops at a static child and does not look inside it; walk once more so a
    // counted value under a static container is marked as well.
    object->visitRefs(
        [&seen](
            camel::core::rtdata::Object *child,
            const camel::core::type::Type *childType,
            const camel::core::rtdata::RefTraceInfo &) {
            markHandedOverTree(child, childType, seen);
        },
        type);
}

inline camel::core::rtdata::Object *markHandedOver(
    camel::core::rtdata::Object *object, const camel::core::type::Type *type,
    const camel::core::rtdata::RefTraceInfo & /*info*/) {
    if (object == nullptr) {
        return object;
    }
    std::vector<camel::core::rtdata::Object *> seen;
    markHandedOverTree(object, type, seen);
    return object;
}

/// The walk for one handed-over slot. A slot of a type that is not traced holds a number: read as
/// a pointer it is not a value to mark. Index 0 is the null slot, which `Frame::typeAt` refuses.
inline void markSlotHandedOver(slot_t value, const camel::core::type::Type *type) {
    if (type == nullptr || !type->isGCTraced() || value == NullSlot) {
        return;
    }
    markHandedOver(camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value), type, {});
}

} // namespace camel::prl::handed_over