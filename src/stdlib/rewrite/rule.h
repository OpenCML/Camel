// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type of a rule and the object behind it (rewrite design 2.1, graph store 5.2).
 *
 * A rule declaration is two functions of the same parameters and a call that makes the rule from
 * them: the left function is the pattern, the right one what the matched value becomes. The
 * rule value is what the engines of this module take (a list of them is an ordinary array). It
 * holds the two function values and the condition, so it keeps the programs they belong to alive;
 * it is a counted holder of each of them and gives the references back when it ends.
 *
 * A rule whose head declares type parameters or `with` parameters is the exception: it has no
 * function values to hold, and keeps the id of the templates it was registered under instead
 *. Its sides and its condition are made
 * where it matches, one instance per type tuple and set of `with` values, and the `with` values it
 * was bound to are what it carries beside the id.
 */

#pragma once

#include "camel/core/data/base.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/symbol.h"
#include "camel/core/type/other.h"

#include <cstdint>
#include <string>
#include <vector>

namespace camel::rewritemod {

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;
namespace data   = camel::core::data;

class RuleType final : public type::OtherType {
  public:
    static RuleType *get();
    static bool is(const type::Type *type);

    std::string toString() const override { return "Rule"; }
    std::string mangle() const override { return "rewrite.Rule"; }
    type::Type *clone(bool deep = false) const override;
    bool equals(type::Type *other) const override;
    type::CastSafety castSafetyFrom(type::Type *source) const override;
    bool assignableFrom(type::Type *source) const override;
    type::OtherType *cloneWithParams(std::span<type::Type *const> params) const override;

  private:
    explicit RuleType(type::TypeCode code) : OtherType(code) {}
};

/// One top-level value a rule's declaration reads in a template body: the value the rule value
/// carries, under the declaration identity (the module it is declared in and the name it is
/// declared with) that a condition of an instance made from the declaration names it by. A rule
/// value holds the capture the way it holds its sides and its condition, so the value stays alive
/// for as long as the rule does.
struct RuleCapture {
    std::string module;
    std::string name;
    slot_t value           = 0;
    const type::Type *type = nullptr;
};

class RuleObject final : public rtdata::Object {
  public:
    RuleObject(const RuleObject &)            = delete;
    RuleObject &operator=(const RuleObject &) = delete;

    /// `when` may be null (a rule without a condition). `ruleId` is 0 for an ordinary rule, whose
    /// two sides are `lhs` and `rhs`, and the id its templates were registered under for a rule
    /// that is instantiated, which holds neither side and no condition. `withValues` are the values
    /// its `with` parameters were bound to, in the order the declaration writes them; empty for a
    /// rule that declares none. `captures` are the top-level values its templates read, one per
    /// value the declaration captures: what an instance's condition closure is filled from.
    static RuleObject *create(
        camel::core::SymId name, bool twoWay, camel::core::sem::PermissionMask needs,
        uint64_t constParams, ::Function *lhs, ::Function *rhs, ::Function *when,
        mm::IAllocator &allocator, uint64_t ruleId = 0,
        std::vector<data::data_ptr_t> withValues = {}, bool action = false,
        std::vector<RuleCapture> captures = {});

