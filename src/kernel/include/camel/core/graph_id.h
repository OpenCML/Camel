// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The identity of a graph (docs/design/graph-model/storage.cn.md, 3).
 *
 * A GraphId names a graph for as long as the program lives: every version of a graph, from the
 * one the front end builds to the ones the commits of rewrites produce, carries the GraphId of
 * the graph it is a version of, and a graph that a rewrite creates gets a new one. Ids are not
 * reused. They are allocated per program (Context::graphIds), so two ids are comparable only
 * within one program.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace camel::runtime {

enum class GraphId : uint32_t { Invalid = 0 };

inline constexpr GraphId kInvalidGraphId = GraphId::Invalid;

constexpr uint32_t toValue(GraphId id) { return static_cast<uint32_t>(id); }
constexpr bool isValid(GraphId id) { return id != GraphId::Invalid; }

/// The id as tools show and take it: the decimal digits of its value.
inline std::string toText(GraphId id) { return std::to_string(toValue(id)); }

/// The name a graph is given when nothing named it: `__g_<id>__`. This is the one place the
/// spelling is made, and the graph records that its name came from no source
/// (`GraphView::nameComesFromSource`, `GCGraph::nameComesFromSource`): whether a name is the
/// compiler's is a fact of the graph, not a reading of this text, because a source may write a
/// name of the same shape (`func f__g_1__()`) and a transform's derived name may carry the mark
/// (`split_of___g_247___forward`, from the split of a lambda's graph).
inline std::string generatedGraphName(GraphId id) { return "__g_" + toText(id) + "__"; }

/// Hands out the GraphIds of one program: 1, 2, 3, ... in the order of the requests. May be
/// called from any thread.
class GraphIdAllocator {
  public:
    GraphId allocate() {
        return static_cast<GraphId>(next_.fetch_add(1, std::memory_order_relaxed));
    }
    /// The number of ids handed out so far; every id is at most this.
    uint32_t count() const { return next_.load(std::memory_order_relaxed) - 1; }

  private:
    std::atomic<uint32_t> next_{1};
};

} // namespace camel::runtime
