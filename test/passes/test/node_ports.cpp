// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: the port groups of the node-kind table against the inputs the graphs really have.
 *
 * `camel/runtime/node_kind_table.h` declares, per kind, the groups a node's two input runs fall
 * into. This pass walks every node of every graph of the program and checks the declaration
 * against the node: for each kind the groups of a run, taken in order, tile the run exactly -- the
 * spans `portsOf` hands out are consecutive, each begins where the one before ended, and together
 * they are the whole run -- and the groups a frozen graph and its draft answer are the same.
 *
 *   [NP] kind=K nodes=N groups=G
 *        one line per kind the program has: how many nodes were checked and how many groups each
 *        was split into, so that a kind the walk never reached is visible as absent.
 *   [NP] agree=1 nodes=N groups=G mismatches=M
 *        every node's groups tile its runs. Counts are printed so that a run that compared nothing
 *        cannot pass as agreement.
 *   [NP] mismatch graph=G ref=R kind=K run=norm|with covered=C of=L
 *        one node whose groups do not cover its run.
 */

#include "camel/passes/test/node_ports.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/node_ports.h"
#include "camel/runtime/oper_shape.h"

#include <map>
#include <memory>
#include <string>

using camel::runtime::GCNodeKind;
using camel::runtime::PortGroupId;
using camel::runtime::PortRun;

namespace {

constexpr PortGroupId kAllGroups[] = {
    PortGroupId::Args,         PortGroupId::ContextArgs,  PortGroupId::Callee,
    PortGroupId::Template,     PortGroupId::Fills,        PortGroupId::Source,
    PortGroupId::Selector,     PortGroupId::CaseValues,   PortGroupId::Branch,
    PortGroupId::ArmTails,     PortGroupId::Iterable,     PortGroupId::InitialState,
    PortGroupId::BodyResult,   PortGroupId::CondResult,   PortGroupId::RoundPort,
    PortGroupId::Spaces,       PortGroupId::RoundResults, PortGroupId::Value,
    PortGroupId::RegionWrites,
};

// The start of a group is a constant for a kind without conditional groups: the table says so at
// compile time, and the loop's first group moves with its form.
static_assert(
    camel::runtime::portRangeOf(
        GCNodeKind::Call, PortGroupId::Callee, 3, 5, camel::runtime::PortShape{})
        .first == 0);
static_assert(
    camel::runtime::portRangeOf(
        GCNodeKind::Call, PortGroupId::ContextArgs, 3, 5, camel::runtime::PortShape{})
        .first == 1);
static_assert(
    camel::runtime::portRangeOf(
        GCNodeKind::Call, PortGroupId::ContextArgs, 3, 5, camel::runtime::PortShape{})
        .count == 4);
static_assert(
    camel::runtime::portRangeOf(
        GCNodeKind::Loop,
        PortGroupId::InitialState,
        3,
        3,
        camel::runtime::PortShape::ofLoop(camel::core::LoopKind::For))
        .first == 1);
static_assert(
    camel::runtime::portRangeOf(
        GCNodeKind::Loop,
        PortGroupId::InitialState,
        3,
        3,
        camel::runtime::PortShape::ofLoop(camel::core::LoopKind::While))
        .first == 0);

/// How much of each run the groups of `ref` cover, laid end to end as the table says.
struct Cover {
    size_t norm   = 0;
    size_t with   = 0;
    size_t groups = 0;
    bool consecutive = true;
};

template <typename Reader>
Cover coverOf(const Reader &reader, camel::runtime::gc_node_ref_t ref, std::span<const camel::runtime::gc_node_ref_t> norm,
              std::span<const camel::runtime::gc_node_ref_t> with) {
    Cover cover;
    for (const PortGroupId group : kAllGroups) {
        const auto ports = camel::runtime::portsOf(reader, ref, group);
        if (ports.empty()) {
            continue;
        }
        ++cover.groups;
        const bool inNorm = ports.data() >= norm.data() && ports.data() + ports.size() <= norm.data() + norm.size();
        if (inNorm) {
            if (ports.data() != norm.data() + cover.norm) {
                cover.consecutive = false;
            }
            cover.norm += ports.size();
        } else {
            if (ports.data() != with.data() + cover.with) {
                cover.consecutive = false;
            }
            cover.with += ports.size();
        }
    }
    return cover;
}

} // namespace

const camel::runtime::Program *
NodePortsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->graphs().empty()) {
        return program;
    }
    size_t nodes      = 0;
    size_t groups     = 0;
    size_t mismatches = 0;
    std::map<std::string, std::pair<size_t, size_t>> perKind;
    const auto all = program->graphs();
    for (size_t g = 0; g < all.size(); ++g) {
        const camel::runtime::GCGraph *graph = all[g];
        if (graph == nullptr) {
            continue;
        }
        // The draft of the same graph, to say the two representations answer the same groups.
        const std::unique_ptr<camel::runtime::GraphDraft> decoded = camel::runtime::GraphDraft::decode(*program, graph);
        const camel::runtime::GraphDraft &draft = *decoded;
        for (camel::runtime::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const camel::runtime::GCNode *node = graph->node(ref);
            if (node == nullptr || node->kind == GCNodeKind::Dead || node->kind == GCNodeKind::Dref) {
                continue;
            }
            ++nodes;
            const auto norm = graph->normInputsOf(ref);
            const auto with = graph->withInputsOf(ref);
            const Cover cover = coverOf(*graph, ref, norm, with);
            groups += cover.groups;
            auto &entry = perKind[std::string(camel::runtime::nodeKindName(node->kind))];
            ++entry.first;
            entry.second += cover.groups;
            const bool declared = !camel::runtime::kindInfo(node->kind).declared().empty();
            // A kind with no declaration has no inputs to cover (DATA, PORT); every other node's
            // groups must be consecutive and cover both runs.
            const bool covers = cover.consecutive && cover.norm == norm.size() && cover.with == with.size();
            if (declared && !covers) {
                ++mismatches;
                os << "[NP] mismatch graph=" << g << " ref=" << ref
                   << " kind=" << camel::runtime::nodeKindName(node->kind)
                   << " norm=" << cover.norm << "/" << norm.size() << " with=" << cover.with << "/"
                   << with.size() << "\n";
                continue;
            }
            const Cover fromDraft = coverOf(draft, ref, draft.normInputsOf(ref), draft.withInputsOf(ref));
            if (fromDraft.norm != cover.norm || fromDraft.with != cover.with ||
                fromDraft.groups != cover.groups) {
                ++mismatches;
                os << "[NP] mismatch graph=" << g << " ref=" << ref << " draft differs\n";
            }
        }
    }
    for (const auto &[name, counts] : perKind) {
        os << "[NP] kind=" << name << " nodes=" << counts.first << " groups=" << counts.second << "\n";
    }
    os << "[NP] agree=" << (mismatches == 0 ? 1 : 0) << " nodes=" << nodes << " groups=" << groups
       << " mismatches=" << mismatches << "\n";
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

const PassKernel nodePortsKernel(kNodePortsTestPass, makePass<NodePortsTestPass>());

} // namespace
