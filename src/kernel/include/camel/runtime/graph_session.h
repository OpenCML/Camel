// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The session a graph is built or edited in, as a transform calls it.
 *
 * A transform that changes a graph opens a new version of it and edits that; one that makes
 * graphs builds them. The session is where the graphs of one work get their identities, where the
 * program that holds them is committed, and where a caller that never touches a draft asks for
 * the graph it opened. The draft group behind it owns the identities, the program copy and the
 * encoding; nothing here names a draft.
 *
 * `attempt(f)`, one segment of edits that is rolled back whole when it fails, is not established
 * here: the callers migrated so far build a graph in one go and need no rollback.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/runtime/graph_txn.h"

#include <memory>
#include <string>
#include <string_view>

class Function;

namespace camel::runtime {

class GraphDraftGroup;
class Program;

class GraphBuildSession {
  public:
    /// A session over the graphs of `base`: the graphs it opens, builds or adopts see them as the
    /// graphs they may call.
    GraphBuildSession(const camel::core::context::context_ptr_t &context, const Program *base);
    /// A session over the closure of a function value. `owner` is the program the value's graph
    /// belongs to, passed explicitly so the closure base does not ask the value for its program;
    /// it may be null when the caller has none.
    GraphBuildSession(
        const camel::core::context::context_ptr_t &context, const Function *base,
        const Program *owner);
    ~GraphBuildSession();

    GraphBuildSession(const GraphBuildSession &)            = delete;
    GraphBuildSession &operator=(const GraphBuildSession &) = delete;

    /// Opens a new version of `graph` and answers the transaction it is built in. The version has
    /// an identity of its own; its name, mangled name, name-completion fact and signature are the
    /// graph's, and the nodes the edit leaves alone keep the numbers and the static values they
    /// had. `graph` is a graph of the program the session is made over.
    GraphTransaction &open(const GCGraph &graph);
    /// Creates the graph `id` — the identity `declare` gave for it — and answers the transaction it
    /// is built in. A graph is created by its identity, never by its name: two graphs of one name
    /// are two graphs, each created by the identity it was declared with.
    GraphTransaction &create(GraphId id);
    /// The identity of a graph named `name` with signature `type`, before it is built: graphs that
    /// call one another name it here, and it has to be created (`create`) before commit. Every call
    /// answers an identity of its own; `name` is the graph's display name and names no identity.
    GraphId declare(const std::string &name, camel::core::type::FunctionType *type);
    /// The identity of a graph derived from `source`, named `prefix + source.name() + suffix`, with
    /// signature `type`, before it is built. The name is the source's in the sense `graph.h` gives
    /// `nameComesFromSource`: a name made from a name the source wrote still comes from the source,
    /// and one made from a name the compiler made up does not. The name and that fact are decided
    /// together here, so a graph made from another names it through this entry.
    GraphId declareDerived(
        const GCGraph &source, std::string_view prefix, std::string_view suffix,
        camel::core::type::FunctionType *type);
    /// Makes the graphs of `program` that the session's program lacks visible to the graphs it
    /// builds as graphs they may call (the specializations and copies a transformation made on
    /// the way).
    void adopt(const Program &program);
    /// Commits the graphs: checks them and hands over the program they are in, the graphs taken
    /// from it by the identity `open`, `create` or `declare` gave. A function value of a graph a
    /// session made is materialized here.
    const Program *commit();
    /// The graph committed for `id`.
    GCGraph *graph(GraphId id) const;
    /// The session's program: the graphs of the program it was made over, and the ones it made
    /// once committed, the first one created or declared as its root.
    const Program *program() const;
    /// Temporary: the group behind the session, for the one rule-expansion entry that has no
    /// session form yet (`rule_expand.h#expandRuleByName`). Remove when rule expansion takes the
    /// session.
    GraphDraftGroup &ruleGroup();

  private:
    std::unique_ptr<GraphDraftGroup> group_;
};

} // namespace camel::runtime
