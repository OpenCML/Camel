// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/node_attrs.h"
#include "camel/core/oper_id.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata.h"
#include "camel/core/type/base.h"
#include "camel/core/type/resolver.h"

#include <functional>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace camel::core::context {
class Context;
}
class Operator;
class OperatorIndex;
class OperatorGroup;

using data_idx_t = int32_t;
using data_arr_t = std::span<const data_idx_t>;

namespace type    = camel::core::type;
namespace rtdata  = camel::core::rtdata;
namespace context = camel::core::context;

class ArgsView {
  public:
    virtual ~ArgsView()                              = default;
    virtual size_t size() const                      = 0;
    virtual slot_t slot(size_t index) const          = 0;
    virtual void setSlot(size_t index, slot_t value) = 0;
    virtual type::TypeCode code(size_t index) const  = 0;
    virtual type::Type *type(size_t index) const     = 0;

    /// Static output layout of this monomorphic call, not a runtime type-valued argument.
    type::Type *resultType() const { return resultType_; }
    void setResultType(type::Type *result) { resultType_ = result; }

    /// The attributes of the node this call runs (camel/core/node_attrs.h): what a pass recorded
    /// about the node, e.g. which implementation runs it. 0 when the caller has none. The core
    /// knows no key: the scheduler hands the set over and the operator's own module reads it.
    camel::core::attr::AttrSetId attrs() const { return attrs_; }
    void setAttrs(camel::core::attr::AttrSetId attrs) { attrs_ = attrs; }

    /// The operator this call runs, by the identity the node names it with (the id of the entry its
    /// URI resolves to, `camel/core/operator_table.h`): `kNoOper` when the caller has none. The
    /// attributes say what a pass decided about the node; this says *which node it is*. One
    /// implementation can be registered for many operators -- a block's executor has one kernel
    /// under every block's URI, a bridge has one per protocol -- and an operator that reads this
    /// knows which of them it was called as without a pass having recorded it in the node.
    camel::core::OperId oper() const { return oper_; }
    void setOper(camel::core::OperId oper) { oper_ = oper; }

    // A native operator asking for an array normally consumes its elements on the host.
    // Metadata, block forwarding and reloading a checked argument after a safepoint use
    // arrayValue() instead. Scalar arguments never inspect a device.
    Array *arrayValue(size_t index) const { return rtdata::fromSlot<Array *>(slot(index)); }
    template <typename T> T get(size_t index) const {
        if constexpr (std::is_same_v<T, Array *> || std::is_same_v<T, const Array *>)
            return hostArray(index);
        else
            return rtdata::fromSlot<T>(slot(index));
    }
    Array *hostArray(size_t index) const {
        auto *array = arrayValue(index);
        if (array)
            array->requireHostElements(oper_);
        return array;
    }
    template <typename T> void set(size_t index, T value) { setSlot(index, rtdata::toSlot(value)); }

  private:
    type::Type *resultType_             = nullptr;
    camel::core::attr::AttrSetId attrs_ = camel::core::attr::kNoAttrs;
    camel::core::OperId oper_           = camel::core::kNoOper;
};

/// The operator a call runs, handed to both of its views: a call has two views of one node -- its
/// `with` parameters and its ordinary ones -- and an operator that asks which node it is running as
/// must get one answer from either. One function rather than a line per back end, so that no back
/// end can hand the two views different identities.
inline void setCallOperator(ArgsView &with, ArgsView &norm, camel::core::OperId oper) {
    with.setOper(oper);
    norm.setOper(oper);
}

using operator_t = slot_t (*)(ArgsView &with, ArgsView &norm, context::Context &ctx);

using oper_idx_ptr_t     = std::shared_ptr<OperatorIndex>;
using oper_idx_vec_t     = std::vector<oper_idx_ptr_t>;
using oper_idx_vec_ptr_t = std::shared_ptr<oper_idx_vec_t>;

class OperatorIndex {
  private:
    std::string name_;
    type::FunctionType *type_;
    std::string uri_;
    camel::core::OperId oper_;

  public:
    OperatorIndex(
        const std::string &name, type::FunctionType *type, const std::string &uri,
        camel::core::OperId oper)
        : name_(name), type_(std::move(type)), uri_(uri), oper_(oper) {}

    const std::string &name() const { return name_; }
    const std::string &uri() const { return uri_; }

    /// The operator's identity in the operator table: the id of the entry `uri` names, recorded
    /// when the rule that resolved to this declaration was registered (`OperatorGroup`). It is
    /// not a lookup: a reader of a declaration compares this, and the URI text is left to the
    /// places that show a program what it wrote.
    camel::core::OperId oper() const { return oper_; }

