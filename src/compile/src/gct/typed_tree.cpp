// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking records of one construction tree (camel/compile/gct/typed_tree.h).
 */

#include "camel/compile/gct/typed_tree.h"

namespace camel::compile::gct {

const TypedTree::TypedNode *TypedTree::find(NodeId id) const {
    const auto found = records_.find(id);
    return found == records_.end() ? nullptr : &found->second;
}

TypedTree::TypedNode *TypedTree::find(NodeId id) {
    const auto found = records_.find(id);
    return found == records_.end() ? nullptr : &found->second;
}

TypedTree::TypedNode &TypedTree::entry(NodeId id) { return records_[id]; }

void TypedTree::setType(NodeId id, Type *type) { entry(id).type = type; }

void TypedTree::setExpected(NodeId id, Type *expected) { entry(id).expected = expected; }

Type *TypedTree::fieldOf(NodeId id, Type *TypedNode::*field) const {
    const TypedNode *record = find(id);
    return record == nullptr ? nullptr : record->*field;
}

void TypedTree::adopt(NodeId from, NodeId to) {
    if (from == to) {
        return;
    }
    const auto source = records_.find(from);
    if (source == records_.end()) {
        return;
    }
    records_[to] = source->second;
}

} // namespace camel::compile::gct