// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "rule.h"

#include "camel/core/mm.h"
#include "camel/core/type/intern.h"
#include "camel/utils/assert.h"

#include <mutex>
#include <ostream>
#include <span>

#include <atomic>

namespace camel::rewritemod {

using namespace camel::core::type;

RuleType *RuleType::get() {
    // One object for the one `Rule` code, from the type table (see intern.h).
    static RuleType *instance = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        const TypeCode code = registerOtherType("rewrite::Rule", TypeFlag::GC_Traced);
        instance            = static_cast<RuleType *>(TypeTable::instance().internOther(
            code, std::span<const uintptr_t>(), [&]() -> Type * {
                void *mem = mm::permSpace().alloc(sizeof(RuleType), alignof(RuleType));
                ASSERT(mem != nullptr, "Failed to allocate RuleType from permSpace");
                return new (mem) RuleType(code);
            }));
    });
    return instance;
}

bool RuleType::is(const Type *type) { return type != nullptr && type->code() == get()->code(); }

Type *RuleType::clone(bool) const { return get(); }

bool RuleType::equals(Type *other) const { return is(other); }

CastSafety RuleType::castSafetyFrom(Type *source) const {
    return is(source) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool RuleType::assignableFrom(Type *source) const { return is(source); }

OtherType *RuleType::cloneWithParams(std::span<Type *const>) const { return get(); }

RuleObject *RuleObject::create(
    camel::core::SymId name, bool twoWay, camel::core::sem::PermissionMask needs,
    uint64_t constParams, ::Function *lhs, ::Function *rhs, ::Function *when,
    mm::IAllocator &allocator, uint64_t ruleId, std::vector<data::data_ptr_t> withValues,
    bool action, std::vector<RuleCapture> captures) {
    void *mem = allocator.alloc(sizeof(RuleObject), alignof(RuleObject));
    if (mem == nullptr) {
        throw std::bad_alloc();
    }
    return new (mem) RuleObject(
        name,
        twoWay,
        needs,
        constParams,
        lhs,
        rhs,
        when,
        ruleId,
        std::move(withValues),
        action,
        std::move(captures));
}

bool RuleObject::equals(const rtdata::Object *other, const Type *, bool) const {
    if (this == other) {
        return true;
    }
    if (!rtdata::isOfSameCls(this, other)) {
        return false;
    }
    const auto *that = static_cast<const RuleObject *>(other);
    if (name_ != that->name_ || twoWay_ != that->twoWay_ || needs_ != that->needs_ ||
        constParams_ != that->constParams_ || lhs_ != that->lhs_ || rhs_ != that->rhs_ ||
        when_ != that->when_ || action_ != that->action_ || ruleId_ != that->ruleId_ ||
        withValues_.size() != that->withValues_.size()) {
        return false;
    }
    // The values a rule was bound to are part of what it is: two rules of one declaration bound to
    // different values are two rules, since the instance key holds the values (design principles
    // 7.5).
    for (size_t i = 0; i < withValues_.size(); ++i) {
        const data::data_ptr_t &mine  = withValues_[i];
        const data::data_ptr_t &other = that->withValues_[i];
        if (mine == nullptr || other == nullptr) {
            if (mine != other) {
                return false;
            }
            continue;
        }
        if (!mine->equals(other)) {
            return false;
        }
    }
    return true;
}

uint32_t RuleObject::nextSerial() {
    static std::atomic<uint32_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

rtdata::Object *RuleObject::clone(mm::IAllocator &allocator, const Type *, bool) const {
    auto *copy = create(
        name_,
        twoWay_,
        needs_,
        constParams_,
        lhs_,
        rhs_,
        when_,
        allocator,
        ruleId_,
        withValues_,
        action_,
        captures_);
    // The copy stands for the same declaration, so what was compiled for the value it copies is
    // what holds for it too.
    copy->serial_ = serial_;
    return copy;
}

void RuleObject::print(std::ostream &os, const Type *) const {
    os << "rule " << name() << (twoWay_ ? " (<=>)" : "");
}

void RuleObject::updateRefs(const rtdata::Object::RefRelocator &relocate, const Type *type) {
    const auto trace = [&](::Function *&field, const char *slot) {
        if (field == nullptr) {
            return;
        }
        auto *object = static_cast<rtdata::Object *>(field);
        object = relocate(
            object,
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Rule",
                .slotName  = slot,
            });
        field = static_cast<::Function *>(object);
    };
    trace(lhs_, "lhs");
    trace(rhs_, "rhs");
    trace(when_, "when");
    // The top-level values the templates read: the rule holds them the way it holds its sides, so
    // the collector moves each one and the instance's condition closure reads it at its new place.
    for (size_t i = 0; i < captures_.size(); ++i) {
        RuleCapture &capture = captures_[i];
        if (capture.type == nullptr || !type::isGCTraced(capture.type->code())) {
            continue;
        }
        auto *object = rtdata::fromSlot<rtdata::Object *>(capture.value);
        if (object == nullptr) {
            continue;
        }
        rtdata::Object *moved = relocate(
            object,
            capture.type,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = capture.type,
                .ownerKind = "Rule",
                .slotName  = capture.name.c_str(),
                .slotIndex = i,
            });
        if (moved != object) {
            capture.value = rtdata::toSlot(moved);
        }
    }
}

void RuleObject::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    // The references the constructor took of the sides and the condition. `dropCountedReference`
    // hands a value that reaches zero to the queue, so a release that runs inside another value's
    // release frees in the same worklist as everything else; the sweep calls this once for a dead
    // rule and the flag in `Object::dropReferences` keeps the two paths from dropping twice.
    if (lhs_ != nullptr) {
        rtdata::dropCountedReference(lhs_, queue);
    }
    if (rhs_ != nullptr) {
        rtdata::dropCountedReference(rhs_, queue);
    }
    if (when_ != nullptr) {
        rtdata::dropCountedReference(when_, queue);
    }
    for (const RuleCapture &capture : captures_) {
        if (capture.type == nullptr || !type::isGCTraced(capture.type->code())) {
            continue;
        }
        if (auto *object = rtdata::fromSlot<rtdata::Object *>(capture.value)) {
            rtdata::dropCountedReference(object, queue);
        }
    }
}

} // namespace camel::rewritemod

