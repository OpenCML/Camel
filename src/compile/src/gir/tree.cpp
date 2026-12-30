// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The leaves of a parameter tree, as one flat tuple. `tree_map`, `tree_fold` and `tree_unzip`
// are Camel functions in `stdlib/tree.cml` now; this one cannot be: the result's type is the
// concatenation of the leaves of every field, and Camel has no way to splice a tuple value's
// elements into a tuple being built (a rest argument is only a call argument). The boundary
// comes from the tree's own type (core::type::tree).

#include "camel/core/type/tree.h"
#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include <numeric>

namespace camel::compile::gir {
using namespace core::type;
using namespace core::data;
using namespace core::error;
namespace {
// What a tree and a leaf are, and how a path is written, is core::type::tree (one definition
// for the compiler, the checkpoints and the modules).
namespace tr = core::type::tree;
bool internal(Type *type) { return tr::isInternal(type); }
Type *fieldType(Type *type, size_t i) { return tr::childType(type, i); }
std::string fieldName(Type *type, size_t i) { return tr::childName(type, i); }
} // namespace
node_handle_t Builder::expandTreeCall(
    const oper_group_ptr_t &ops, const std::vector<Argument> &with,
    const std::vector<Argument> &norm, const GCT::node_ptr_t &origin) {
    if (ops->resolvers().size() != 1)
        return nullptr;
    const std::string uri = ops->resolvers().front().first;
    // The call expands when its operator's declaration says it does: the property is what the
    // compiler reads, not the operator's name.
    const camel::core::CallSpec *spec = camel::core::OperatorTable::instance().callSpec(uri);
    if (spec == nullptr || !spec->expandsTree)
        return nullptr;
    const auto fail = [&](const std::string &path, const std::string &why) -> void {
        diags_->of(SemanticDiag::ArgumentsRejected)
            .atOrigin(origin->origin())
            .commit(ops->name(), "tree leaf '" + core::type::tree::displayPath(path) + "'", why);
        throw BuildAbortException();
    };
    if (!with.empty() || norm.size() != 1)
        fail("", "invalid number of tree arguments");

    const auto access = [&](node_handle_t parent, size_t index) {
        Type *type = valueTypeOf(nodeTypeOf(parent));
        auto out =
            type->code() == TypeCode::Struct
                ? memberReadNodeOf(parent, fieldType(type, index), fieldName(type, index), origin)
                : memberReadNodeOf(
                      parent,
                      fieldType(type, index),
                      static_cast<uint32_t>(index),
                      origin);
        registerNodeOrigin(context_, out, origin, "gir.tree.access");
        return out;
    };
    const auto pack = [&](const std::vector<node_handle_t> &values) {
        type_vec_t types;
        for (auto value : values)
            types.push_back(valueTypeOf(nodeTypeOf(value)));
        Type *type = TupleType::create(types);
        core::mm::NoCollectionScope guard;
        const slot_t empty =
            core::rtdata::toSlot(::Tuple::create(values.size(), staticValueAllocator(currGraph_)));
        auto &draft = currGraph_->transaction().edit();
        auto base   = draft.ref(draft.materializeStaticValue(empty, type));
        std::vector<node_handle_t> parts;
        parts.reserve(values.size());
        for (auto value : values) {
            parts.push_back(value);
        }
        auto out = fillNodeOf(base, type, parts);
        registerNodeOrigin(context_, out, origin, "gir.tree.fill");
        return out;
    };
    std::vector<node_handle_t> leaves;
    const auto walk = [&](auto &&self, Type *shape, node_handle_t value) -> void {
        // No members is the leaf, which is what this walk does with every type that has none; the
        // tag/cell rule stays `internal`'s (a tagged or cell tuple has members and is a leaf here).
        const auto members = tr::arity(shape);
        if (!members || !internal(shape)) {
            leaves.push_back(value);
            return;
        }
        for (size_t i = 0; i < *members; ++i) {
            self(self, fieldType(shape, i), access(value, i));
        }
    };
    walk(walk, valueTypeOf(nodeTypeOf(norm.front().node)), norm.front().node);
    return pack(leaves);
}
} // namespace camel::compile::gir