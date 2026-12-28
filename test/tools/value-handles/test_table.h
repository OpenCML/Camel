// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/env_table.h"

#include <string>
#include <utility>

namespace test_support {

/// A table for a test graph, held for the rest of the test process. Function values are made
/// carrying the table of the graph that holds them; a test graph has no module of its own, so the
/// test gives it this one.
inline const camel::runtime::EnvTable *envTableOfGraph(camel::runtime::GCGraph *graph) {
    camel::runtime::EnvTableSetBuilder builder;
    builder.addModule("test$function");
    camel::runtime::EnvEntryKey key;
    key.module        = "test$function";
    key.qualifiedName = "function";
    key.signature     = "i64";
    key.overload      = "0";
    builder.addEntry(std::move(key), graph);
    camel::runtime::EnvTableSet *set = builder.build();
    return set != nullptr && !set->all().empty() ? set->all().front() : nullptr;
}

} // namespace test_support
