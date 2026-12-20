// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The source origins the checker reads for capture diagnostics. A parameter's value origin is
 * the function body port the graph builder makes for it, which `Builder::parameterPortOrigins`
 * (gir/builder.cpp) reads from the parameter semantic bundle. The checker reads the same bundle
 * by the same rule so a stream captured from a parameter is reported where the old builder
 * reports it; it does not build a graph or a port.
 */

#pragma once

#include "camel/core/source/manager.h"

#include <vector>

namespace camel::compile::gct {
class Node;
}

namespace camel::core::module {
class Module;
}

namespace camel::compile::typecheck {

std::vector<camel::source::origin_id_t>
parameterOrigins(const camel::core::module::Module &module, const gct::Node *function);

/// The origin of the value a call expression stands for. The GCT call node's own span is its
/// argument list; the graph builder's call node -- the value the old capture report names -- is
/// located at the whole call expression, the union of the call node and its children. The
/// checker makes an origin with that span so a stream captured from a call value reports where
/// the old builder reports it.
camel::source::origin_id_t
callExpressionOrigin(const camel::core::module::Module &module, const gct::Node *call);

} // namespace camel::compile::typecheck