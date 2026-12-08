// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "content_identity.h"

#include "camel/core/context/context.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/fact_persist.h"

#include <format>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace {

namespace rt = camel::runtime;

/// The library this pass reads: a module written in Camel beside the case, the same way
/// `test::definitions` reads `bad_definitions`. Every function it reads takes the operator's one
/// operand, so that the three are one shape and only their content can differ.
constexpr const char *kLibrary = "identity_definitions";

/// The bodies this pass reads the content hash of. The first two compute the same thing and are
/// written at two places in the library; the third differs from them by one constant.
constexpr const char *kReadings[] = {
    "same_written_once",
    "same_written_twice",
    "one_constant_different",
};

/// The portable content hash of `function`'s graph: what it computes, in a form that is the same
/// in every process (`DefinitionGraph::contentHash` is this same hash). 0, and the reason on the
/// line, when the library refuses it.
uint64_t hashOf(camel::core::context::Context &context, const char *function, std::ostream &os) {
    std::string problem;
    const std::optional<rt::DefinitionStore::LibraryFunction> found =
        context.definitions().libraryFunction(kLibrary, function, problem);
    if (!found) {
        os << "CONTENT_IDENTITY " << function << " refused: " << problem << "\n";
        return 0;
    }
    const uint64_t hash = rt::fact::portableGraphHash(*found->program, found->graph);
    os << "CONTENT_IDENTITY " << function << " graph=" << found->graph->name()
       << " hash=" << std::format("{:016x}", hash) << "\n";
    return hash;
}

} // namespace

const camel::runtime::Program *
ContentIdentityTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    std::vector<uint64_t> hashes;
    for (const char *function : kReadings) {
        hashes.push_back(hashOf(*context_, function, os));
    }

    const bool same = hashes.size() == 3 && hashes[0] != 0 && hashes[0] == hashes[1];
    const bool differs =
        hashes.size() == 3 && hashes[0] != 0 && hashes[2] != 0 && hashes[0] != hashes[2];
    os << "CONTENT_IDENTITY same_content " << (same ? 1 : 0) << "\n";
    os << "CONTENT_IDENTITY one_constant_differs " << (differs ? 1 : 0) << "\n";
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;


} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(contentIdentityKernel, kContentIdentityTestPass, camel::execute::makePass<ContentIdentityTestPass>());