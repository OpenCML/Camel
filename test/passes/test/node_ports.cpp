// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: the port groups of the node-kind table against the inputs the graphs really have.
 *
 * `graph/node_kind_table.h` declares, per kind of the view, the groups a node's two input runs fall
 * into. This pass reads every graph of the program through the view (`camel::graph::GraphView`)
 * and checks the declaration against each node the view has: the groups of a run, taken in order,
 * tile the run exactly -- the spans `portsOf` hands out are consecutive, each begins where the one
 * before ended, and together they are the whole run.
 *
 *   [NP] kind=K nodes=N groups=G
 *        one line per kind the program has: how many nodes were checked and how many groups each
 *        was split into, so that a kind the walk never reached is visible as absent.
 *   [NP] agree=1 nodes=N groups=G mismatches=M
 *        every node's groups tile its runs. Counts are printed so that a run that compared nothing
 *        cannot pass as agreement.
 *   [NP] mismatch graph=G ref=R kind=K norm=C/L with=C/L
 *        one node whose groups do not cover its runs.
 */

#include "camel/passes/test/node_ports.h"

#include "camel/execute/pass/registration.h"
#include "camel/graph/oper_shape.h"
#include "camel/graph/callee_graph_of.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/program.h"
#include "graph/node_kind_table.h"

#include <map>
#include <string>

using camel::graph::NodeKind;
using camel::graph::NodeRef;
using camel::graph::PortGroup;
using camel::graph::PortGroupId;
using camel::graph::PortShape;

namespace {

constexpr PortGroupId kAllGroups[] = {
    PortGroupId::Args,         PortGroupId::ContextArgs, PortGroupId::Callee,
    PortGroupId::Selector,     PortGroupId::ArmResults,  PortGroupId::CaseValues,
    PortGroupId::Iterable,
    PortGroupId::InitialState, PortGroupId::BodyResult,  PortGroupId::CondResult,
    PortGroupId::RoundPort,    PortGroupId::Spaces,      PortGroupId::RoundResults,
    PortGroupId::Value,        PortGroupId::RegionWrites,
};

// The start of a group is a constant for a kind without conditional groups: the table says so at
// compile time, and the loop's first group moves with its form.
static_assert(camel::graph::portRangeOf(NodeKind::Call, PortGroupId::Callee, 3, 5, PortShape{}).first == 0);
static_assert(
    camel::graph::portRangeOf(NodeKind::Call, PortGroupId::ContextArgs, 3, 5, PortShape{}).first ==
    1);
static_assert(
    camel::graph::portRangeOf(NodeKind::Call, PortGroupId::ContextArgs, 3, 5, PortShape{}).count ==
    4);
static_assert(
    camel::graph::portRangeOf(
        NodeKind::Loop,
        PortGroupId::InitialState,
        3,
        3,
        PortShape::ofLoop(camel::core::LoopKind::For))
        .first == 1);
static_assert(
    camel::graph::portRangeOf(
        NodeKind::Loop,
        PortGroupId::InitialState,
        3,
        3,
        PortShape::ofLoop(camel::core::LoopKind::While))
        .first == 0);

/// How much of each run the groups of a node cover, laid end to end as the table says.
struct Cover {
    size_t norm      = 0;
    size_t with      = 0;
    size_t groups    = 0;
    bool consecutive = true;
};

Cover coverOf(const camel::graph::GraphView &view, NodeRef ref) {
    const std::span<const NodeRef> norm = view.inputs(ref, PortGroup::Normal);
    const std::span<const NodeRef> with = view.inputs(ref, PortGroup::Context);
    Cover cover;
    for (const PortGroupId group : kAllGroups) {
        const std::span<const NodeRef> ports = camel::graph::portsOf(view, ref, group);
        if (ports.empty()) {
            continue;
        }
        ++cover.groups;
        const bool inNorm = ports.data() >= norm.data() &&
                            ports.data() + ports.size() <= norm.data() + norm.size();
        if (inNorm) {
            cover.consecutive = cover.consecutive && ports.data() == norm.data() + cover.norm;
            cover.norm += ports.size();
        } else {
            cover.consecutive = cover.consecutive && ports.data() == with.data() + cover.with;
            cover.with += ports.size();
        }
    }
    return cover;
}

} // namespace

const Function *NodePortsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->graphs().empty()) {
        return passResultFunction(program);
    }
    const camel::graph::CalleeGraphOf calleeGraphOf =
        [program](camel::runtime::GraphId id) -> const camel::graph::Graph * {
        return program->graph(id);
    };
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
        const camel::graph::FrozenGraphAdapter view(*graph, calleeGraphOf);
        for (camel::runtime::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const camel::runtime::GCNode *stored = graph->node(ref);
            if (stored == nullptr || !view.contains(ref)) {
                continue;
            }
            ++nodes;
            const Cover cover = coverOf(view, ref);
            groups += cover.groups;
            auto &entry = perKind[std::string(camel::runtime::storedKindName(stored->kind))];
            ++entry.first;
            entry.second += cover.groups;
            // A kind with no declaration has no inputs to cover (DATA, PORT); every other node's
            // groups must be consecutive and cover both runs.
            const bool declared =
                !camel::graph::kindInfo(view.kindOf(ref)).declared().empty();
            const size_t normLength = view.inputs(ref, PortGroup::Normal).size();
            const size_t withLength = view.inputs(ref, PortGroup::Context).size();
            if (declared &&
                !(cover.consecutive && cover.norm == normLength && cover.with == withLength)) {
                ++mismatches;
                os << "[NP] mismatch graph=" << g << " ref=" << ref
                   << " kind=" << camel::runtime::storedKindName(stored->kind)
                   << " norm=" << cover.norm << "/" << normLength << " with=" << cover.with << "/"
                   << withLength << "\n";
            }
        }
    }
    for (const auto &[name, counts] : perKind) {
        os << "[NP] kind=" << name << " nodes=" << counts.first << " groups=" << counts.second
           << "\n";
    }
    os << "[NP] agree=" << (mismatches == 0 ? 1 : 0) << " nodes=" << nodes << " groups=" << groups
       << " mismatches=" << mismatches << "\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(nodePortsKernel, kNodePortsTestPass, camel::execute::makePass<NodePortsTestPass>());

