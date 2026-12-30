// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pass of oper_shape.h: one line per form the program uses, in sorted order, then one count per
 * form -- the number of nodes that named it -- and nothing else about the program.
 *
 * The shape lines are a *set* and not a count, so a graph this pass does not own (a library's, or a
 * node an unrelated edit adds) contributes no line of its own, and the same program read twice
 * prints the same lines in the same order. The counts are the half the set cannot answer: two
 * writings of one operator make one line, so a program that stopped writing one of them leaves the
 * set unchanged, and a reading that has to hold both writings of an operator in place counts the
 * nodes that named it.
 *
 * Before those lines it prints the shape registry's own answers (`[SHAPE_REGISTRY]`), once: the
 * statement of a shape, the shape read back off the record, the refusal a completed record gives a
 * second, different statement, and whether the load published the shapes the kernel stated. That
 * half is about the registry and not about the program, so it reads the same for every case, and it
 * is here because the registry's only reader in the tree is this question ("which of the six does
 * this node perform").
 */

#include "camel/passes/test/oper_shape.h"

#include "camel/execute/pass/registration.h"
#include "camel/execute/shaped_operators.h"
#include "camel/runtime/graph.h"

#include <format>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include "camel/core/operator_names.h"
#include "camel/runtime/program.h"

namespace {

using namespace camel::runtime;

/// The word a reading prints for a shape. `shapeName` (shaped_operators.h) is a back end's dump and
/// spells the node kind ("CAST"); this names the operation, which is what the two forms are being
/// compared by.
const char *shapeText(camel::execute::OperShape shape) {
    switch (shape) {
    case camel::execute::OperShape::Conversion:
        return "conversion";
    case camel::execute::OperShape::Clone:
        return "clone";
    case camel::execute::OperShape::Construction:
        return "construction";
    case camel::execute::OperShape::Access:
        return "access";
    case camel::execute::OperShape::Entering:
        return "entering";
    case camel::execute::OperShape::Refining:
        return "refining";
    case camel::execute::OperShape::LastElement:
        return "last_element";
    case camel::execute::OperShape::LengthOnly:
        return "length_only";
    case camel::execute::OperShape::Emptiness:
        return "emptiness";
    case camel::execute::OperShape::None:
        break;
    }
    return "none";
}

/// The form of an OPER node, when it calls one of the four operations. The shape is the one the
/// operator's record states, asked by the operator the node names: a name table here would be a
/// second reading of the registrations that state the shapes.
std::string operFormOf(const GCGraph &graph, gc_node_ref_t ref, const GCNode *node) {
    if (!node->hasPayload()) {
        return {};
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
    if (body == nullptr) {
        return {};
    }
    if (camel::runtime::shapeOfOperator(body->oper) == camel::execute::OperShape::None) {
        return {};
    }
    return std::format("oper={}", body->uri());
}

/// The shape registry's own answers, printed once per run: `declareShape` states a shape at a URI,
/// `shapeOfOperator` reads it back off the record, and a record that is completed refuses a second,
/// different statement and keeps the one it published. The URI is this test's own, because a test
/// may state a shape only where nothing a program can call is affected: a shape stated at one of
/// the four would change what every later reader of a graph is told about it.
///
/// The last answer is the one the three above cannot give: they complete this test's own record by
/// hand, so they hold whether or not any load ever publishes one. `:op/fill` is stated by the
/// kernel where it registers the operator, and the module's load publishes it, so a reader can ask
/// whether that record is published and get the answer the guard works off -- an unpublished one
/// still takes a statement, and the shape of the four operators would then be whatever was
/// registered last.
void checkShapeRegistry(std::ostream &os) {
    using camel::core::OperId;
    using camel::core::OperatorTable;
    using camel::ops::OperShape;
    using camel::ops::Registry;

    OperatorTable &table = OperatorTable::instance();
    const auto report    = [&os](std::string_view what, bool ok) {
        os << "[SHAPE_REGISTRY] " << what << ' ' << (ok ? "ok" : "not ok") << "\n";
    };

    // This test's own record name: a test may state a shape only where nothing a program can call is
    // affected, and no operator of the table holds this name.
    constexpr std::string_view kShapeRegistryPath = "test/shape_registry";
    const std::string uri = camel::core::coreOperatorUri(kShapeRegistryPath);
    const OperId oper              = table.intern(uri);
    // A record nobody stated a shape at answers None, and so does an operator that is no operator:
    // the four are stated where they are registered, and the default is the statement's absence.
    report(
        "unstated_is_none",
        camel::runtime::shapeOfOperator(oper) == OperShape::None &&
            camel::runtime::shapeOfOperator(camel::core::kNoOper) == OperShape::None);
    // Before the record is completed a later statement stands (the bare-value convention of the
    // registration API), and the reader of the table's id and the record's own id answer together.
    table.declareShape(uri, OperShape::Construction);
    const bool stated = camel::runtime::shapeOfOperator(oper) == OperShape::Construction;
    table.declareShape(uri, OperShape::Clone);
    const camel::ops::Record *record = table.recordOf(oper);
    report(
        "declareShape",
        stated && record != nullptr && record->shape == OperShape::Clone &&
            camel::runtime::shapeOfOperator(oper) == OperShape::Clone);
    // A completed record is never changed again: the statement it already holds is a repetition,
    // and a different one is refused with both shapes named.
    Registry &registry = Registry::instance();
    registry.complete(registry.intern(uri));
    bool repetition = true;
    try {
        table.declareShape(uri, OperShape::Clone);
    } catch (const std::exception &) {
        repetition = false;
    }
    std::string refusal;
    // The refusal carries the operator, the item and both values apart from its sentence: the load
    // that catches it builds the catalog's `SemanticDiag::OperatorShapeConflict` out of the fields,
    // so they have to be the values the sentence names and not a second reading of the text.
    std::string conflictOper;
    std::string conflictItem;
    std::string conflictPublished;
    std::string conflictStated;
    try {
        table.declareShape(uri, OperShape::Access);
    } catch (const camel::ops::ShapeConflict &conflict) {
        refusal           = conflict.what();
        conflictOper      = conflict.oper;
        conflictItem      = conflict.item;
        conflictPublished = conflict.published;
        conflictStated    = conflict.stated;
    } catch (const std::invalid_argument &error) {
        refusal = error.what();
    }
    report(
        "completed_refuses_a_second_shape",
        repetition && refusal.find("is completed as \"COPY\"") != std::string::npos &&
            refusal.find("says \"ACCS\"") != std::string::npos &&
            camel::runtime::shapeOfOperator(oper) == OperShape::Clone);
    // The same refusal, read apart from its sentence. The item is `shape` and not the subscript
    // form's refusal, which is written the same way for the other item of the record.
    report(
        "a_conflict_names_its_item_and_two_values",
        conflictOper == uri && conflictItem == "shape" && conflictPublished == "COPY" &&
            conflictStated == "ACCS");
    // The four operations' shapes are stated where the kernel registers them, and the load that
    // stated them publishes the records: the reader that would have been handed an answer still
    // open to change is handed a fixed one. `:op/fill` is the one this asserted above as a
    // construction, so the answer below is that shape read off a published record.
    const std::optional<OperId> fill = Registry::instance().lookup(camel::core::kFillOperatorUri);
    report(
        "a_stated_shape_is_published",
        fill.has_value() && Registry::instance().isCompleted(*fill) &&
            camel::runtime::shapeOfOperator(*fill) == OperShape::Construction);
}

} // namespace

const Function *OperShapeTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    checkShapeRegistry(os);
    std::set<std::string> lines;
    // The form of each writing, and how many nodes named it: `form` is the operator's own name, so
    // the two writings of one operation land in the same entry, which is what the count line is for.
    std::map<std::string, int> writings;
    for (auto *graph : program->graphs()) {
        if (!graph->hasNodePayload()) {
            continue;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode *node = *it;
            if (node == nullptr) {
                continue;
            }
            const gc_node_ref_t ref = it.ref();
            std::string form;
            if (node->kind == GCNodeKind::Oper) {
                form = operFormOf(*graph, ref, node);
            }
            if (form.empty()) {
                continue;
            }
            lines.insert(
                std::format(
                    "[OPER_SHAPE] {} shape={}",
                    form,
                    shapeText(camel::execute::shapeOfOperation(*graph, ref))));
            ++writings[form];
        }
    }
    for (const std::string &line : lines) {
        os << line << "\n";
    }
    // The count of each form, after the shapes and in the same order the form names sort in: a
    // program that writes one operation two ways answers one shape line and `nodes=2` here, so a
    // writing that stopped building the operator is a reading and not an assumption.
    for (const auto &[form, count] : writings) {
        os << std::format("[OPER_SHAPE_COUNT] {} nodes={}\n", form, count);
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(operShapeKernel, kOperShapeTestPass, camel::execute::makePass<OperShapeTestPass>());

