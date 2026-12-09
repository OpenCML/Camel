// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The slot `graphCaller` reads back, kept where the reader is.
 *
 * The caller itself is the reference executor's, and `std`'s install entry hands it over by walking
 * the block's registration table (`CAMEL_GRAPH_CALLER(callOnReferenceExecutor)` in
 * src/stdlib/std/nvm/nodevm.cpp, `camel::registrations::std::installGraphCallers()` in
 * src/stdlib/std/registrations.gen.cpp). What stays here is only the place the pointer sits, so
 * that the pipeline that runs a pass written in Camel (camel_pass_applier.cpp) reads it without the
 * kernel naming the executor: the interface is the header's, the answer is the module's, and the
 * kernel needs neither to build nor to be understood.
 */

#include "camel/execute/pass/detail/graph_caller.h"

namespace camel::execute::detail {
namespace {

/// The installed caller. A function-local static, so an installation and a read may come in either
/// order without a static-initialization order to worry about; the module installs it once, before
/// any pass runs, so the plain pointer needs no atomic of its own.
GraphCaller &installedGraphCaller() {
    static GraphCaller caller = nullptr;
    return caller;
}

} // namespace

void setGraphCaller(GraphCaller caller) { installedGraphCaller() = caller; }

GraphCaller graphCaller() { return installedGraphCaller(); }

} // namespace camel::execute::detail