    type::FunctionType *funcType() const { return type_; }
};

using oper_group_ptr_t = std::shared_ptr<OperatorGroup>;

class OperatorGroup {
  private:
    std::string name_;
    std::vector<std::pair<std::string, type::resolver_ptr_t>> resolvers_;
    /// The id the operator table gave each rule's URI, published with the rules: `resolvers_[i]`
    /// names `opers_[i]`. Built by `publishResolvers` from that one list every time it is
    /// published, so the two cannot say different things, and `resolve` hands the id on without
    /// asking the table anything.
    std::vector<camel::core::OperId> opers_;
    /// For each rule, whether it was read back from a record's facts (`addCachedRule`): its
    /// signature and its agreement with the operator were checked when the record was written,
    /// so the registration checks the group runs when a declared rule joins leave it alone and
    /// ask nothing of it. Shorter than `resolvers_` until a rule is read back this way: every
    /// rule the group was built with is a declared one.
    std::vector<bool> cached_;
    /// The context whose module holds this group. A group's rules are the type rules of the
    /// declarations of that context -- a rule's signature names the types the context wrote -- so
    /// they are registered there and nowhere else (`Context::registerResolver`). Null for a group
    /// no context holds yet: a merged view made on the way to one. That group answers from the
    /// table alone, and its rules become findable by the context that attaches it.
    std::shared_ptr<context::Context> owner_;

  public:
    OperatorGroup(
        const std::string &name,
        const std::vector<std::pair<std::string, type::resolver_ptr_t>> &resolvers)
        : name_(name), resolvers_(resolvers), cached_(resolvers.size(), false) {
        rejectOverlappingRules();
        publishResolvers();
    }
    OperatorGroup(
        const std::string &name,
        const std::vector<std::pair<std::string, type::resolver_ptr_t>> &&resolvers,
        bool registration = true)
        : name_(name), resolvers_(std::move(resolvers)), cached_(resolvers_.size(), false) {
        if (registration) {
            rejectOverlappingRules();
        }
        publishResolvers();
    }

    static oper_group_ptr_t create(
        const std::string &name,
        const std::vector<std::pair<std::string, type::resolver_ptr_t>> &resolvers) {
        return std::make_shared<OperatorGroup>(name, resolvers);
    }
    static oper_group_ptr_t create(
        const std::string &name,
        const std::vector<std::pair<std::string, type::resolver_ptr_t>> &&resolvers) {
        return std::make_shared<OperatorGroup>(name, std::move(resolvers));
    }
    /// The group a program sees for a name that several modules export: the rules of all of
    /// them. Whether two of them accept the same arguments is the program's business (an
    /// ambiguity at the call), not a registration error, so nothing is rejected here.
    static oper_group_ptr_t merged(
        const std::string &name,
        std::vector<std::pair<std::string, type::resolver_ptr_t>> &&resolvers) {
        return std::make_shared<OperatorGroup>(name, std::move(resolvers), false);
    }

    const std::string &name() const { return name_; }

    const auto &resolvers() const { return resolvers_; }

    /// The id the table gave the rule at `index`, an index of `resolvers()`. `kNoOper` for a rule
    /// that names no operator: an empty URI is never interned, and such a rule resolves nothing.
    camel::core::OperId operAt(size_t index) const { return opers_[index]; }

    /// Hands the group to the context whose module holds it: from here its rules are what that
    /// context answers for their operators, and they go out of the world with it.
    void attachTo(const std::shared_ptr<context::Context> &context) {
        owner_ = context;
        registerResolvers();
    }
    /// The context that holds the group, or null when no module holds it yet.
    const std::shared_ptr<context::Context> &owner() const { return owner_; }

    /// Adds a rule to a group that is already shared: the prelude's declaration of a built-in
    /// operator is the rule, and the modules that hold the group see it at once.
    void addRule(const std::string &uri, type::resolver_ptr_t resolver) {
        resolvers_.emplace_back(uri, std::move(resolver));
        cached_.push_back(false);
        rejectOverlappingRules();
        publishResolvers();
    }

    /// Adds a rule another process checked when it wrote the declaration this one is read back
    /// from: the operator it names and the rules beside it were compared then, so neither the
    /// overlap check nor the agreement with the operator's statement is redone here, and the
    /// rule's signature is not asked for. A signature decoded on first request stays undecoded
    /// until a call needs it.
    void addCachedRule(const std::string &uri, type::resolver_ptr_t resolver) {
        resolvers_.emplace_back(uri, std::move(resolver));
        cached_.push_back(true);
        publishCachedResolvers();
    }

