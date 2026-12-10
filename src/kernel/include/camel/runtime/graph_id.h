// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The identity of a graph (docs/design/graph-store, 4.4).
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
/// spelling is made, so a reader of a graph's name asks `isGeneratedGraphName` instead of copying
/// the format (`camel::runtime::DraftGraphBuilder` uses this for every graph a source named none
/// of).
inline std::string generatedGraphName(GraphId id) { return "__g_" + toText(id) + "__"; }

/// Whether `name` carries that mark: a graph the compiler named, not a name a source wrote. A
/// transform that copies such a graph keeps the mark inside its own name
/// (`FnValue___g_7___0` from defunctionalization), so the test is a search for `__g_<digits>__`
/// rather than a match of the whole name, and a source name that happens to hold one would be the
/// only false answer this cannot tell apart from a generated one.
inline bool isGeneratedGraphName(std::string_view name) {
    constexpr std::string_view prefix = "__g_";
    constexpr std::string_view suffix = "__";
    for (size_t at = name.find(prefix); at != std::string_view::npos;
         at        = name.find(prefix, at + 1)) {
        const size_t digitsAt = at + prefix.size();
        size_t end            = digitsAt;
        while (end < name.size() && name[end] >= '0' && name[end] <= '9') {
            ++end;
        }
        if (end != digitsAt && name.compare(end, suffix.size(), suffix) == 0) {
            return true;
        }
    }
    return false;
}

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
