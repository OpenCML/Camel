// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Gives a graph a by-place read of a struct -- a member read whose node says "index k" while the
 * value it reads is a struct -- and commits it, then prints whether the commit accepted it:
 *   STRUCT_KEYED_ACCESS built graph 'fieldOf' node 5 member 'y' by place
 *   STRUCT_KEYED_ACCESS refused: graph 'fieldOf' node 5 (7): ...
 *
 * The read is built through the draft API at the graph's exit, over the struct value the program
 * already has, so what the commit judges is the graph a rewrite would leave behind (see this pass's
 * header for why no program writes it). The refused commit leaves the program as it was.
 */

#include "camel/passes/test/struct_keyed_access.h"

#include "camel/core/type/composite/struct.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/type_agreement.h"

#include <exception>
#include <optional>
#include <string>

namespace {

using namespace camel::runtime;
namespace type = camel::core::type;

/// A struct value of the program, with the member a by-place read of it would name.
struct StructValue {
    GCGraph *graph      = nullptr;
    gc_node_ref_t value = kInvalidNodeRef;
    type::Type *member  = nullptr;
    uint32_t index      = 0;
    std::string memberName;
};

/// The struct value to read by place: one in a graph whose exit the member can be, so the read the
/// pass builds is the graph's result. The program's own entry is used only when nothing else has a
/// struct at hand, because a member is not what the entry computes.
std::optional<StructValue> findStructValue(const Program *program) {
    std::optional<StructValue> entryFallback;
    for (auto *graph : program->graphs()) {
        if (graph == nullptr || !graph->hasNodePayload()) {
            continue;
        }
        const GCNode *exit = graph->exitNode();
        if (exit == nullptr || exit->dataType() == nullptr) {
            continue;
        }
        const bool isEntry = std::string_view(graph->name()) == "main";
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if (!*it || (*it)->dataType() == nullptr) {
                continue;
            }
            type::Type *structType = (*it)->dataType();
            if (structType->code() != type::TypeCode::Struct) {
                continue;
            }
            auto *declared = static_cast<type::StructType *>(structType);
            for (size_t i = 0; i < declared->size(); ++i) {
                type::Type *member = declared->typeAt(i);
                if (member == nullptr || !typesCompatible(member, exit->dataType())) {
                    continue;
                }
                StructValue found{
                    graph,
                    it.ref(),
                    member,
                    static_cast<uint32_t>(i),
                    std::string(declared->fieldName(i))};
                if (!isEntry) {
                    return found;
                }
                if (!entryFallback.has_value()) {
                    entryFallback = found;
                }
            }
        }
    }
    return entryFallback;
}

} // namespace

const Function *StructKeyedAccessTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const auto found = findStructValue(program);
    if (!found.has_value()) {
        os << "STRUCT_KEYED_ACCESS no struct value in this program\n";
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &draft = session.edit(found->graph).edit();
    // The same member, read by place: index `found->index` of a struct. The result becomes the
    // graph's exit, so the node is read and the graph is the one a rewrite would have left behind.
    const gc_node_ref_t byPlace   = draft.addMemberReadNode(found->member, found->index);
    const gc_node_ref_t inputs[1] = {found->value};
    draft.setNormInputs(byPlace, inputs);
    draft.setExitNode(byPlace);
    os << "STRUCT_KEYED_ACCESS built graph '" << found->graph->name() << "' node " << byPlace
       << " member '" << found->memberName << "' by place\n";
    try {
        const Program *next = session.commit();
        os << "STRUCT_KEYED_ACCESS accepted\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "STRUCT_KEYED_ACCESS refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only pass this file implements. The name is the constant its header declares, so the
/// name a pipeline writes and the class that answers it are one fact.

} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(structKeyedAccessKernel, kStructKeyedAccessTestPass, camel::execute::makePass<StructKeyedAccessTestPass>());