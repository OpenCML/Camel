// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness of the edit record: one edit through each entry, and what the record says about it.
 *
 * A graph is built here and edited here, because no program in the corpus can see a region, a
 * notification or a tier: they are facts about the session editing the graph, not about what the
 * program computes (`std::gir` and `std::stats` print the same document either way). So this case
 * asks the interface directly, and its acceptance is the reverse verification -- with the
 * notification in `GraphDraft::recordEdit` commented out, `notified` falls to 0 against a record
 * that still says what it made, and the line stops matching.
 *
 * Two drafts are read in one run, one per entry, so that neither can pass on an interface that does
 * only one of them:
 *
 *   * the low-level entry (a node made, an operand added) followed by the high-level one (an
 *     `erase`): the record must name both kinds, the region they changed, and every notification;
 *   * a draft whose only record is one named `replace`: that kind owes the effect and order
 *     questions neither, and that is the tier -- the one part of this case the record changes
 *     without a graph changing.
 */

#include "camel/passes/test/edit_record.h"

#include "../../compile/src/gir/builder_support.h"

#include "camel/core/source/manager.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/operator_names.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph_txn.h"

#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace camel::compile::gir;

namespace {

/// The record of where an origin comes from, for a test that builds graphs of its own: a test
/// compiles nothing, so the record it needs is one it keeps itself.
camel::source::SourceContext &testSources() {
    static camel::source::SourceContext sources;
    return sources;
}


void say(std::ostream &os, std::string_view line) { os << "[EDIT_RECORD] " << line << "\n"; }

/// A listener that only counts: the interface's own promise is that it is called once per edit, so
/// counting is the reading.
class CountingListener final : public camel::runtime::EditListener {
  public:
    void onEditRecorded(camel::runtime::EditKind /*kind*/, std::span<const uint32_t> /*regions*/)
        override {
        ++calls_;
    }

    size_t calls() const { return calls_; }

  private:
    size_t calls_ = 0;
};

/// The kinds the record names, in the order they were first used, as one word a plan can read.
std::string kindsOf(const camel::runtime::GraphDraft &draft) {
    std::string names;
    for (const camel::runtime::EditNote &note : draft.editNotes()) {
        const std::string_view name = camel::runtime::editKindName(note.kind);
        if (names.find(name) != std::string::npos) {
            continue;
        }
        if (!names.empty()) {
            names += ",";
        }
        names += name;
    }
    return names;
}

/// The regions the record names, in the order the plan reads them: `0`, or `0|4`.
std::string regionsOf(const camel::runtime::GraphDraft &draft) {
    std::string text;
    for (uint32_t region : draft.editedRegions()) {
        if (!text.empty()) {
            text += "|";
        }
        text += std::to_string(region);
    }
    return text;
}

} // namespace

