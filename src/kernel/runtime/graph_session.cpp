// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The session a graph is built or edited in, as a transform calls it.
 */

#include "camel/runtime/graph_session.h"

#include "camel/runtime/draft_session.h"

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

GraphTransaction &
GraphBuildSession::create(const std::string &name, camel::core::type::FunctionType *type) {
    const auto declared = named_.find(name);
    GraphId id          = GraphId::Invalid;
    if (declared != named_.end()) {
        id = declared->second;
    } else {
        id = group_->reserve(name, name, false);
        named_.emplace(name, id);
    }
    GraphTransaction &transaction = group_->transaction(id);
    transaction.edit().setFuncType(type);
    return transaction;
}

GraphId GraphBuildSession::declare(const std::string &name, camel::core::type::FunctionType *type) {
    const auto declared = named_.find(name);
    if (declared != named_.end()) {
        return declared->second;
    }
    const GraphId id = group_->reserve(name, name, false);
    group_->transaction(id).edit().setFuncType(type);
    named_.emplace(name, id);
    return id;
}

void GraphBuildSession::adopt(const Program &program) { group_->adopt(program); }

const Program *GraphBuildSession::commit() {
    group_->encode();
    return group_->program();
}

GCGraph *GraphBuildSession::graph(GraphId id) const { return group_->encoded(id); }

const Program *GraphBuildSession::program() const { return group_->program(); }

} // namespace camel::runtime
