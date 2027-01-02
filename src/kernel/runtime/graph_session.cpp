// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The session a graph is built or edited in, as a transform calls it.
 */

#include "camel/runtime/graph_session.h"

#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"

namespace camel::runtime {

GraphBuildSession::GraphBuildSession(
    const camel::core::context::context_ptr_t &context, const Program *base)
    : group_(std::make_unique<GraphDraftGroup>(context, base)) {}

GraphBuildSession::GraphBuildSession(
    const camel::core::context::context_ptr_t &context, const Function *base, const Program *owner)
    : group_(std::make_unique<GraphDraftGroup>(context, base, owner)) {}

GraphBuildSession::~GraphBuildSession() = default;

GraphTransaction &GraphBuildSession::open(const GCGraph &graph) {
    return group_->transaction(group_->openVersion(graph));
}

GraphTransaction &GraphBuildSession::create(GraphId id) { return group_->transaction(id); }

GraphId GraphBuildSession::declare(const std::string &name, camel::core::type::FunctionType *type) {
    // The identity is new on every call: a name is what the graph displays, and two graphs that
    // show one name (two overloads of a member, two inner functions of one name) are two graphs.
    // The identity a caller builds is the one this call handed it, never a lookup by the name.
    const GraphId id = group_->reserve(name, name, false);
    group_->transaction(id).edit().setFuncType(type);
    return id;
}

GraphId GraphBuildSession::declareDerived(
    const GCGraph &source, std::string_view prefix, std::string_view suffix,
    camel::core::type::FunctionType *type) {
    // The name is built from the source's, so where the name comes from is the source's fact: a
    // derived name stands to the source as the source's own name stands to the source
    // (`graph.h#nameComesFromSource`). Both are settled here, where the name is made.
    std::string name;
    name.reserve(prefix.size() + source.name().size() + suffix.size());
    name.append(prefix).append(source.name()).append(suffix);
    const GraphId id = group_->reserve(name, name, source.nameComesFromSource());
    group_->transaction(id).edit().setFuncType(type);
    return id;
}

void GraphBuildSession::adopt(const Program &program) { group_->adopt(program); }

const Program *GraphBuildSession::commit() {
    group_->encode();
    return group_->program();
}

GCGraph *GraphBuildSession::graph(GraphId id) const { return group_->encoded(id); }

const Program *GraphBuildSession::program() const { return group_->program(); }

GraphDraftGroup &GraphBuildSession::ruleGroup() { return *group_; }

} // namespace camel::runtime
