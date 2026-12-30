// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The two readings `inline_use` and `inline_use_drop` print, and what they are for: one shows the
 * ambient use a copy kept, the other takes it away so the boundary check has something to refuse.
 */

#include "camel/passes/test/inlineuse.h"

#include "camel/core/resource_semantics.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/frozen_resource_owner.h"

#include "camel/core/operator_table.h"
#include <algorithm>
#include <map>
#include <ostream>
#include <string>
#include <vector>
#include "camel/core/operator_names.h"

namespace {

using namespace camel::runtime;

const std::string kPrintUri = std::string(camel::core::uri::Println);

/// Every standard ambient use of the program, as `name (way)`, counted.
std::map<std::string, size_t> ambientUses(const camel::runtime::Program *program) {
    std::map<std::string, size_t> counts;
    const ResourceOwner owner = frozenResourceOwner(*program);
    for (auto *graph : program->graphs()) {
        for (gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
            if (graph->node(id) == nullptr) {
                continue; // a dead place: its id is kept so the others do not move
            }
            const NodeResources resources = resourcesOf(owner, *graph, id);
            for (const NodeAccess &access : resources.accesses) {
                if (access.resource.cls != camel::core::sem::ResourceClass::Ambient) {
                    continue;
                }
                if (!camel::core::sem::isStandardResource(access.resource.name)) {
                    continue;
                }
                std::string use = access.resource.name;
                use += " (";
                use.append(camel::core::sem::accessModeName(access.mode));
                use += ")";
                counts[use] += 1;
            }
        }
    }
    return counts;
}

} // namespace

const Function *InlineUseTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr) {
        return passResultFunction(program);
    }
    const std::map<std::string, size_t> counts = ambientUses(program);
    const ResourceOwner owner                   = frozenResourceOwner(*program);
    os << "INLINE_USE kinds=" << counts.size();
    for (const auto &[use, count] : counts) {
        os << " " << use << "=" << count;
    }
    os << "\n";
    // One line per print node, so a copy inlining made is visible as a node of its own rather than
    // folded into a total: the total alone cannot say whether a print moved house or was doubled.
    for (auto *graph : program->graphs()) {
        for (gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
            if (graph->node(id) == nullptr) {
                continue;
            }
            const NodeResources resources = resourcesOf(owner, *graph, id);
            std::string uses;
            for (const NodeAccess &access : resources.accesses) {
                if (access.resource.cls != camel::core::sem::ResourceClass::Ambient ||
                    !camel::core::sem::isStandardResource(access.resource.name)) {
                    continue;
                }
                if (!uses.empty()) {
                    uses += ",";
                }
                uses += access.resource.name;
                uses += "/";
                uses.append(camel::core::sem::accessModeName(access.mode));
            }
            if (uses.empty()) {
                continue;
            }
            os << "INLINE_USE node=" << camel::runtime::toValue(graph->id()) << ":" << id << " uses=[" << uses << "]\n";
        }
    }
    return passResultFunction(program);
}

const Function *InlineUseDropTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr) {
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    size_t erased = 0;
    for (auto *graph : session.collectReachableRuntimeGraphs()) {
        auto &transaction = session.edit(graph);
        auto &draft       = transaction.edit();
        std::vector<gc_node_ref_t> prints;
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const DraftNodeHeader *header = draft.header(id);
            if (header == nullptr || header->kind != GCNodeKind::Oper) {
                continue;
            }
            const std::span<const std::byte> payload = draft.payloadOf(id);
            if (payload.size() < sizeof(GCOperBody)) {
                continue;
            }
            if (reinterpret_cast<const GCOperBody *>(payload.data())->uri() == kPrintUri) {
                prints.push_back(id);
            }
        }
        // `std::cxx::inline` splices an inlined body's tail as a GATE
        // (src/kernel/runtime/draft.cpp, the text that describes the dissolve), so the print that
        // body ends with is what that gate waits on. Erasing the print alone would leave the gate
        // standing with no wait, which the runtime refuses (src/kernel/runtime/graph.cpp, the GATE
        // check). The gate therefore goes with the print, and its place in the chain goes to the
        // print it waited on, which is what the erase is taking away (draft.h, handChainPlaceTo).
        for (gc_node_ref_t print : prints) {
            std::vector<gc_node_ref_t> emptied;
            for (gc_node_ref_t user : draft.waitUsersOf(print)) {
                const DraftNodeHeader *header = draft.header(user);
                if (header == nullptr || header->kind != GCNodeKind::Gate) {
                    continue;
                }
                const bool onlyThisPrint = !draft.waitsForAny(
                    user,
                    [&](gc_node_ref_t wait) { return wait != print && draft.alive(wait); });
                if (onlyThisPrint) {
                    emptied.push_back(user);
                }
            }
            for (gc_node_ref_t gate : emptied) {
                // The gate also forwards the inlined body's value, and the code written after the
                // body reads that value from the gate (the splice keeps it there: the gate is a
                // statement's place and the value's carrier at once). Erasing the gate with nothing
                // to forward to leaves those reads with an argument list one short, which the
                // runtime refuses as a broken edge invariant. The one value the gate carries goes
                // to its readers first; then the gate, which waited only on the print, can go.
                const auto carried = draft.normInputsOf(gate);
                const gc_node_ref_t value =
                    carried.size() == 1 ? carried.front() : camel::runtime::kInvalidNodeRef;
                if (value != camel::runtime::kInvalidNodeRef && draft.alive(value)) {
                    draft.replaceAllValueUses(gate, value);
                }
                draft.handChainPlaceTo(gate, print);
                draft.eraseNode(gate);
            }
            draft.eraseNode(print);
            ++erased;
        }
    }
    os << "INLINE_USE_DROP erased=" << erased << "\n";
    return passResultFunction(session.commit());
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(inlineUseKernel, kInlineUseTestPass, camel::execute::makePass<InlineUseTestPass>());
CAMEL_PASS_KERNEL(inlineUseDropKernel, kInlineUseDropTestPass, camel::execute::makePass<InlineUseDropTestPass>());

