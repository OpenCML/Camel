// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "body_reader.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::typecheck {

/// One function's effect in the clause language of `sem::ResourceSignature`: the ambient resources
/// its body touches, the cells it writes, and the positions of its own function parameters whose
/// effects are the call's (`uses f`). `Generic` means the body states no usable answer: the walk
/// met a call or a value it cannot name, so a caller reads nothing from this summary and keeps
/// the declaration's written reading.
struct EffectSummary {
    sem::ResourceSignature resources;
    bool writes   = false;
    bool complete = false;
};

/// The effects of function bodies, one summary per function declaration (a FUNC node), computed
/// once and kept. A body's effect is the union of what it reaches directly and what its callees
/// reach; a call through a function parameter carries the effect of the value the call passes at
/// that position, and a call the body makes through a value carries the summary of the function
/// the value names. The call graph is read from the checker's records, and its least fixed point
/// is taken from the empty set, so a recursion (a self call or a cycle of calls) contributes
/// nothing beyond what the cycle reaches from its other calls.
///
/// How a body is read is the reading `BodyReader` uses for the same questions: operators and
/// native calls through their recorded facts, a parameter's value as the argument's cell, `var`
/// parameters declined, a callee that wrote no clause through the body its record names.
class EffectSummaries {
  public:
    explicit EffectSummaries(
        const gct::Tree *tree, detail::RecordLookup recordLookup = nullptr,
        void *recordContext = nullptr)
        : tree_(tree), recordLookup_(recordLookup), recordContext_(recordContext) {}

    /// The summary of the function `func`; the same answer for a second ask without walking its
    /// body again. A function a call needs that has not been read yet is read on the way and kept
    /// with its own callers.
    const EffectSummary &of(const gct::Node *func) {
        if (const auto found = stable_.find(func); found != stable_.end()) {
            return found->second;
        }
        std::vector<const gct::Node *> order;
        std::unordered_set<const gct::Node *> known;
        std::function<void(const gct::Node *)> discover;
        discover = [&](const gct::Node *callee) {
            if (callee == nullptr || callee->type() != gct::NodeKind::FUNC ||
                stable_.contains(callee) || !known.insert(callee).second) {
                return;
            }
            if (order.size() >= 512) {
                // A tree that keeps naming distinct bodies is not read further: the functions
                // past the bound stay unknown and their callers keep their written reading.
                return;
            }
            order.push_back(callee);
            walkFunction(callee, [&](const gct::Node *next) {
                discover(next);
                return EffectSummary{};
            });
        };
        discover(func);
        std::unordered_map<const gct::Node *, EffectSummary> current;
        for (const gct::Node *one : order) {
            current[one].resources.mode = sem::ResourceSignature::Mode::Concrete;
            current[one].complete       = true;
        }
        bool changed = true;
        for (int round = 0; changed && round < 1024; ++round) {
            changed = false;
            for (const gct::Node *one : order) {
                EffectSummary next = walkFunction(one, [&](const gct::Node *callee) {
                    if (const auto kept = stable_.find(callee); kept != stable_.end()) {
                        return kept->second;
                    }
                    if (const auto made = current.find(callee); made != current.end()) {
                        return made->second;
                    }
                    return EffectSummary{};
                });
                if (!(next.resources == current[one].resources) ||
                    next.writes != current[one].writes || next.complete != current[one].complete) {
                    current[one] = std::move(next);
                    changed      = true;
                }
            }
        }
        for (const gct::Node *one : order) {
            stable_[one] = current[one];
        }
        return stable_[func];
    }

  private:
    using CalleeFn = std::function<EffectSummary(const gct::Node *)>;

    /// Whether a cell an argument names is the body's own, a cell from outside, or one the walk
    /// cannot name.
    enum class Cell : std::uint8_t { Local, Outer, Unknown };

    /// One function body being read: its own signature and the summary gathered so far.
    struct Walk {
        const gct::Node *function                      = nullptr;
        const camel::core::type::FunctionType *ownType = nullptr;
        std::unordered_set<const gct::Node *> declared;
        sem::ResourceSignature total;
        bool writes   = false;
        bool complete = true;
    };

    void collectDeclared(Walk &walk, const gct::Node *node) const {
        if (node == nullptr) {
            return;
        }
        walk.declared.insert(node);
        for (size_t i = 0; i < node->size(); ++i) {
            collectDeclared(walk, node->at(i));
        }
    }