    std::optional<oper_idx_ptr_t>
    resolve(const type::type_vec_t &with, const type::type_vec_t &norm) const {
        for (size_t i = 0; i < resolvers_.size(); ++i) {
            auto optType = resolvers_[i].second->resolve(with, norm);
            if (optType) {
                return std::make_shared<OperatorIndex>(
                    name_,
                    std::move(*optType),
                    resolvers_[i].first,
                    opers_[i]);
            }
        }
        return std::nullopt;
    }

    /// Like resolve(), also passing the compile-time values of constant norm arguments.
    std::optional<oper_idx_ptr_t> resolve(
        const type::type_vec_t &with, const type::type_vec_t &norm,
        type::static_args_t normStatics) const {
        for (size_t i = 0; i < resolvers_.size(); ++i) {
            auto optType = resolvers_[i].second->resolveWith(with, norm, normStatics);
            if (optType) {
                return std::make_shared<OperatorIndex>(
                    name_,
                    std::move(*optType),
                    resolvers_[i].first,
                    opers_[i]);
            }
        }
        return std::nullopt;
    }

    /// A typed call: the type context is consumed by the resolver before a node is made.
    std::optional<oper_idx_ptr_t> resolveForCall(
        const type::type_vec_t &types, type::Type *expectedResult, const type::type_vec_t &with,
        const type::type_vec_t &norm, type::static_args_t normStatics) const {
        for (size_t i = 0; i < resolvers_.size(); ++i) {
            auto result =
                resolvers_[i]
                    .second->resolveForCall(types, expectedResult, with, norm, normStatics);
            if (result) {
                return std::make_shared<OperatorIndex>(
                    name_,
                    *result,
                    resolvers_[i].first,
                    opers_[i]);
            }
        }
        return std::nullopt;
    }

  private:
    /// Two rules of one group that accept exactly the same arguments cannot both be meant:
    /// the first would silently win. A registration error, found when the module loads
    /// (design principles log 2.17). Only rules that declare a fixed signature can be compared.
    void rejectOverlappingRules() const {
        for (size_t i = 0; i < resolvers_.size(); ++i) {
            // A rule read back from a record's facts was compared when the record was written:
            // asking its signature here would decode it for a check it is not owed.
            if (i < cached_.size() && cached_[i]) {
                continue;
            }
            const type::FunctionType *a =
                resolvers_[i].second ? resolvers_[i].second->fixedSignature() : nullptr;
            for (size_t j = i + 1; a != nullptr && j < resolvers_.size(); ++j) {
                if (j < cached_.size() && cached_[j]) {
                    continue;
                }
                const type::FunctionType *b =
                    resolvers_[j].second ? resolvers_[j].second->fixedSignature() : nullptr;
                if (b == nullptr || a->withTypesCount() != b->withTypesCount() ||
                    a->normTypesCount() != b->normTypesCount()) {
                    continue;
                }
                bool same = true;
                for (size_t k = 0; same && k < a->withTypesCount(); ++k) {
                    same = a->withTypeAt(k)->equals(b->withTypeAt(k));
                }
                for (size_t k = 0; same && k < a->normTypesCount(); ++k) {
                    same = a->normTypeAt(k)->equals(b->normTypeAt(k));
                }
                if (same) {
                    throw std::logic_error(
                        "operator group '" + name_ + "': the rules " + resolvers_[i].first +
                        " and " + resolvers_[j].first + " both accept " + a->toString());
                }
            }
        }
    }

    /// Records the id the table gave each rule's URI -- the one moment a rule's identity is
    /// resolved, which is why `resolve` never looks one up -- and tells the table which overloads
    /// this group has, so that the types it was registered for can be listed
    /// (OperatorTable::registeredTypes). The rules themselves are not kept by the table: they are
    /// registered with the context that holds the group (registerResolvers). Defined in
    /// operator_table.cpp, where the table is: a group constructed here must not need the table's
    /// definition to compile.
    void publishResolvers();

    /// The same publication for a rule read back from a recorded declaration: the rule's URI is
    /// interned and the group publishes its rules, without asking the table to compare the rule
    /// with the operator's statement (addCachedRule).
    void publishCachedResolvers();

    /// Registers the group's rules with the context that holds it. Every rule is one of that
    /// context's: its signature names the types the context's declarations wrote.
    void registerResolvers();
};