const camel::runtime::Program *
EditRecordTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    DraftOwners owners;
    const auto make = [&owners]() {
        return std::make_shared<DraftGraphBuilder>(camel::runtime::GraphTransaction::open(
            static_cast<camel::runtime::GraphId>(1),
            camel::core::type::FunctionType::create()), testSources(), owners);
    };

    // ---- both entries on one draft -----------------------------------------------------------
    compile_graph_ptr_t builder = make();
    auto &draft                 = builder->edit();
    CountingListener listener;
    draft.addEditListener(&listener);

    // The low-level entry: a node made, then an operand added to an existing node.
    const node_handle_t erased  = builder->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const node_handle_t operand = builder->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const camel::runtime::gc_node_ref_t erasedId  = nodeIdOf(erased);
    const camel::runtime::gc_node_ref_t operandId = nodeIdOf(operand);
    const camel::runtime::gc_node_ref_t reads[1]  = {operandId};
    draft.setNormInputs(erasedId, reads);

    // The high-level entry: the same graph, one named `erase`. What it changes in place is that
    // edit's, and it records once, when it closes.
    const size_t beforeErase      = draft.editNotes().size();
    const size_t callsBeforeErase = listener.calls();
    {
        const camel::runtime::GraphDraft::NamedEdit named(draft, camel::runtime::EditKind::Erase);
        draft.eraseNode(erasedId);
    }
    const bool erasedAlive                 = draft.alive(erasedId);
    const size_t namedNotes                = draft.editNotes().size() - beforeErase;
    const size_t namedCalls                = listener.calls() - callsBeforeErase;
    const camel::runtime::EditTier lowTier = draft.editTier();
    draft.removeEditListener(&listener);

    const size_t notified = listener.calls();
    const size_t notes    = draft.editNotes().size();
    say(os,
        std::format(
            "kinds={} regions={} notified={} notes={} same={} named_calls={} named_notes={} "
            "tier_effects={} tier_order={} alive_after_erase={}",
            kindsOf(draft),
            regionsOf(draft),
            notified,
            notes,
            notified == notes ? 1 : 0,
            namedCalls,
            namedNotes,
            lowTier.effects ? 1 : 0,
            lowTier.order ? 1 : 0,
            erasedAlive ? 1 : 0));

    // ---- the tier of a record that names one named edit and nothing else -----------------------
    // No graph is built for this one: the question is what the record says about one edit, and an
    // edit that changed no region is still an edit of its kind -- the count the tier reads is the
    // kinds', not the notes'. That is also why this is a control and not a repeat: the draft above
    // recorded the low-level entry too, so its tier owes both questions.
    compile_graph_ptr_t namedOnly = make();
    auto &second                  = namedOnly->edit();
    CountingListener secondListener;
    second.addEditListener(&secondListener);
    {
        const camel::runtime::GraphDraft::NamedEdit named(
            second,
            camel::runtime::EditKind::Replace);
    }
    const bool namedKindRecorded             = second.editedWith(camel::runtime::EditKind::Replace);
    const camel::runtime::EditTier namedTier = second.editTier();
    const size_t namedOnlyCalls              = secondListener.calls();
    const size_t namedOnlyEdits              = second.editCount();
    const std::string namedRegions           = regionsOf(second);
    second.removeEditListener(&secondListener);
    say(os,
        std::format(
            "named_kind_recorded={} named_regions={} named_calls={} named_edits={} "
            "named_tier_effects={} named_tier_order={}",
            namedKindRecorded ? 1 : 0,
            namedRegions.empty() ? "none" : namedRegions,
            namedOnlyCalls,
            namedOnlyEdits,
            namedTier.effects ? 1 : 0,
            namedTier.order ? 1 : 0));

    // ---- the four kinds the graph module's operators name, one draft each ---------------------
    // A row of the table is a claim about what an edit can have broken, so each named edit is read
    // alone: a draft that holds one `inline` and nothing else owes both questions, one that holds
    // one `outline` owes the order question and not the effect one (it moves a pure group out and
    // leaves no access behind), and one that holds one `eval` owes neither (a constant carries no
    // access and orders nothing). The kinds are read from the record and not from the constructor
    // argument, so a close that recorded another kind would show here.
    const auto tierOfOne = [&](camel::runtime::EditKind kind) {
        compile_graph_ptr_t one   = make();
        auto &only                = one->edit();
        CountingListener counting;
        only.addEditListener(&counting);
        {
            const camel::runtime::GraphDraft::NamedEdit named(only, kind);
        }
        struct Reading {
            bool recorded;
            bool effects;
            bool order;
            size_t notes;
            size_t calls;
        };
        // The kind is read back through `editedWith` and not through the notes: an edit whose
        // primitives touched no region records no entry (`GraphDraft::recordEdit`), and the kind is
        // still in the record -- that is what the bit is for (`editKinds_`).
        const Reading reading{
            .recorded = only.editedWith(kind),
            .effects  = only.editTier().effects,
            .order    = only.editTier().order,
            .notes    = only.editNotes().size(),
            .calls    = counting.calls()};
        only.removeEditListener(&counting);
        return reading;
    };
    const auto inlineReading  = tierOfOne(camel::runtime::EditKind::Inline);
    const auto outlineReading = tierOfOne(camel::runtime::EditKind::Outline);
    const auto evalReading    = tierOfOne(camel::runtime::EditKind::Eval);
    say(os,
        std::format(
            "one_of_each inline={},{},{},{},{} outline={},{},{},{},{} eval={},{},{},{},{}",
            inlineReading.recorded ? 1 : 0,
            inlineReading.effects ? 1 : 0,
            inlineReading.order ? 1 : 0,
            inlineReading.notes,
            inlineReading.calls,
            outlineReading.recorded ? 1 : 0,
            outlineReading.effects ? 1 : 0,
            outlineReading.order ? 1 : 0,
            outlineReading.notes,
            outlineReading.calls,
            evalReading.recorded ? 1 : 0,
            evalReading.effects ? 1 : 0,
            evalReading.order ? 1 : 0,
            evalReading.notes,
            evalReading.calls));

    // ---- what a named edit is for: one batch of primitive writes, recorded once ----------------
    // The same writes on two drafts, both through the low-level entry. Without a named edit the
    // record keeps one note per primitive; with one it keeps a single edit. That ratio is why the
    // batch writes -- a region copied out, a graph rebuilt -- open a named edit at all, and reading
    // it here means a boundary that stops covering its batch shows up as a number and not as a
    // paragraph. The writes are nodes made through the builder, which is what those batches do.
    constexpr size_t kBatch      = 8;
    compile_graph_ptr_t rawBatch = make();
    for (size_t i = 0; i < kBatch; ++i) {
        rawBatch->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    }
    const size_t rawBatchRecords = rawBatch->edit().editCount();

    compile_graph_ptr_t namedBatch = make();
    {
        const camel::runtime::GraphDraft::NamedEdit named(
            namedBatch->edit(),
            camel::runtime::EditKind::LowLevel);
        for (size_t i = 0; i < kBatch; ++i) {
            namedBatch->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
        }
    }
    const size_t namedBatchRecords = namedBatch->edit().editCount();
    say(os,
        std::format(
            "batch_writes={} records_raw={} records_named={}",
            kBatch,
            rawBatchRecords,
            namedBatchRecords));

    // ---- 8.1's region face: one place, and a place together with its ancestor
    // -------------------- `editedRegions` is what a publish check walks from, so the two readings
    // it can give are worth printing as counts and region numbers rather than as a yes/no: an edit
    // that touched one place answers for that region, and one that touched a region and its
    // ancestor answers for both in one ascending union. The kinds are printed beside them because
    // the tier is read off the kinds and the region answer is read off the notes -- an edit can owe
    // a question and touch one place.
    compile_graph_ptr_t onePlace = make();
    auto &onePlaceDraft          = onePlace->edit();
    const node_handle_t onlyNode =
        onePlace->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const camel::runtime::gc_node_ref_t onlyNodeId = nodeIdOf(onlyNode);
    const size_t beforeOnePlace                    = onePlaceDraft.editCount();
    {
        const camel::runtime::GraphDraft::NamedEdit one(
            onePlaceDraft,
            camel::runtime::EditKind::LowLevel);
        const camel::runtime::gc_node_ref_t reads[1] = {onlyNodeId};
        onePlaceDraft.setNormInputs(onlyNodeId, reads);
    }
    say(os,
        std::format(
            "one_place records={} regions={} kinds={} tier={},{}",
            onePlaceDraft.editCount() - beforeOnePlace,
            regionsOf(onePlaceDraft),
            kindsOf(onePlaceDraft),
            onePlaceDraft.editTier().effects ? 1 : 0,
            onePlaceDraft.editTier().order ? 1 : 0));

    // A draft with a block region under the body, and one edit that touches a node of the body and
    // a node of the block: the record keeps both, and the block's parent is the body the check
    // walks to, so an edit that touched only the block still answers for the body it stands in.
    compile_graph_ptr_t ancestor = make();
    auto &ancestorDraft          = ancestor->edit();
    const node_handle_t bodyNode =
        ancestor->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const node_handle_t blockNode =
        ancestor->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const camel::runtime::gc_node_ref_t bodyNodeId  = nodeIdOf(bodyNode);
    const camel::runtime::gc_node_ref_t blockNodeId = nodeIdOf(blockNode);
    const uint32_t block = ancestorDraft.addRegion(camel::runtime::GCRegionKind::Block, 0);
    ancestorDraft.setNodeRegion(blockNodeId, block);
    const size_t beforeAncestor = ancestorDraft.editCount();
    {
        const camel::runtime::GraphDraft::NamedEdit both(
            ancestorDraft,
            camel::runtime::EditKind::Replace);
        const camel::runtime::gc_node_ref_t reads[1] = {bodyNodeId};
        ancestorDraft.setNormInputs(blockNodeId, reads);
        const camel::runtime::gc_node_ref_t reads2[1] = {blockNodeId};
        ancestorDraft.setNormInputs(bodyNodeId, reads2);
    }
    say(os,
        std::format(
            "touches_ancestor records={} regions={} notes={} block={} kinds={}",
            ancestorDraft.editCount() - beforeAncestor,
            regionsOf(ancestorDraft),
            ancestorDraft.editNotes().size(),
            block,
            kindsOf(ancestorDraft)));
    // ---- the rewrite record: the value an edit moved, at both ends -------------------------------
    // `replaceAllValueUses` is the operation a rewrite uses to hand one value's reads to another
    // node; the record names the pair without the pass saying so, which is what makes the record
    // the interface's rather than the engine's (provenance design 2). The control is the second
    // draft: it is edited but moves no value, so it answers none -- the record follows the
    // operation and not the draft's existence.
    compile_graph_ptr_t moved  = make();
    auto &movedDraft           = moved->edit();
    const node_handle_t oldValue =
        moved->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const node_handle_t newValue =
        moved->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const node_handle_t valueUser =
        moved->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const camel::runtime::gc_node_ref_t oldValueId = nodeIdOf(oldValue);
    const camel::runtime::gc_node_ref_t newValueId = nodeIdOf(newValue);
    const camel::runtime::gc_node_ref_t valueUserId = nodeIdOf(valueUser);
    const camel::runtime::gc_node_ref_t readsOld[1] = {oldValueId};
    movedDraft.setNormInputs(valueUserId, readsOld);
    movedDraft.replaceAllValueUses(oldValueId, newValueId);
    const auto movedPairs        = movedDraft.valueMoves();
    const bool movedFromIsOld    = movedPairs.size() == 1 && movedPairs[0].from == oldValueId;
    const bool movedToIsNew      = movedPairs.size() == 1 && movedPairs[0].to == newValueId;
    // The other end of the same record: an erase says no node carries the value any more, which is
    // the "no longer computed" answer and not "not computed yet" (provenance design 3).
    movedDraft.eraseNode(newValueId);
    const auto afterErase        = movedDraft.valueMoves();
    const bool eraseIsNoted      = afterErase.size() == 2 && afterErase[1].from == newValueId &&
                                   afterErase[1].to == camel::runtime::kInvalidNodeRef;
    compile_graph_ptr_t unmoved = make();
    const node_handle_t loneNode =
        unmoved->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const camel::runtime::gc_node_ref_t loneId = nodeIdOf(loneNode);
    const camel::runtime::gc_node_ref_t readsLone[1] = {loneId};
    unmoved->edit().setNormInputs(loneId, readsLone);
    say(os,
        std::format(
            "value_moves={} from_is_old={} to_is_new={} erase_noted={} unmoved={}",
            movedPairs.size(),
            movedFromIsOld ? 1 : 0,
            movedToIsNew ? 1 : 0,
            eraseIsNoted ? 1 : 0,
            unmoved->edit().valueMoveCount()));
    // ---- the record a pass chain left ------------------------------------------------------------
    // Every graph of the program is one version some chain committed, and each carries the moves
    // the edits that made it made. A chain whose edits went round the interface leaves none; the
    // plan runs this pass after `std::opt`, so this line is that chain's record.
    size_t graphs            = 0;
    size_t graphsWithMoves   = 0;
    size_t movesInChain      = 0;
    size_t graphsWithPass    = 0;
    bool sawOpt              = false;
    bool sawInline           = false;
    std::string firstPass;
    size_t maxInputs        = 0;
    size_t maxNormInputs    = 0;
    for (const camel::runtime::GCGraph *graph : program->graphs()) {
        ++graphs;
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const size_t normInputs = graph->normInputsOf(it.ref()).size();
            if (normInputs > maxNormInputs) {
                maxNormInputs = normInputs;
            }
            const size_t allInputs = normInputs + graph->withInputsOf(it.ref()).size() +
                                     graph->syncInputsOf(it.ref()).size() +
                                     graph->orderInputsOf(it.ref()).size();
            if (allInputs > maxInputs) {
                maxInputs = allInputs;
            }
        }
        if (!graph->valueMoves().empty()) {
            ++graphsWithMoves;
            movesInChain += graph->valueMoves().size();
        }
        // The same record names the pass that made each version: a graph a pass changed carries
        // that pass, so reading the versions in order names the chain that produced them.
        if (!graph->passName().empty()) {
            ++graphsWithPass;
            if (firstPass.empty()) {
                firstPass = graph->passName();
            }
            sawOpt    = sawOpt || graph->passName() == "std::opt";
            sawInline = sawInline || graph->passName() == "std::cxx::inline";
        }
    }
    say(os,
        std::format(
            "chain graphs={} graphs_with_moves={} moves={} with_pass={} saw_opt={} saw_inline={} "
            "first_pass={}",
            graphs,
            graphsWithMoves,
            movesInChain,
            graphsWithPass,
            sawOpt ? 1 : 0,
            sawInline ? 1 : 0,
            firstPass.empty() ? "none" : firstPass));
    say(os, std::format("inputs max={} norm={}", maxInputs, maxNormInputs));
    if (!movedFromIsOld || !movedToIsNew) {
        say(os, "MISSING the record does not name the value the edit moved");
        return program;
    }
    if (!eraseIsNoted) {
        say(os, "MISSING an erase is not the move that names no carrier");
        return program;
    }
    if (unmoved->edit().valueMoveCount() != 0) {
        say(os, "MISSING a draft that moved no value recorded a move");
        return program;
    }
    // A program whose versions moved through edits has a pass chain to name; one the witness
    // itself edits only has its draft records, and its graphs were built, not made by a pass.
    if (graphsWithMoves > 0 && graphsWithPass == 0) {
        say(os, "MISSING the provenance record does not name the pass that made the version");
        return program;
    }
    // A witness that could not run its own case must say so instead of reporting nothing wrong.
    if (notified == 0 || notified != notes) {
        say(os, "MISSING the record and the listeners do not agree");
        return program;
    }
    if (namedCalls != 1 || namedNotes != 1) {
        say(os, "MISSING the named erase did not record exactly once");
        return program;
    }
    if (erasedAlive) {
        say(os, "MISSING the named erase left the node it erased");
        return program;
    }
    if (lowTier.effects != 1 || lowTier.order != 1) {
        say(os, "MISSING the low-level entry owes neither question");
        return program;
    }
    if (namedTier.effects != 0 || namedTier.order != 0) {
        say(os, "MISSING a named replace owes both questions");
        return program;
    }
    if (namedOnlyCalls != 1 || namedOnlyEdits != 1) {
        say(os, "MISSING the named edit was not one edit");
        return program;
    }
    // The three kinds the graph module's operators open: the name in the record is the operator's
    // row, and the tier is the row's two answers. A draft that recorded the last row instead would
    // read `low_level` here, which is what this line is for.
    if (!inlineReading.recorded || !inlineReading.effects || !inlineReading.order) {
        say(os, "MISSING a named inline is not one edit owing both questions");
        return program;
    }
    if (!outlineReading.recorded || outlineReading.effects || !outlineReading.order) {
        say(os, "MISSING a named outline is not one edit owing only the order question");
        return program;
    }
    if (!evalReading.recorded || evalReading.effects || evalReading.order) {
        say(os, "MISSING a named eval is not one edit owing neither question");
        return program;
    }
    if (inlineReading.calls != 1 || outlineReading.calls != 1 || evalReading.calls != 1) {
        say(os, "MISSING one of the three named edits did not tell its listener once");
        return program;
    }
    if (namedBatchRecords != 1 || rawBatchRecords <= namedBatchRecords) {
        say(os, "MISSING a named edit over one batch did not record once");
        return program;
    }
    say(os, "ok");
    return program;
}

namespace {




using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header declares, so
/// the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(editRecordKernel, kEditRecordTestPass, camel::execute::makePass<EditRecordTestPass>());