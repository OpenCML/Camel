// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The body of a node that carries none.
 *
 * The kinds that carry a payload beyond their record are FUNC, CALL, ACCS, FILL, PICK, its merge, OPER
 * and LOOP; a Port, a Data node and the rest do not, and their `payload` is `kNoPayload`. Asking
 * one of them for its body used to return whatever the payload area holds at that offset,
 * reinterpreted as a body -- a value nobody wrote, in the build that ships.
 *
 * This pass is that question, asked once: it walks each graph of the program to the first node
 * without a payload and reads its body. With the guard in place the process stops and names the
 * node; without it the pass prints the record it read, so the same run is the reading of what the
 * read returns.
 */

#include "camel/passes/test/node_body_without_payload.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <ostream>

const Function *NodeBodyWithoutPayloadTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    for (auto *graph : program->graphs()) {
        for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const GCNode *n = graph->node(ref);
            if (n == nullptr || n->hasPayload()) {
                continue;
            }
            const GCOperBody *body = graph->nodeBodyAs<GCOperBody>(ref);
            os << "NODE_BODY_WITHOUT_PAYLOAD graph=" << toValue(graph->id()) << " node=" << ref
               << " kind=" << static_cast<int>(n->kind)
               << " payload_offset=" << static_cast<long long>(n->payload)
               << " oper=" << static_cast<unsigned long long>(body->oper) << "\n";
            return passResultFunction(program);
        }
    }
    os << "NODE_BODY_WITHOUT_PAYLOAD none\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(nodeBodyWithoutPayloadKernel, kNodeBodyWithoutPayloadTestPass, camel::execute::makePass<NodeBodyWithoutPayloadTestPass>());

