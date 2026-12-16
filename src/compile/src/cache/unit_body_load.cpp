// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_body_load.h"

#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/program.h"
#include "runtime/graph_build.h"

#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <span>
#include <vector>

namespace camel::compile::cache {
namespace {

using camel::runtime::GCGraph;
using camel::runtime::GraphBlockLoad;
using camel::runtime::GraphBlockLoadContext;
using camel::runtime::GraphId;
using camel::runtime::kInvalidGraphId;
using camel::runtime::Program;

UnitBodyLoadResult refuse(std::string detail) {
    UnitBodyLoadResult result;
    result.detail = std::move(detail);
    return result;
}

} // namespace

UnitBodyLoadResult
loadUnitBodyIntoProgram(const UnitBody &body, GraphId firstGraphId, Program &program) {
    if (!camel::runtime::isValid(firstGraphId)) {
        return refuse("no first graph number was given");
    }
    if (body.graphs.empty()) {
        return refuse("the body holds no graphs");
    }
    const std::size_t count = body.graphs.size();
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the body holds more graphs than a program number can name");
    }
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);
    if (first + count - 1 > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the unit's graph range runs past the program's graph numbers");
    }

    for (std::size_t i = 0; i < count; ++i) {
        const UnitBodyGraph &graph = body.graphs[i];
        if (graph.localId != i) {
            return refuse(
                std::format(
                    "the body's graph {} has local id {}; a body numbers its graphs 0..{} in order",
                    i,
                    graph.localId,
                    count - 1));
        }
        if (graph.segment >= body.segmentCount) {
            return refuse(
                std::format(
                    "the body's graph {} names segment {} and the body has {} segment(s)",
                    i,
                    graph.segment,
                    body.segmentCount));
        }
        for (const UnitBodyCallee &callee : graph.callees) {
            if (callee.external) {
                return refuse(
                    std::format(
                        "the body's graph {} calls unit '{}' graph {}; this slice resolves only "
                        "callees of the unit itself",
                        i,
                        callee.moduleKey,
                        callee.localId));
            }
            if (callee.localId >= count) {
                return refuse(
                    std::format(
                        "the body's graph {} calls local graph {} and the body has {} graph(s)",
                        i,
                        callee.localId,
                        count));
            }
        }
    }

    std::vector<std::vector<GraphId>> refs(count);
    for (std::size_t i = 0; i < count; ++i) {
        refs[i].reserve(body.graphs[i].callees.size());
        for (const UnitBodyCallee &callee : body.graphs[i].callees) {
            refs[i].push_back(static_cast<GraphId>(first + callee.localId));
        }
    }

    auto resolveLocal = [first, count](std::uint32_t localId) -> GraphId {
        if (localId >= count) {
            return kInvalidGraphId;
        }
        return static_cast<GraphId>(first + localId);
    };

    UnitBodyLoadResult result;
    result.graphs.resize(count, nullptr);
    for (std::size_t i = 0; i < count; ++i) {
        GraphBlockLoadContext context;
        context.program             = &program;
        context.id                  = static_cast<GraphId>(first + i);
        context.refs                = std::span<const GraphId>(refs[i].data(), refs[i].size());
        context.resolveLocal        = resolveLocal;
        context.unitRoot            = kInvalidGraphId;
        const GraphBlockLoad loaded = camel::runtime::loadGraphBlock(body.graphs[i].block, context);
        if (!loaded.loaded) {
            return refuse(std::format("the body's graph {}: {}", i, loaded.detail));
        }
        result.graphs[i] = loaded.graph;
    }

    // The call and edge checks read the callees, so they run after every graph of the unit is
    // bound. A failure here names the graph the validator reported.
    for (std::size_t i = 0; i < count; ++i) {
        GCGraph *graph = result.graphs[i];
        try {
            camel::runtime::validateRuntimeGraphPayload(program, graph);
            camel::runtime::validateRuntimeGraphCalls(program, graph);
            camel::runtime::validateRuntimeGraphPortTypes(program, graph);
        } catch (const std::exception &error) {
            return refuse(std::format("the body's graph {}: {}", i, error.what()));
        }
    }

    result.loaded = true;
    return result;
}

} // namespace camel::compile::cache