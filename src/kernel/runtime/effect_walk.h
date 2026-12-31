// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one computation of an effect summary (camel/runtime/effects.h has the value and the questions
 * it answers). These three entry points are private to the kernel's fact layer: `core_facts.cpp` is
 * the only file that includes this header, and what it does with them is register them as facts
 * (`core.effects`, `core.nodeEffects`, `core.regionEffects`). A reader asks the fact store
 * (core_facts.h) and never calls these, so there is no second reading of the same thing to keep in
 * step -- the property `docs/internals/facts.cn.md` wants and the one this header's placement
 * makes checkable rather than promised.
 *
 * `effectSummaryOfOperator` is not here: an operator's clause is a declaration read, which is what
 * the walk starts each node from, not a summary computed over a graph. It stays in effects.h
 * because `graph.is_pure` asks it directly, and it takes the node the operator runs at when there
 * is one -- so the walk's operator branch and that reader are one statement, not two.
 */

#pragma once

#include "camel/runtime/effects.h"

namespace camel::runtime::effectwalk {

/// The effects of running `graph`, a graph of `program`, once. A graph the walk cannot resolve
/// (`nullptr`) is unknown, not empty: it answers the conservative summary.
EffectSummary ofGraph(const Program &program, const GCGraph *graph);
/// The effects of running the nodes of `region` of `graph` (a LoopCond or LoopBody region, the
/// regions inside it included) once. A missing graph is unknown; region 0 has no nodes.
EffectSummary ofRegion(const Program &program, const GCGraph *graph, uint32_t region);
/// The effects of running one node of `graph` of `program` once. A missing graph or node is
/// unknown.
EffectSummary ofNode(const Program &program, const GCGraph *graph, gc_node_ref_t ref);

/// The same three over whatever walks a graph in place of the program: the walk asks its reader
/// every question it has about a graph, and a reader that answers through `GraphAccess` computes
/// the same summary without the walk owning the program. The definitions are in
/// `effect_walk_detail.h`, so a fact kind that computes a summary brings its reader; `effects.cpp`
/// instantiates the program's own reader for the three entries above.
template <class Reader> EffectSummary ofGraph(Reader reader, const typename Reader::Graph *graph);
template <class Reader>
EffectSummary ofRegion(Reader reader, const typename Reader::Graph *graph, uint32_t region);
template <class Reader>
EffectSummary ofNode(Reader reader, const typename Reader::Graph *graph, gc_node_ref_t ref);

} // namespace camel::runtime::effectwalk