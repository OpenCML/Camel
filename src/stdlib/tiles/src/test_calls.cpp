// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The test callbacks the region test passes outline as `tiles:test_call` and
 * `tiles:test_compiled_call`, and the operator metadata those two URIs carry. The callbacks stay
 * with this module because they are the operators an outlined test region calls; the passes that
 * drive them live in the test module.
 */

#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/regions.h"
#include "tiles/program.h"

#include "camel/core/context/context.h"
#include "camel/core/mm/gen.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/struct.h"
#include "camel/execute/function_call.h"

#include <cstring>
#include <stdexcept>

namespace camel::tiles {
slot_t testCompiledCall(ArgsView &with, ArgsView &norm, core::context::Context &context) {
    {
        core::mm::NoCollectionScope noCollection;
        auto *function = with.get<::Function *>(0);
        std::vector<Argument> args;
        const auto count = function->graph()->normPorts().size();
        if (count == 1) {
            args.push_back({norm.slot(0), norm.type(0)});
        } else {
            auto *tuple = norm.get<::Tuple *>(0);
            auto *type  = static_cast<core::type::TupleType *>(norm.type(0));
            for (size_t i = 0; i < count; ++i)
                args.push_back({tuple->get<slot_t>(i), type->typeAt(i)});
        }
        const auto before = compilationExtractions();
        const auto first  = prepareProgram(function, args, context.factsStore(), context, true);
        const auto second = prepareProgram(function, args, context.factsStore(), context, true);
        if (compilationExtractions() != before ||
            first.parameterInputCounts.size() != args.size() ||
            second.parameterInputs != first.parameterInputs)
            throw std::runtime_error("compiled region reread its graph after outlining");
        // An independent fresh extraction is the input oracle for this test only.
        // The production path above must have completed without any extraction.
        const auto reference = compile(function, args, context.factsStore(), context);
        for (size_t i = 0; i < first.parameterInputs.size(); ++i) {
            const auto &bound = first.nodes.at(first.parameterInputs[i]);
            const auto &fresh = reference.nodes.at(reference.parameterInputs.at(i));
            if (bound.data.size() != fresh.data.size() ||
                (!bound.data.empty() && std::memcmp(
                                            bound.data.data(),
                                            fresh.data.data(),
                                            bound.data.size() * sizeof(float))) ||
                bound.integerData != fresh.integerData || bound.boolData != fresh.boolData ||
                bound.scalarBits != fresh.scalarBits || bound.resident != fresh.resident)
                throw std::runtime_error("compiled region retained an earlier invocation input");
        }
        // Per-worker counters make this assertion independent of simultaneous calls.
        // Its CPU execution below also covers GC safepoints and scheduler callbacks.
    }
    return testNativeCall(with, norm, context);
}

// Invoke twice and re-read the operator views after the first nested call. Regions
// are pure, so the discarded result is not an observable extra effect.
slot_t testNativeCall(ArgsView &with, ArgsView &norm, core::context::Context &context) {
    auto invoke = [&]() {
        auto *function = with.get<::Function *>(0);
        std::vector<slot_t> args;
        if (function->graph()->normPorts().size() == 1) {
            args.push_back(norm.slot(0));
        } else {
            auto *tuple = norm.get<::Tuple *>(0);
            for (size_t i = 0; i < function->graph()->normPorts().size(); ++i)
                args.push_back(tuple->get<slot_t>(i));
        }
        return execute::invokeFunction(context, function, {}, args);
    };
    (void)invoke();
    return invoke();
}

void registerRegionTestOperators() {
    // Test-only passes are named by a test's pipeline and by nothing else. No environment variable
    // gates them.
    core::OperatorTable::instance().set(
        "tiles:test_compiled_call",
        {.pure = false, .callsGraphs = true, .readsGraphs = true});
    core::OperatorTable::instance().declareResources(
        "tiles:test_compiled_call",
        core::sem::ResourceSpec{
            .functionSlots = {
                core::sem::ResourceBinding{.kind = core::sem::ResourceBinding::Kind::With}}});
    core::OperatorTable::instance().set("tiles:test_call", {.pure = false, .callsGraphs = true});
    core::OperatorTable::instance().declareResources(
        "tiles:test_call",
        core::sem::ResourceSpec{
            .functionSlots = {
                core::sem::ResourceBinding{.kind = core::sem::ResourceBinding::Kind::With}}});
}
} // namespace camel::tiles