    const gct::Node *callArgument(
        const gct::Node *link, const sem::ResourceSignature::ParamUse &use,
        size_t withCount) const {
        if (link == nullptr || link->empty()) {
            return nullptr;
        }
        if (use.index < withCount) {
            const gct::Node *callee = link->at(0);
            while (callee != nullptr && callee->type() == gct::NodeKind::TAPP) {
                callee = callee->empty() ? nullptr : callee->at(0);
            }
            if (callee == nullptr || callee->type() != gct::NodeKind::WITH) {
                return nullptr;
            }
            const size_t index = static_cast<size_t>(use.index) + 1;
            return index < callee->size() ? callee->at(index) : nullptr;
        }
        const size_t index = 1 + (static_cast<size_t>(use.index) - withCount);
        return index < link->size() ? link->at(index) : nullptr;
    }

    static const gct::Node *initializerOf(const gct::Node *declaration) {
        if (declaration == nullptr || declaration->type() != gct::NodeKind::VARI) {
            return nullptr;
        }
        for (size_t i = 0; i < declaration->size(); ++i) {
            const gct::Node *child = declaration->at(i);
            if (child != nullptr && child->type() != gct::NodeKind::TYPE) {
                return child;
            }
        }
        return nullptr;
    }

    Cell cellOf(const Walk &walk, const gct::Node *arg) const {
        for (int steps = 0; arg != nullptr && steps < 8; ++steps) {
            if (arg->type() == gct::NodeKind::DATA) {
                // A value written at the call has no cell that outlives it.
                return Cell::Local;
            }
            while (arg->type() == gct::NodeKind::CAST && !arg->empty()) {
                arg = arg->at(0);
            }
            if (arg->type() != gct::NodeKind::DREF) {
                return Cell::Unknown;
            }
            const gct::TypedTree::TypedNode *record =
                detail::recordOf(tree_, arg, recordLookup_, recordContext_);
            if (record == nullptr) {
                return Cell::Unknown;
            }
            if (record->binding.kind == gct::TypedTree::Binding::Kind::None) {
                // A name of the module: writing it is a write of state outside the body.
                return Cell::Outer;
            }
            const auto *declared = static_cast<const gct::Node *>(record->binding.declaration);
            if (declared == nullptr) {
                return Cell::Unknown;
            }
            if (declared == walk.function) {
                // An own parameter's cell is the caller's value bound at that position.
                return Cell::Local;
            }
            if (walk.declared.contains(declared)) {
                // A local name it declared: an alias follows the value it was bound to, while a
                // cell it made itself is the body's own.
                if (const gct::Node *source = initializerOf(declared); source != nullptr) {
                    arg = source;
                    continue;
                }
                return Cell::Local;
            }
            return Cell::Outer;
        }
        return Cell::Unknown;
    }

    /// The runtime parameter index of the function's own parameter that `value` names, directly or
    /// through a chain of local aliases, or -1 when it names no own parameter. Only a parameter is
    /// named in a summary: the caller's value at that position is the one the call binds.
    int ownParameterIndex(const Walk &walk, const gct::Node *value) const {
        const camel::core::type::FunctionType *ownType = walk.ownType;
        if (value == nullptr || ownType == nullptr) {
            return -1;
        }
        const gct::Node *name = nullptr;
        for (int steps = 0; value != nullptr && steps < 8; ++steps) {
            while (value->type() == gct::NodeKind::CAST && !value->empty()) {
                value = value->at(0);
            }
            if (value->type() != gct::NodeKind::DREF) {
                return -1;
            }
            const gct::TypedTree::TypedNode *record =
                detail::recordOf(tree_, value, recordLookup_, recordContext_);
            if (record == nullptr) {
                return -1;
            }
            const auto *declared = static_cast<const gct::Node *>(record->binding.declaration);
            if (record->binding.kind == gct::TypedTree::Binding::Kind::Parameter &&
                declared == walk.function) {
                name = value;
                break;
            }
            if (record->binding.kind != gct::TypedTree::Binding::Kind::Local &&
                record->binding.kind != gct::TypedTree::Binding::Kind::Variable) {
                return -1;
            }
            if (declared == nullptr || !walk.declared.contains(declared)) {
                return -1;
            }
            const gct::Node *source = initializerOf(declared);
            if (source == nullptr) {
                return -1;
            }
            value = source;
        }
        if (name == nullptr) {
            return -1;
        }
        const std::string &written = name->name();
        int runtimeIndex           = 0;
        const size_t withCount     = ownType->withTypesCount();
        for (size_t i = 0; i < withCount; ++i) {
            if (ownType->withIsConstasAt(i)) {
                continue;
            }
            if (i < ownType->argNamesCount() && ownType->argNameAt(i) == written) {
                return runtimeIndex;
            }
            ++runtimeIndex;
        }
        for (size_t i = 0; i < ownType->normTypesCount(); ++i) {
            if (ownType->normIsConstasAt(i)) {
                continue;
            }
            const size_t at = withCount + i;
            if (at < ownType->argNamesCount() && ownType->argNameAt(at) == written) {
                return runtimeIndex;
            }
            ++runtimeIndex;
        }
        return -1;
    }

