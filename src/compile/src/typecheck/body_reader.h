// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace camel::compile::typecheck {

namespace sem = camel::core::sem;

namespace detail {

/// The record of `node` in the tree the walk wrote. A node of another tree (a generic instance's
/// copy) has its records in the instance table and none here, so the answer is null.
inline const gct::TypedTree::TypedNode *
typedRecordOf(const gct::Tree *tree, const gct::Node *node) {
    if (tree == nullptr || node == nullptr) {
        return nullptr;
    }
    const gct::Tree *owner = gct::Tree::of(node);
    if (owner == nullptr) {
        return nullptr;
    }
    const gct::Tree::NodeId id = owner->idOf(node);
    if (id == gct::Tree::kInvalidNodeId) {
        return nullptr;
    }
    return owner->typed().find(id);
}

using RecordLookup = const gct::TypedTree::TypedNode *(*)(void *context, const gct::Node *node);

/// The record of `node`: the checker's own lookup when it supplies one (its private overlay still
/// holds a body checked on demand), else the record in the node's owning tree.
inline const gct::TypedTree::TypedNode *
recordOf(const gct::Tree *tree, const gct::Node *node, RecordLookup lookup, void *context) {
    if (lookup != nullptr) {
        if (const gct::TypedTree::TypedNode *record = lookup(context, node); record != nullptr) {
            return record;
        }
    }
    return typedRecordOf(tree, node);
}

} // namespace detail

/// The function a value's body is: a lambda is its own; a name follows the local declaration it
/// binds to (`let g = add` is `add`), then the module's declaration of that name; a chain that
/// returns to a name it passed stops. Null when the value names a body this stage does not walk.
inline const gct::Node *bodyFunctionOf(
    const gct::Tree *tree, const gct::Node *node, detail::RecordLookup recordLookup = nullptr,
    void *recordContext = nullptr) {
    std::unordered_set<const gct::Node *> seen;
    const auto follow = [&](auto &&self, const gct::Node *at) -> const gct::Node * {
        if (tree == nullptr || at == nullptr || !seen.insert(at).second) {
            return nullptr;
        }
        if (at->type() == gct::NodeKind::FUNC) {
            return at;
        }
        if (at->type() == gct::NodeKind::NREF || at->type() == gct::NodeKind::VARI) {
            return at->empty() ? nullptr : self(self, at->at(0));
        }
        if (at->type() == gct::NodeKind::CAST) {
            // `let g: (x: int) => int = add` is one node (the checker's walkCast): the written
            // type is the node's own, and the value it names is the operand.
            return at->empty() ? nullptr : self(self, at->at(0));
        }
        if (at->type() != gct::NodeKind::DREF && at->type() != gct::NodeKind::DECL) {
            return nullptr;
        }
        if (at->type() == gct::NodeKind::DREF) {
            if (const gct::TypedTree::TypedNode *record =
                    detail::recordOf(tree, at, recordLookup, recordContext);
                record != nullptr && record->binding.kind != gct::TypedTree::Binding::Kind::None) {
                const auto *declared = static_cast<const gct::Node *>(record->binding.declaration);
                if (declared == nullptr ||
                    record->binding.kind == gct::TypedTree::Binding::Kind::Parameter) {
                    return nullptr;
                }
                if (declared->type() == gct::NodeKind::FUNC) {
                    return declared;
                }
                if (declared->type() == gct::NodeKind::NREF ||
                    declared->type() == gct::NodeKind::VARI) {
                    return declared->empty() ? nullptr : self(self, declared->at(0));
                }
                // A binding whose declaration record names a module declaration is read below
                // through the module root, the same place an unbound module name is read.
                if (declared->type() != gct::NodeKind::DECL) {
                    return nullptr;
                }
            }
        }
        // A name of the module: its own declaration in this tree. A name several declarations
        // carry is left to the fit, which knows which signature the name was taken as.
        const gct::node_ptr_t root = tree->root();
        if (root == nullptr) {
            return nullptr;
        }
        const gct::Node *found = nullptr;
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::Node *child = root->at(i);
            if (child == nullptr) {
                continue;
            }
            const bool named =
                (child->type() == gct::NodeKind::FUNC || child->type() == gct::NodeKind::NREF) &&
                child->name() == at->name();
            if (!named) {
                continue;
            }
            if (found != nullptr) {
                return nullptr;
            }
            found = child;
        }
        if (found == nullptr) {
            return nullptr;
        }
        if (found->type() != gct::NodeKind::FUNC) {
            return found->empty() ? nullptr : self(self, found->at(0));
        }
        return found;
    };
    return follow(follow, node);
}

