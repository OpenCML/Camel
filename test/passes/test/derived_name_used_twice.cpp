// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A graph a transform derives from a source graph is named after the source, and its name comes
 * from a name the source wrote; `std::cml` prints it as a named function and accepts a program
 * that holds its value more than once. This pass makes such a graph (`jvp_of_f`) as a copy of a
 * function `f` the program declares, and hands the two function values of `f` the program holds
 * (`use(f)` twice) values of the derived graph instead.
 *
 * The reading is `uses=`, the number of function values it retargeted. A derived graph whose name
 * did not come from its source would be a lambda to the printer, and a lambda held as more than
 * one function value is refused.
 */

#include "camel/passes/test/derived_name_used_twice.h"

#include "camel/core/context/context.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"

#include <format>
#include <ostream>
#include <string_view>
#include <vector>

using namespace camel::runtime;
using camel::core::rtdata::fromSlot;
using camel::core::type::TupleType;
using camel::core::type::TypeCode;

namespace {

const GCGraph *functionOf(const Program *program, std::string_view name) {
    for (const GCGraph *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == name) {
            return graph;
        }
    }
    return nullptr;
}

/// The graph `node` holds as a function value, or null when the node holds no function value.
const GCGraph *functionValueOf(const GraphDraft &draft, gc_node_ref_t node) {
    const DraftNodeHeader *header = draft.header(node);
    if (header == nullptr || header->kind != GCNodeKind::Data || header->dataType == nullptr ||
        header->dataType->code() != TypeCode::Function || header->dataIndex >= 0) {
        return nullptr;
    }
    const ::Function *function =
        fromSlot<::Function *>(draft.staticSlots()[static_cast<size_t>(-header->dataIndex)]);
    return function != nullptr ? function->graph() : nullptr;
}

/// The function values of `target` a graph holds, in node order.
std::vector<gc_node_ref_t> valuesOf(const GraphDraft &draft, const GCGraph *target) {
    std::vector<gc_node_ref_t> values;
    for (gc_node_ref_t node = 0; node < draft.nodeSlotCount(); ++node) {
        if (draft.alive(node) && functionValueOf(draft, node) == target) {
            values.push_back(node);
        }
    }
    return values;
}

} // namespace

const Function *DerivedNameUsedTwiceTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    const GCGraph *source    = functionOf(program, "f");
    const GCGraph *mainGraph = functionOf(program, "main");
    if (source == nullptr || source->funcType() == nullptr || mainGraph == nullptr ||
        mainGraph->funcType() == nullptr) {
        os << "[DERIVED_NAME_USED_TWICE] uses=0\n";
        return passResultFunction(program);
    }
    GraphBuildSession session(context_, program);
    // `main` first: the first member reserved is the program's root, and the value the pass hands
    // back is the function over that root.
    GraphTransaction &mainTx = session.open(*mainGraph);
    const GraphId mainId     = mainTx.id();
    const TupleType *noClosure = TupleType::create();
    // A copy of `f`, named as derived from it, holding the source's body.
    const GraphId made = session.declareDerived(*source, "jvp_of_", "", source->funcType());
    {
        GraphTransaction &madeTx = session.create(made);
        (void)cloneRuntimeGraphWhole(madeTx, source);
    }
    const std::vector<gc_node_ref_t> uses = valuesOf(mainTx.graph(), source);
    for (gc_node_ref_t value : uses) {
        const gc_node_ref_t next = session.ruleGroup().materializeFunctionValue(
            mainId, made, source->funcType(), noClosure);
        mainTx.replace(value, next);
    }
    const Program *next = session.commit();
    // The group's encode marks each member graph it made (`bindOwn`) but leaves the program's
    // record that a commit made them unset, and the pass boundary reads that record before the
    // flags: a program the pass hands back carries it, since the graphs it adds are this pass's.
    ProgramGraphHold(*next).recordMadeCommit();
    os << std::format("[DERIVED_NAME_USED_TWICE] uses={}\n", uses.size());
    return passResultFunction(next);
}

namespace {

using camel::execute::makePass;

} // namespace
CAMEL_PASS_KERNEL(
    derivedNameUsedTwiceKernel, kDerivedNameUsedTwiceTestPass,
    camel::execute::makePass<DerivedNameUsedTwiceTestPass>());