    /// The effect of the value a call passes at a function parameter position: the function's own
    /// parameter named there, the summary of the function the value names, or the reading its
    /// written type states when that is a concrete function type. Anything else leaves the body's
    /// summary unknown.
    void addValueEffect(Walk &walk, const gct::Node *value, const CalleeFn &callee) const {
        if (value == nullptr) {
            walk.complete = false;
            return;
        }
        if (const int own = ownParameterIndex(walk, value); own >= 0) {
            sem::ResourceSignature carried;
            carried.mode = sem::ResourceSignature::Mode::Concrete;
            carried.params.push_back(
                sem::ResourceSignature::ParamUse{
                    .index = static_cast<uint8_t>(own),
                    .cls   = camel::core::sem::ResourceClass::Object,
                    .mode  = camel::core::sem::AccessMode::Read,
                    .kind  = sem::ResourceSignature::ParamKind::Function});
            walk.total = sem::both(walk.total, carried);
            return;
        }
        const gct::Node *func = bodyFunctionOf(tree_, value, recordLookup_, recordContext_);
        if (func == nullptr) {
            walk.complete = false;
            return;
        }
        const EffectSummary summary = callee(func);
        if (summary.writes) {
            walk.writes = true;
        }
        if (!summary.complete || summary.resources.mode != sem::ResourceSignature::Mode::Concrete ||
            !summary.resources.params.empty()) {
            // The value's own parameters are bound by the lambda's caller, not by this call: a
            // summary that names one cannot be handed to the caller as its own effect.
            walk.complete = false;
            return;
        }
        walk.total = sem::both(walk.total, summary.resources);
    }

    /// The effect of a call written through a value (`f(x)` where `f` is a binding or a parameter):
    /// the value the callee expression names.
    void addValueCall(Walk &walk, const gct::Node *node, const CalleeFn &callee) const {
        const gct::Node *calleeNode = node != nullptr && !node->empty() ? node->at(0) : nullptr;
        while (calleeNode != nullptr && calleeNode->type() == gct::NodeKind::TAPP &&
               !calleeNode->empty()) {
            calleeNode = calleeNode->at(0);
        }
        addValueEffect(walk, calleeNode, callee);
    }

    /// Whether a signature's parameter position holds a function value. The clause reads such a
    /// position through the value handed to it (`uses f`), the same reading the declaration's
    /// clause gives a function-typed parameter. `constas` parameters take no runtime position and
    /// are not in the numbering of a parameter use, so the index counts the other parameters only.
    bool
    parameterIsFunction(const camel::core::type::FunctionType *signature, uint8_t index) const {
        if (signature == nullptr) {
            return false;
        }
        const camel::core::type::Type *type = nullptr;
        size_t runtime                      = 0;
        for (size_t i = 0; i < signature->withTypesCount(); ++i) {
            if (signature->withIsConstasAt(i)) {
                continue;
            }
            if (runtime == index) {
                type = signature->withTypeAt(i);
                break;
            }
            ++runtime;
        }
        if (type == nullptr) {
            for (size_t i = 0; i < signature->normTypesCount(); ++i) {
                if (signature->normIsConstasAt(i)) {
                    continue;
                }
                if (runtime == index) {
                    type = signature->normTypeAt(i);
                    break;
                }
                ++runtime;
            }
        }
        return type != nullptr && type->code() == camel::core::type::TypeCode::Function;
    }