/// `complete` is false when the walk meets a call whose resources the records do not state, or a
/// cell it cannot name: the walk then proves nothing about the part it could not read.
class BodyReader {
  public:
    explicit BodyReader(
        const gct::Tree *tree, detail::RecordLookup recordLookup = nullptr,
        void *recordContext = nullptr)
        : tree_(tree), recordLookup_(recordLookup), recordContext_(recordContext) {
        reached_.mode = sem::ResourceSignature::Mode::Concrete;
    }

    /// Read the body of `func`; false when it has no body this stage walks or is already being
    /// read.
    bool read(const gct::Node *func) {
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || func->size() < 2) {
            return false;
        }
        const gct::Node *body = func->at(1);
        if (body == nullptr || body->type() != gct::NodeKind::EXEC) {
            return false;
        }
        // Already being read: its reach is collected where the walk stands, so it is not read
        // again.
        for (const gct::Node *reading : reading_) {
            if (reading == func) {
                return false;
            }
        }
        // A `var` parameter is the caller's cell, so what the body does to it is a write of the
        // call rather than of the body: the clause inference declines such a body too.
        if (const auto *type = func->at(0) != nullptr
                                   ? camel::core::type::asFunctionType(func->at(0)->dataType())
                                   : nullptr;
            type != nullptr) {
            for (size_t i = 0; i < type->withTypesCount(); ++i) {
                if (type->withIsVarAt(i)) {
                    return false;
                }
            }
            for (size_t i = 0; i < type->normTypesCount(); ++i) {
                if (type->normIsVarAt(i)) {
                    return false;
                }
            }
        }
        function_ = func;
        reading_.push_back(func);
        collectDeclared(body);
        walk(body);
        reading_.pop_back();
        return true;
    }
    bool complete() const { return complete_; }
    bool writes() const { return writes_; }
    const sem::ResourceSignature &reached() const { return reached_; }

  private:
    /// Whether a cell an argument names is the body's own, a cell from outside, or one the walk
    /// cannot name.
    enum class Cell : std::uint8_t { Local, Outer, Unknown };

    void collectDeclared(const gct::Node *node) {
        if (node == nullptr) {
            return;
        }
        declared_.insert(node);
        for (size_t i = 0; i < node->size(); ++i) {
            collectDeclared(node->at(i));
        }
    }

    Cell cellOf(const gct::Node *arg) const {
        if (arg == nullptr) {
            return Cell::Unknown;
        }
        if (arg->type() == gct::NodeKind::DATA) {
            // A value written at the call has no cell that outlives it.
            return Cell::Local;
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
        if (declared == function_ || declared_.contains(declared)) {
            return Cell::Local;
        }
        return Cell::Outer;
    }

    /// The argument node a parameter index of the selected signature names in a call: the `with`
    /// arguments the callee's WITH node binds come first, then the ordinary ones the call lists
    /// after the callee.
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

    /// A function value handed to a parameter whose clause says its own resources are the call's:
    /// the body the argument names is read here as well.
    bool takeFunctionArgument(const gct::Node *arg) {
        const gct::Node *func = bodyFunctionOf(tree_, arg, recordLookup_, recordContext_);
        if (func == nullptr) {
            return false;
        }
        BodyReader inner(tree_, recordLookup_, recordContext_);
        inner.reading_ = reading_;
        if (!inner.read(func)) {
            return false;
        }
        reach(inner);
        return inner.complete();
    }

    void reach(const BodyReader &inner) {
        if (inner.writes()) {
            writes_ = true;
        }
        reached_ = sem::both(reached_, inner.reached());
    }

    void readCall(const gct::Node *node) {
        const gct::TypedTree::TypedNode *record =
            detail::recordOf(tree_, node, recordLookup_, recordContext_);
        const camel::core::type::FunctionType *signature =
            record != nullptr ? record->selected.signature : nullptr;
        std::string selectedNativeUri =
            record != nullptr ? record->selected.nativeUri : std::string();
        // A native candidate the fit left open has no selected declaration, but the checker
        // records its implementation URI and signature: read the native facts through that same
        // record instead of refusing the call.
        if (signature == nullptr && record != nullptr && record->resolution != nullptr &&
            record->resolution->openNative.has_value()) {
            signature         = record->resolution->openNative->signature;
            selectedNativeUri = record->resolution->openNative->uri;
        }
        if (record == nullptr || signature == nullptr) {
            complete_ = false;
            return;
        }
        const sem::ResourceSignature *selectedClause = &signature->resources();
        // A native declaration's selected signature may state its resource clause as open while the
        // operator table holds the accesses its implementation declares. The body a caller reads
        // is the implementation's: use the recorded facts where the signature leaves the clause
        // open.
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
        if (clause.mode != sem::ResourceSignature::Mode::Concrete || !clause.anyOf.empty()) {
            // The selected call may be a Camel declaration whose signature is still open only
            // because the clause is inferred from the body the record names. Read that body with
            // this walk, the same body the build reads, instead of leaving the call unknown.
            if (record->resolution != nullptr && record->resolution->checkedBody != nullptr &&
                record->resolution->checkedBody->type() == gct::NodeKind::FUNC) {
                BodyReader inner(tree_, recordLookup_, recordContext_);
                inner.reading_ = reading_;
                if (inner.read(record->resolution->checkedBody)) {
                    reach(inner);
                    if (inner.complete()) {
                        return;
                    }
                }
            }
            complete_ = false;
            return;
        }
        sem::ResourceSignature taken = clause;
        taken.params.clear();
        for (const sem::ResourceSignature::ParamUse &use : clause.params) {
            const gct::Node *arg = callArgument(node, use, signature->withTypesCount());
            if (use.kind == sem::ResourceSignature::ParamKind::Function) {
                if (!takeFunctionArgument(arg)) {
                    complete_ = false;
                }
                continue;
            }
            if (!sem::writes(use.mode)) {
                taken.params.push_back(use);
                continue;
            }
            switch (cellOf(arg)) {
            case Cell::Local:
                // The cell is the body's own: writing it is no effect of the call.
                break;
            case Cell::Outer:
                writes_ = true;
                break;
            case Cell::Unknown:
                complete_ = false;
                break;
            }
        }
        reached_ = sem::both(reached_, taken);
    }

    void readWrite(const gct::Node *node) {
        if (node->empty()) {
            return;
        }
        switch (cellOf(node->at(0))) {
        case Cell::Local:
            break;
        case Cell::Outer:
            writes_ = true;
            break;
        case Cell::Unknown:
            complete_ = false;
            break;
        }
    }

    void walk(const gct::Node *node) {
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
            readCall(node);
            break;
        case gct::NodeKind::ASSIGN:
            readWrite(node);
            break;
        default:
            break;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            walk(node->at(i));
        }
    }

    const gct::Tree *tree_             = nullptr;
    detail::RecordLookup recordLookup_ = nullptr;
    void *recordContext_               = nullptr;
    const gct::Node *function_         = nullptr;
    std::unordered_set<const gct::Node *> declared_;
    /// The functions being read, outermost first: one already on the list is met, not read again.
    std::vector<const gct::Node *> reading_;
    bool complete_ = true;
    bool writes_   = false;
    sem::ResourceSignature reached_;
};

} // namespace camel::compile::typecheck