    std::string_view name() const { return camel::core::symbolText(name_); }
    /// The top-level values the rule's declaration reads in its templates, in the order they were
    /// taken. A rule whose templates read none has none.
    const std::vector<RuleCapture> &captures() const { return captures_; }
    /// The capture of the top-level value a declaration names (`module`, `name`), or null when the
    /// rule value holds none: a condition of an instance that reads the value would then have
    /// nothing to fill its closure slot from.
    const RuleCapture *captureOf(std::string_view module, std::string_view name) const {
        for (const RuleCapture &capture : captures_) {
            if (capture.module == module && capture.name == name) {
                return &capture;
            }
        }
        return nullptr;
    }
    /// The templates of a rule that is instantiated, or 0: see the class comment. A rule value that
    /// keeps an id has no `lhs`, `rhs` or `when` of its own.
    uint64_t ruleId() const { return ruleId_; }
    /// The values the rule's `with` parameters were bound to, in the order the declaration writes
    /// them. Empty for a rule that declares none.
    const std::vector<data::data_ptr_t> &withValues() const { return withValues_; }
    /// The number a rule value is made with, unique in the process and kept across collections: a
    /// value moves, so a table that keeps what was compiled for it is keyed by this number and not
    /// by the address (which a collector reuses). A copy of a value keeps the number of the value
    /// it was copied from: what is compiled is a fact about the declaration, not about the copy.
    uint32_t serial() const { return serial_; }
    /// `<=>`: both sides are the same value.
    bool twoWay() const { return twoWay_; }
    /// The numeric permissions the rule needs (camel/core/operator_semantics.h).
    camel::core::sem::PermissionMask needs() const { return needs_; }
    /// Bit i: parameter i is `const`.
    uint64_t constParams() const { return constParams_; }
    ::Function *lhs() const { return lhs_; }
    ::Function *rhs() const { return rhs_; }
    ::Function *when() const { return when_; }
    /// The right side is an action block (`=> edit { … }`): `rhs` is the block the engine runs
    /// over the draft, which answers the matched value's new writing, not a pattern it builds.
    bool action() const { return action_; }

    bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override;
    rtdata::Object *
    clone(mm::IAllocator &allocator, const type::Type *type, bool deep = false) const override;
    void print(std::ostream &os, const type::Type *type) const override;

    void updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    /// Gives back the references the rule took of its two sides and its condition when it was
    /// made (see the constructor): called by the release that reaches zero and by the sweep of a
    /// dead rule, once. Without it a rule made from run-time closures left the function values it
    /// names with a count no one held in count mode, so the first call of the rule read a value
    /// the counter had already freed.
    void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    RuleObject(
        camel::core::SymId name, bool twoWay, camel::core::sem::PermissionMask needs,
        uint64_t constParams, ::Function *lhs, ::Function *rhs, ::Function *when,
        uint64_t ruleId = 0, std::vector<data::data_ptr_t> withValues = {}, bool action = false,
        std::vector<RuleCapture> captures = {})
        : Object(camel::core::rtdata::ValueKind::Rule, static_cast<uint32_t>(sizeof(RuleObject))),
          name_(name), twoWay_(twoWay), needs_(needs), constParams_(constParams), lhs_(lhs),
          rhs_(rhs), when_(when), ruleId_(ruleId), withValues_(std::move(withValues)),
          action_(action), captures_(std::move(captures)), serial_(nextSerial()) {
        for (const RuleCapture &capture : captures_) {
            if (capture.type == nullptr || !type::isGCTraced(capture.type->code())) {
                continue;
            }
            if (auto *object = rtdata::fromSlot<rtdata::Object *>(capture.value)) {
                object->retainCount();
            }
        }
        // A rule is a holder of the function values it names. The engine reads them long after
        // the call that made the rule returned, and a call's rows give an argument's reference
        // back at the return: without the rule's own reference a closure made for the rule (a
        // side or a condition that captures a value, built by a BIND at run time) reached zero
        // and was freed while the rule still pointed at it. A static function value has no count
        // and this is a no-op on it.
        if (lhs_ != nullptr) {
            lhs_->retainCount();
        }
        if (rhs_ != nullptr) {
            rhs_->retainCount();
        }
        if (when_ != nullptr) {
            when_->retainCount();
        }
    }

    static uint32_t nextSerial();

    camel::core::SymId name_;
    bool twoWay_;
    camel::core::sem::PermissionMask needs_;
    uint64_t constParams_;
    ::Function *lhs_;
    ::Function *rhs_;
    ::Function *when_;
    /// See ruleId(): 0 for an ordinary rule.
    uint64_t ruleId_ = 0;
    /// See withValues(): the values the rule was bound to, which are the instance key's value half.
    std::vector<data::data_ptr_t> withValues_;
    /// See action(): the right side is an action block the engine runs over the draft.
    bool action_ = false;
    /// See captures(): the top-level values the rule's templates read, carried by the rule value.
    std::vector<RuleCapture> captures_;
    /// See serial().
    uint32_t serial_ = 0;
};

} // namespace camel::rewritemod