    /// The effect a concrete signature states at a call: its ambient resources and the resources
    /// of the function values its function parameter positions receive; a parameter's cell write is
    /// read as the argument's place.
    void addConcreteClause(
        Walk &walk, const sem::ResourceSignature &clause, const gct::Node *node,
        const camel::core::type::FunctionType *signature, const CalleeFn &callee) const {
        sem::ResourceSignature taken = clause;
        taken.params.clear();
        if (!taken.captures.empty()) {
            // A closure value's captures are values of the frame the value was made in: a call
            // through it reaches what its accesses stand for through those values, which this
            // walk does not follow. The reading is not an exact set this walk can hand to a caller.
            walk.complete = false;
            taken.captures.clear();
        }
        for (const sem::ResourceSignature::ParamUse &use : clause.params) {
            const gct::Node *arg = callArgument(node, use, signature->withTypesCount());
            if (use.kind == sem::ResourceSignature::ParamKind::Function ||
                parameterIsFunction(signature, use.index)) {
                addValueEffect(walk, arg, callee);
                continue;
            }
            if (!sem::writes(use.mode)) {
                // Reading a value parameter is no resource of the call. Only a handle names a
                // resource read: the caller's own handle parameter carries the read through, as
                // the body's own read of it would.
                if (use.cls == sem::ResourceClass::Handle) {
                    const int own = ownParameterIndex(walk, arg);
                    if (own >= 0) {
                        sem::ResourceSignature::ParamUse mapped = use;
                        mapped.index                            = static_cast<uint8_t>(own);
                        taken.params.push_back(mapped);
                    }
                }
                continue;
            }
            const int own = ownParameterIndex(walk, arg);
            if (own >= 0) {
                sem::ResourceSignature::ParamUse mapped = use;
                mapped.index                            = static_cast<uint8_t>(own);
                taken.params.push_back(mapped);
                continue;
            }
            switch (cellOf(walk, arg)) {
            case Cell::Local:
                // The cell is the body's own: writing it is no effect of the call.
                break;
            case Cell::Outer:
                walk.writes = true;
                break;
            case Cell::Unknown:
                walk.complete = false;
                break;
            }
        }
        walk.total = sem::both(walk.total, taken);
    }

    void walkCall(Walk &walk, const gct::Node *node, const CalleeFn &callee) const {
        const gct::TypedTree::TypedNode *record =
            detail::recordOf(tree_, node, recordLookup_, recordContext_);
        const camel::core::type::FunctionType *signature =
            record != nullptr ? record->selected.signature : nullptr;
        std::string selectedNativeUri =
            record != nullptr ? record->selected.nativeUri : std::string();
        if (signature == nullptr && record != nullptr && record->resolution != nullptr &&
            record->resolution->openNative.has_value()) {
            signature         = record->resolution->openNative->signature;
            selectedNativeUri = record->resolution->openNative->uri;
        }
        if (record == nullptr || signature == nullptr) {
            addValueCall(walk, node, callee);
            return;
        }
        const bool callThroughValue =
            record->selected.kind == gct::TypedTree::SelectedDecl::Kind::CallValue;
        const sem::ResourceSignature *selectedClause = &signature->resources();
        sem::ResourceSignature nativeClause;
        if (selectedClause->mode != sem::ResourceSignature::Mode::Concrete ||
            !selectedClause->anyOf.empty()) {
            std::string uri = selectedNativeUri;
            if (uri.empty() && record->selected.resolvedOperator.native) {
                uri = record->selected.resolvedOperator.uri;
            }
            const camel::core::OperatorTable &operators = camel::core::OperatorTable::instance();
            if (!uri.empty()) {
                const std::optional<camel::core::OperId> id = operators.lookup(uri);
                const sem::OperatorSemantics *facts =
                    id.has_value() ? operators.facts(*id) : nullptr;
                if (facts != nullptr && facts->resources.has_value()) {
                    nativeClause = sem::signatureOf(
                        *facts->resources,
                        static_cast<size_t>(signature->withTypesCount()));
                    if (nativeClause.mode == sem::ResourceSignature::Mode::Concrete &&
                        nativeClause.anyOf.empty()) {
                        selectedClause = &nativeClause;
                    }
                }
            }
        }
        const sem::ResourceSignature &clause = *selectedClause;
        if (clause.mode == sem::ResourceSignature::Mode::Concrete && clause.anyOf.empty()) {
            addConcreteClause(walk, clause, node, signature, callee);
            return;
        }
        if (callThroughValue) {
            // The value carries its own reading when its type states one; an open value is the
            // function the callee expression names.
            addValueCall(walk, node, callee);
            return;
        }
        // The selected declaration wrote no clause; its body answers for it. The declaration's
        // own node is the same for every instance of it, so a self call and a cycle of calls
        // close at the fixed point of this one summary instead of reading a body again.
        const gct::Node *body = nullptr;
        if (record->resolution != nullptr) {
            if (record->resolution->selectedNode != nullptr &&
                static_cast<const gct::Node *>(record->resolution->selectedNode)->type() ==
                    gct::NodeKind::FUNC) {
                body = static_cast<const gct::Node *>(record->resolution->selectedNode);
            } else if (
                record->resolution->checkedBody != nullptr &&
                record->resolution->checkedBody->type() == gct::NodeKind::FUNC) {
                body = record->resolution->checkedBody;
            }
        }
        if (body == nullptr) {
            walk.complete = false;
            return;
        }
        const EffectSummary summary = callee(body);
        if (summary.writes) {
            walk.writes = true;
        }
        if (!summary.complete || summary.resources.mode != sem::ResourceSignature::Mode::Concrete) {
            walk.complete = false;
            return;
        }
        addConcreteClause(walk, summary.resources, node, signature, callee);
    }

    void walkNode(Walk &walk, const gct::Node *node, const CalleeFn &callee) const {
        if (node == nullptr) {
            return;
        }
        switch (node->type()) {
        case gct::NodeKind::FUNC:
        case gct::NodeKind::DATA:
        case gct::NodeKind::TYPE:
        case gct::NodeKind::DECL:
        case gct::NodeKind::EXPT:
        case gct::NodeKind::ANNO:
        case gct::NodeKind::SERR:
            // Another value, a constant, a type, a declaration's name: none of them is run here.
            return;
        case gct::NodeKind::LINK:
            walkCall(walk, node, callee);
            break;
        case gct::NodeKind::ASSIGN:
            if (!node->empty()) {
                switch (cellOf(walk, node->at(0))) {
                case Cell::Local:
                    break;
                case Cell::Outer:
                    walk.writes = true;
                    break;
                case Cell::Unknown:
                    walk.complete = false;
                    break;
                }
            }
            break;
        default:
            break;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            walkNode(walk, node->at(i), callee);
        }
    }

    EffectSummary walkFunction(const gct::Node *func, const CalleeFn &callee) const {
        EffectSummary out;
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || func->size() < 2) {
            return out;
        }
        const gct::Node *body = func->at(1);
        if (body == nullptr || body->type() != gct::NodeKind::EXEC) {
            return out;
        }
        auto *type = func->at(0) != nullptr
                         ? camel::core::type::asFunctionType(func->at(0)->dataType())
                         : nullptr;
        if (type == nullptr) {
            return out;
        }
        // A `var` parameter is the caller's cell, so what the body does to it is a write of the
        // call rather than of the body: the clause inference declines such a body too.
        for (size_t i = 0; i < type->withTypesCount(); ++i) {
            if (type->withIsVarAt(i)) {
                return out;
            }
        }
        for (size_t i = 0; i < type->normTypesCount(); ++i) {
            if (type->normIsVarAt(i)) {
                return out;
            }
        }
        Walk walk;
        walk.function   = func;
        walk.ownType    = type;
        walk.total.mode = sem::ResourceSignature::Mode::Concrete;
        collectDeclared(walk, body);
        walkNode(walk, body, callee);
        out.complete = walk.complete;
        out.writes   = walk.writes;
        if (walk.complete) {
            std::sort(
                walk.total.params.begin(),
                walk.total.params.end(),
                [](const sem::ResourceSignature::ParamUse &left,
                   const sem::ResourceSignature::ParamUse &right) {
                    if (left.index != right.index) {
                        return left.index < right.index;
                    }
                    if (left.kind != right.kind) {
                        return static_cast<int>(left.kind) < static_cast<int>(right.kind);
                    }
                    if (left.cls != right.cls) {
                        return static_cast<int>(left.cls) < static_cast<int>(right.cls);
                    }
                    return left.name < right.name;
                });
            out.resources = walk.total;
        }
        return out;
    }

    const gct::Tree *tree_             = nullptr;
    detail::RecordLookup recordLookup_ = nullptr;
    void *recordContext_               = nullptr;
    std::unordered_map<const gct::Node *, EffectSummary> stable_;
};

} // namespace camel::compile::typecheck
