// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Transactions of the graph module. A transaction is a RuntimeGraphDraftSession over a Program:
 * the edits go to drafts of the graphs they name, and `commit` validates the drafts and encodes
 * a new Program that shares the graphs nothing changed. The Camel value is a foreign resource
 * (the session is released by the collector at a safepoint, or at once by commit and abort).
 *
 * The edits normally create no values of the program being processed: replacing a node by
 * another existing node, and erasing one, need none. `add_constant` is the way an edit makes a
 * value the pass already holds, and `eval` makes one the program's own operator computes over
 * constants (a fold does): a draft holds the static values of its nodes as raw references, so a
 * value made there must not move or be collected while Camel code runs. A string constant is
 * therefore copied into the permanent space, which is neither collected nor moved and never
 * releases what it holds: the copy carries no count, and the draft's static slot and the graph's
 * pool hold it without a reference to give back (a number is the slot itself).
 * Design principles 3.6 and the graph-store note, 4.2.
 *
 * Design principles 10.1 keeps the semantics on the module's side: a caller names a node and a
 * value, not a place in a list.
 */

#include "txn.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/facts/arrangeable.h"

#include "handle.h"
#include "read.h"

#include "camel/core/error/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/text.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/warnings.h"
#include "camel/graph/draft_view.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/opt/rewrite.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_fuse.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_outline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/region_roots.h"
#include "camel/runtime/type_agreement.h"
#include "camel/runtime/writings.h"

#include <algorithm>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::kInvalidNodeRef;
using camel::runtime::Program;
using camel::runtime::RuntimeGraphDraftSession;

namespace camel::graphmod {

namespace {

namespace mm  = camel::core::mm;
namespace err = camel::core::error;

/// A refusal that belongs to one place of the program: the diagnostic is reported where that code
/// stands, and not at the operator call that happened to ask for the edit. The shape is the one the
/// pass-side failures use (`autodiff/pullback.cpp`), because the position a reader needs is the
/// node's.
[[noreturn]] void refuseAtOrigin(uint64_t origin, const char *site, const std::string &message) {
    throw err::RuntimeFault(
        err::RuntimeDiag::RuntimeError,
        {std::string(site) + ": " + message},
        "",
        nullptr,
        err::ExecutionSiteHint{.cachedOrigin = static_cast<camel::source::origin_id_t>(origin)});
}

struct TxnState {
    TxnState(const context_ptr_t &context, const Program *base)
        : session(context, base), base(base), roots(session) {}
    /// A transaction over one function and what it reaches, committed to a Program of its own
    /// that is not the context's (the running program is left as it is). The function value is
    /// the transaction's base: the session's program is a satellite over the value's closure (its
    /// graph and the tables its names resolve in), and another function value may be adopted later
    /// through its own closure.
    TxnState(const context_ptr_t &context, ::Function *function, Type *functionType)
        : session(context, *function, function->graph()), base(session.program()),
          function(function), functionType(functionType), roots(session) {}

    // The session comes first: a transaction over a function value takes its base program from
    // the session's closure program. The Program the transaction was opened on is kept alive by
    // the session's ProgramHold and by the descriptor trace below.
    RuntimeGraphDraftSession session;
    /// The Program the transaction was opened on. The transaction keeps it alive (the foreign
    /// resource traces it) until the transaction is released.
    // program-holder-exempt: heap-self-tracking -- the transaction's descriptor trace relocates
    // base as the Txn slot "program", so the collector follows it.
    const Program *base;
    bool done     = false;
    /// The function the transaction was opened on, and its type: the function `commit` makes is
    /// this one over the committed graphs, with the values it captured.
    ::Function *function = nullptr;
    Type *functionType   = nullptr;
    /// The drafts stay open across Camel safepoints (the program can keep using the transaction),
    /// so the session must root them from the first edit to the commit. The descriptor's trace
    /// also calls traceStaticSlots; tracing a draft twice is harmless. TxnState is never moved
    /// (it is reached through the foreign resource), which RootScope requires.
    RuntimeGraphDraftSession::RootScope roots;
};

ForeignResourceDescriptor txnDescriptor() {
    ForeignResourceDescriptor descriptor;
    descriptor.kind    = "graph.txn";
    descriptor.deleter = [](void *resource) { delete static_cast<TxnState *>(resource); };
    descriptor.containsCamelReferences = true;
    descriptor.trace = [](void *resource, const Object::RefRelocator &relocate, const Type *type) {
        auto *state = static_cast<TxnState *>(resource);
        if (state->done || !mm::graphSpace().isAllocated(const_cast<Program *>(state->base))) {
            return;
        }
        relocate(
            static_cast<Object *>(const_cast<Program *>(state->base)),
            nullptr,
            RefTraceInfo{
                .owner     = nullptr,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Txn",
                .slotName  = "program",
            });
        // The drafts keep the static values of the graphs they edit as raw slots, outside the
        // object graph. A collection at a safepoint must move them with everything else. The
        // session's RootScope (TxnState) registers the same trace for the session's lifetime; a
        // transaction value that is still reachable is traced here as well. Tracing the slots
        // twice is harmless.
        state->session.traceStaticSlots(relocate, type);
        if (state->function != nullptr) {
            state->function = static_cast<::Function *>(relocate(
                state->function,
                state->functionType,
                RefTraceInfo{
                    .owner     = nullptr,
                    .ownerType = type,
                    .slotType  = state->functionType,
                    .ownerKind = "Txn",
                    .slotName  = "function",
                }));
        }
    };
    descriptor.clone   = nullptr;
    descriptor.movable = true;
    return descriptor;
}

/// The value that holds the session a draft handle names; a fault when the handle names a published
/// program, or the session is over.
ForeignResourceObject *draftResource(const Handle *draft, const char *site) {
    auto *wrapper = static_cast<ForeignResourceObject *>(draft->draft());
    if (wrapper == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph is a published program's, and no edit changes a program");
    }
    if (wrapper->disposed()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the draft was committed or aborted already");
    }
    return wrapper;
}

/// The state of a draft that is open; a fault when it was committed or aborted.
TxnState &openState(const Handle *draft, const char *site) {
    return *draftResource(draft, site)->resourceAs<TxnState>();
}

/// The transaction that owns the draft of the node a handle names, and the node. An edit names the
/// nodes it changes and nothing else (design 15.2, 15.3): the draft is reached through the handle a
/// node was read as, which names the transaction that holds it. A handle of a published program
/// names no transaction, so it is refused here -- a program is immutable (design principles 3.3) --
/// and so is a node an earlier edit removed.
std::pair<camel::runtime::GraphTransaction &, camel::runtime::gc_node_ref_t>
draftOf(const Handle *node, const char *site) {
    auto *transaction = node->mutableTransaction();
    if (transaction == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node names a published program, and no edit changes a program");
    }
    requireOpenDraft(node, site);
    auto &draft = transaction->graph();
    // The node is a node of the graph the transaction's draft is: a handle carries the graph it was
    // read from, and a node of a region body reaches that body's own draft, which is another of the
    // session's drafts. Pairing the two by the number alone would read a node of one graph as a node
    // of another, so a node of a graph this transaction does not hold is refused by its graph
    // (graph-editing design 15.3).
    if (node->graph() != draft.id()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is a node of another graph than the one this edit was given: a node is read "
            "and edited through the graph it is a node of");
    }
    if (!draft.alive(node->index())) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the node was removed");
    }
    return {*transaction, node->index()};
}

/// The handle of a node of a transaction's draft: the transaction and the value holding the
/// session come from the handle the node was read through, as every answer of the module hands a
/// node of a draft out.
Handle *nodeHandleOf(
    const camel::runtime::GraphTransaction &transaction, gc_node_ref_t ref, const Handle *from) {
    return Handle::createInTransaction(transaction, ref, from->draft(), mm::autoSpace());
}

/// An array of Node handles, of the array type of the kind: the array holds each handle, and the
/// maker's hold is given back (`handleArray` of read.cpp).
slot_t nodeArrayOf(const std::vector<Handle *> &items) {
    ArrayType *arrayType = ArrayType::create(HandleType::get(HandleKind::Node));
    Array *array         = Array::create(mm::autoSpace(), items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        array->set<Object *>(i, items[i], arrayType);
        items[i]->releaseCount();
    }
    return toSlot(array);
}

/// An operation a saturation's action block must not perform (graph-editing README 16.2): a
/// saturation's block adds writings of the matched value, and merges classes with the rule's right
/// side, so an operation that would erase, rewire, reorder or splice, and `equate`, which declares
/// an equivalence of its own, are not its operations. It fails on the spot, and the engine takes
/// the whole application back and reports why. A rewrite's block does any of them, as an `edit`
/// block does.
void refuseInSaturateAction(const Handle *node, const char *site, const char *operation) {
    auto *transaction = node != nullptr ? node->mutableTransaction() : nullptr;
    if (transaction == nullptr ||
        transaction->edit().actionMode() != camel::runtime::GraphDraft::ActionMode::Saturate) {
        return;
    }
    err::throwRuntimeFault(
        err::RuntimeDiag::InvalidArgument,
        site,
        std::string("'") + operation +
            "' is not defined on a saturation's action block: a saturation adds writings of the "
            "matched value and merges classes");
}

/// An edit that changes the graph's shape -- its exit, its parameter ports, a new parameter port --
/// is not defined on a draft that carries values with several writings: the equality of a class was
/// found under conditions the shape states, and a class keeps no ground for another shape
/// (`docs/design/graph-editing/writings.cn.md` 2, 3). The edit fails on the spot and points at
/// extraction, the way `replace_input` does; a rule application around it drops that application.
void refuseWhenSeveralWritings(
    const camel::runtime::GraphDraft &draft, const char *site, const char *operation,
    const char *reason) {
    if (!draft.carriesSeveralWritings()) {
        return;
    }
    err::throwRuntimeFault(
        err::RuntimeDiag::InvalidArgument,
        site,
        std::string("'") + operation +
            "' is not defined on a draft with values that have several writings; extract first: " +
            reason);
}

/// The function a commit makes: the one the transaction was opened on, over the committed graphs.
/// Its closure is the opened function's, so the values it captured are captured still and a
/// function that captures values commits like one that does not.
///
/// The value is answered with the type the commit answers with (`F` of the `F!` the call's result
/// type names), not the type `open` was given: a block head may write a function type of its own
/// (graph-editing design, section 2: "when effects are added, the block head writes the new
/// function type"), and the committed function is that type.
slot_t functionOf(TxnState &state, const Program *program, const TupleType *resultType) {
    auto *graph = program->root();
    if (graph == nullptr || state.function == nullptr) {
        return makeErrorAt(
            std::source_location::current(),
            "GraphInvalid",
            "the committed program has no root function",
            "<graph::commit>");
    }
    // The program is held by no one but this call until the function is made. The value keeps the
    // table its module has in the committed program; a root graph carries the committed program's
    // root table.
    mm::NoCollectionScope noCollection;
    auto *function = ::Function::createOver(
        *state.function,
        graph,
        mm::autoSpace(),
        camel::runtime::holderTableOf(*program, graph));
    const slot_t answer = makeOkAt(std::source_location::current(), toSlot(function), resultType);
    // The answer's box holds the new function; the hold making it took is given back, so the
    // committed value is counted by what the caller keeps (values-memory: the maker hands back).
    function->releaseCount();
    return answer;
}

/// `open(f)`: a draft over a function and the graphs it reaches. The draft commits to a program of
/// its own, not the context's: the running program is left as it is. What it answers is the graph
/// of the function itself, as the draft holds it: the root query reads it, and every handle read
/// through it carries the session the edits are written in.
slot_t openKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    auto *function = norm.get<::Function *>(0);
    auto *state    = new TxnState(ctx.shared_from_this(), function, norm.type(0));
    auto *wrapper  = ForeignResourceObject::create(mm::autoSpace(), txnDescriptor(), state);
    auto *root     = function->graph();
    if (root == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.open",
            "the function value has no graph");
    }
    auto &transaction = state->session.edit(root);
    Handle *draftHandle =
        Handle::createDraft(transaction, wrapper, state->base, root->id(), mm::autoSpace());
    // The draft value holds the session from here on through the handle: the count `open` made is
    // given back, so the session ends with the last draft handle that keeps it.
    wrapper->releaseCount();
    return toSlot(draftHandle);
}

/// Replaces the uses of a node by another node of the same graph and removes the node. What
/// the removed node ordered stays ordered (the same rule the optimizer's rewrites follow).
slot_t replaceKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *from            = norm.get<Handle *>(0);
    const auto *to              = norm.get<Handle *>(1);
    auto [transaction, fromRef] = draftOf(from, "graph.replace");
    auto &draft                 = transaction.edit();
    // A saturation's block gives the root's new writing as the block's value; replacing a node
    // rewires its readers and erases it, which is no operation a saturated block writes (README
    // 16.2: the non-root readers a replace rewires are the row this refuses).
    refuseInSaturateAction(from, "graph.replace", "replace");
    // The replacement names this graph either way it can be named: through the program it came
    // from, or through the transaction that owns the draft a fold wrote it into.
    // The replacement is a node of the same draft, read through it: a handle an edit answered, or
    // one the draft's own graph gave. A node of a published program names no transaction, and is
    // refused with the rest.
    const bool sameGraph  = to->graph() == from->graph();
    const bool knownOwner = to->transaction() == from->transaction();
    if (!sameGraph || !knownOwner || !draft.alive(to->index())) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.replace",
            "the replacement is not a node of the same graph");
    }
    const auto toRef = to->index();
    if (fromRef == toRef || camel::passes::generic::reaches(transaction, fromRef, toRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.replace",
            "the replacement is the node itself or is computed from it");
    }
    // A node the graph anchors is not deleted by a replacement: which node the graph hands out is a
    // read of the node it hands out, so a replacement re-points that read and leaves both nodes in
    // the graph -- `replace(exit(d)!, v)` changes what the function gives without taking the exit
    // away, and a value that was the result before is still a node of the graph. Deleting an anchor
    // is a different question and stays refused; `erase` asks it (`isReplaceable`).
    if (!camel::passes::generic::isReplaceable(transaction, fromRef)) {
        // The graph names the value it hands out in one of two ways: an exit `GATE` forwards it
        // (a `sync` body), or the exit is the value node itself (a plain body). The gate hands on
        // its first normal input; a value node that is the exit hands on itself. The graph's name
        // for the value is a reader of it (design graph-editing 7, 15.3), so a replacement
        // re-points the value's readers -- and when the value node itself is the exit, also moves
        // the exit, output and return names off it. The value node and the exit gate stay in the
        // graph; erasing either is a different question and stays refused (`erase`,
        // `isReplaceable`).
        gc_node_ref_t handed                                = kInvalidNodeRef;
        const camel::runtime::DraftNodeHeader *const anchor = draft.header(fromRef);
        if (anchor != nullptr && anchor->kind == GCNodeKind::Gate) {
            // A gate forwards its first normal input; the ones after it are the region's reads
            // and are not what it hands on.
            const std::span<const gc_node_ref_t> forwarded = draft.normInputsOf(fromRef);
            if (!forwarded.empty()) {
                handed = forwarded.front();
            }
        } else {
            handed = fromRef;
        }
        if (handed == kInvalidNodeRef) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.replace",
                "the node anchors its graph and hands out no one value to point at another node");
        }
        const camel::runtime::GraphDraft::NamedEdit named(
            draft,
            camel::runtime::EditKind::Replace,
            draft.nodeOrigin(fromRef));
        if (handed == fromRef) {
            if (draft.exitNode() == fromRef) {
                draft.setExitNode(toRef);
            }
            if (draft.outputNode() == fromRef) {
                draft.setOutputNode(toRef);
            }
            if (draft.returnNode() == fromRef) {
                draft.setReturnNode(toRef, draft.returnKind());
            }
        }
        // The node that was handed out before stays a node of the graph: nothing is erased here,
        // and `from` (the anchor) keeps the place it had.
        draft.replaceAllValueUses(handed, toRef);
        return NullSlot;
    }
    // A named edit of the table (docs/design/evaluation/effect-facts.cn.md 4), whose answer to the
    // effect and the order checks is a theorem about `replace` itself: the nodes this touches are
    // therefore not the low-level changes that would make the commit answer for them
    // (`GraphDraft::NamedEdit`).
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Replace,
        draft.nodeOrigin(fromRef));
    camel::passes::generic::replaceNode(transaction, fromRef, toRef);
    return NullSlot;
}

/// Replaces every read the reader has of `old` by `new`, leaving every other input and reader as
/// it was: each read of `old` in the normal and in the context port of `reader` becomes a read of
/// `new`, on the port it was on. A read on the context port is rewired on the context port and
/// one on the normal port stays there; the waits and the order inputs beside them are order and
/// stay as they are. The edit is the draft's own primitive (`GraphDraft::replaceInput`), recorded
/// by it as a low-level edit, so the commit asks the effect and order checks of what the edges
/// now carry.
slot_t replaceInputKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site       = "graph.replace_input";
    const auto *reader            = norm.get<Handle *>(0);
    const auto *oldHandle         = norm.get<Handle *>(1);
    const auto *newHandle         = norm.get<Handle *>(2);
    auto [transaction, readerRef] = draftOf(reader, site);
    auto &draft                   = transaction.edit();
    refuseInSaturateAction(reader, site, "replace_input");
    for (const Handle *node : {oldHandle, newHandle}) {
        if (node->transaction() != reader->transaction() || node->graph() != reader->graph() ||
            !draft.alive(node->index())) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the input that is replaced and its replacement are values of the reader's own "
                "graph, and both are still in it");
        }
    }
    const auto oldRef = oldHandle->index();
    const auto newRef = newHandle->index();
    if (oldRef == newRef) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the new value is the input that is replaced: replace_input moves a read to another "
            "value, and this one already reads it");
    }
    if (newRef == readerRef || camel::passes::generic::reaches(transaction, readerRef, newRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the new value is the reader itself or is computed from it: the read would become a "
            "cycle");
    }
    // Only a value read is a `replace_input`: moving a read of a value is what the operator
    // promises. The waits and the ordering beside the value inputs are order, not read, and
    // rewiring one of them is a different edit no row of the edit table states.
    const auto normInputs = draft.normInputsOf(readerRef);
    const auto withInputs = draft.withInputsOf(readerRef);
    const bool onNormal =
        std::find(normInputs.begin(), normInputs.end(), oldRef) != normInputs.end();
    const bool onWith = std::find(withInputs.begin(), withInputs.end(), oldRef) != withInputs.end();
    if (!onNormal && !onWith) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the old value is not a value input of the reader: replace_input rewires the reads "
            "of a value, and the waits and order inputs beside it are not such a read");
    }
    if (draft.carriesSeveralWritings()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the draft has values with several writings; extract first: which writing a reader "
            "reads is the extraction's choice, so its edge is not rewired here");
    }
    // Every read of `old` is a read of the value: the reads on the normal port and the reads on
    // the context port both move to `new`. The draft's primitive replaces each occurrence of
    // `old` in the port it is handed, so each port that reads `old` is rewired.
    if (onNormal) {
        draft.replaceInput(
            camel::runtime::DraftEdgeKind::Data,
            readerRef,
            oldRef,
            newRef,
            camel::runtime::PortRole::Normal);
    }
    if (onWith) {
        draft.replaceInput(
            camel::runtime::DraftEdgeKind::Data,
            readerRef,
            oldRef,
            newRef,
            camel::runtime::PortRole::Context);
    }
    return NullSlot;
}

/// Declares that the value `b` is another writing of the value `a`, in the one class of writings
/// the draft already keeps (`GraphDraft::setWritings`): the engine's own equivalence store
/// (`DraftWritings`) is what records it, so a `saturate` and an `equate` are one table of
/// classes. The conditions are the ones an equivalence recorded by saturation is held to: one
/// draft, both values that may have writings (a parameter, a constant whose type the collector
/// does not trace, or an operator that may be recomputed and is neither written in place nor
/// reading a slot written in place), one type, the same numeric permissions, one control region,
/// and `b`
/// computes nothing from `a`. A saturation's action block refuses `equate` by name: that block
/// adds the matched value's writings, and its classes come from the rule's right side. `a` may
/// itself read `b`; placing a writing that reads the value it writes is extraction's acyclicity
/// to refuse, as it is for a saturation.
slot_t equateKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site   = "graph.equate";
    const auto *a             = norm.get<Handle *>(0);
    const auto *b             = norm.get<Handle *>(1);
    auto [transaction, aRef]  = draftOf(a, site);
    auto [bTransaction, bRef] = draftOf(b, site);
    if (&bTransaction != &transaction || b->graph() != a->graph()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two values are not of one draft");
    }
    auto &draft = transaction.edit();
    refuseInSaturateAction(a, site, "equate");
    if (aRef == bRef) {
        return NullSlot;
    }
    // A value a class can hold: a parameter, or a value that takes part in congruence -- a
    // constant whose type the collector does not trace, or an operator that may be recomputed and
    // is neither written in place nor reading a slot written in place. A saturation asks the same
    // question of every node it matches or joins (`DraftWritings::takesPart`), so a call, an
    // access, a write, a control node, a slot written in place and an operator that may not be
    // recomputed are refused here as they are there; declaring one of them equal to a value would
    // let extraction choose it for the value's readers without the edit record asking the effect
    // and order checks of that choice.
    camel::runtime::DraftWritings writings(transaction);
    const auto hasWritings = [&](gc_node_ref_t ref) -> bool {
        return draft.header(ref)->kind == GCNodeKind::Port || writings.takesPart(ref);
    };
    if (!sameCanonicalType(draft.header(aRef)->dataType, draft.header(bRef)->dataType)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two values have different types: writings of one value have one type");
    }
    if (!hasWritings(aRef) || !hasWritings(bRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "only a value that may have another writing has writings: a parameter, a constant "
            "whose type the collector does not trace, or an operator that may be recomputed and "
            "is not written in place nor reads a slot written in place; a value that reads or "
            "writes a resource, calls a function or drives control, a value written in place, a "
            "value reading a slot written in place and an operator that may not be recomputed are "
            "not such computations");
    }
    if (draft.nodePermissions(aRef) != draft.nodePermissions(bRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two values have different numeric permissions: writings of one value share the "
            "permissions of the value");
    }
    if (camel::runtime::controlRegionOf(draft, aRef) !=
        camel::runtime::controlRegionOf(draft, bRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two values are in different control regions: extraction may place any writing in "
            "the place of any other, and a value of one arm cannot stand for a value read outside "
            "it");
    }
    if (camel::passes::generic::reaches(transaction, aRef, bRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the new writing is computed from the value it is a writing of: a writing of `a` "
            "reads nothing of `a`");
    }
    writings.assertEqual(aRef, bRef);
    writings.save();
    return NullSlot;
}

/// The writings of the value `n` is one of, ascending, `n` itself included: a value with one
/// writing answers the array of that one node. Read on a draft only, in the block whose draft the
/// node belongs to: the classes are the draft's, and a published graph has no other writing to
/// hand out. The class is closed over congruent nodes first (`DraftWritings::build`), so a
/// writing congruence finds is answered as one of the value's writings with no rule saying so.
slot_t writingsKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.writings";
    const auto *handle      = norm.get<Handle *>(0);
    auto [transaction, ref] = draftOf(handle, site);
    camel::runtime::DraftWritings writings(transaction);
    writings.build();
    std::vector<Handle *> items;
    const auto members = writings.writingsOf(ref);
    if (members.empty()) {
        items.push_back(nodeHandleOf(transaction, ref, handle));
    } else {
        for (const auto member : members) {
            items.push_back(nodeHandleOf(transaction, member, handle));
        }
    }
    return nodeArrayOf(items);
}

/// Whether the two nodes are the same value: one writing of one class. Read on a draft only, as
/// `writings` is. Two nodes of different numeric permissions are not one value.
slot_t sameValueKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site   = "graph.same";
    const auto *a             = norm.get<Handle *>(0);
    const auto *b             = norm.get<Handle *>(1);
    auto [transaction, aRef]  = draftOf(a, site);
    auto [bTransaction, bRef] = draftOf(b, site);
    if (&bTransaction != &transaction || b->graph() != a->graph()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two nodes are not of one draft");
    }
    auto &draft = transaction.edit();
    if (draft.nodePermissions(aRef) != draft.nodePermissions(bRef)) {
        return toSlot<Bool>(false);
    }
    camel::runtime::DraftWritings writings(transaction);
    writings.build();
    return toSlot<Bool>(writings.find(aRef) == writings.find(bRef));
}

/// Merges the attributes of two nodes a rewrite is about to make one: `kept` keeps
/// `attr::merge(attrs(kept), attrs(other))`, the answer says whether the two could become one, and
/// false leaves `kept` as it was -- an attribute whose key refuses says the nodes must not be
/// merged. It is the step the C++ cse takes before it replaces a node with an equal one
/// (`std/cxx/opt/generic/generic.cpp`: the attributes are not part of the key).
slot_t mergeAttributesKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *kept            = norm.get<Handle *>(0);
    const auto *other           = norm.get<Handle *>(1);
    auto [transaction, keptRef] = draftOf(kept, "graph.merge_attributes");
    refuseInSaturateAction(kept, "graph.merge_attributes", "merge_attributes");
    if (other->transaction() != kept->transaction() || other->graph() != kept->graph()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.merge_attributes",
            "the two nodes are not of one draft");
    }
    const auto otherRef = other->index();
    if (!transaction.graph().alive(otherRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.merge_attributes",
            "the node was removed");
    }
    auto &draft = transaction.edit();
    const auto merged =
        camel::core::attr::merge(draft.nodeAttrs(keptRef), draft.nodeAttrs(otherRef));
    if (!merged.has_value()) {
        return toSlot<Bool>(false);
    }
    draft.setNodeAttrs(keptRef, *merged);
    return toSlot<Bool>(true);
}

/// Removes a node nothing reads the value of.
slot_t eraseKernel(ArgsView &, ArgsView &norm, Context &) {
    auto [transaction, ref] = draftOf(norm.get<Handle *>(0), "graph.erase");
    auto &draft             = transaction.edit();
    refuseInSaturateAction(norm.get<Handle *>(0), "graph.erase", "erase");
    if (!camel::passes::generic::isReplaceable(transaction, ref)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.erase",
            "the node anchors its graph (an exit, an output, a return or the end of a branch arm)");
    }
    if (!draft.normUsersOf(ref).empty() || !draft.withUsersOf(ref).empty()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.erase",
            "the value of the node is still read");
    }
    // A named edit: what `erase` re-sequences is the erase's, not a low-level change of the graph
    // (see replaceKernel above).
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Erase,
        draft.nodeOrigin(ref));
    camel::passes::generic::replaceNode(transaction, ref, kInvalidNodeRef);
    return NullSlot;
}

/// `add_param(like)`: the port node a new parameter is, of the type `like` has, in the graph `like`
/// is a node of. The operator writes one of the two statements a parameter is -- the node its body
/// computes with -- and not the other: the declaration is the entry of the function type a caller
/// is told about, and the block head is what writes that entry (the commit publishes the type the
/// block states, `commitKernel` below; docs/design/graph-editing/edit.cn.md 1 puts `add_param`
/// after that head for exactly this reason). So a graph where the head names no new parameter is
/// left with a port list one entry longer than its signature, which is what a commit refuses and
/// names (`EdgeChecker::checkPortTypes`, src/kernel/runtime/graph_edges.cpp); a block that also
/// states the widened signature at its head publishes, and `test::add_param` reads both halves.
slot_t addParamKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site     = "graph.add_param";
    const auto *likeHandle      = norm.get<Handle *>(0);
    auto [transaction, likeRef] = draftOf(likeHandle, site);
    auto &draft                 = transaction.edit();
    refuseInSaturateAction(likeHandle, site, "add_param");
    refuseWhenSeveralWritings(
        draft,
        site,
        "add_param",
        "a new parameter port is the graph's shape, and a class's equality is not kept by changing "
        "the shape");
    // The type the new parameter takes is the type of a value of the graph: a parameter is a value
    // the body computes with, and the value the caller hands in is what a call site checks against
    // the port's type (`EdgeChecker::checkCall`).
    const camel::runtime::DraftNode *const like = draft.node(likeRef);
    camel::core::type::Type *const type         = like != nullptr ? like->header.dataType : nullptr;
    if (type == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the value named has no type, so there is no parameter type to add");
    }
    // The kind this edit is (`param_port`, the table's row 7) and where it was written: the record
    // names it instead of the last row, so a draft whose only edit added a parameter is not asked
    // the effect and order questions -- an unread port carries no access and orders nothing.
    const camel::runtime::GraphDraft::NamedEdit named(draft, camel::runtime::EditKind::ParamPort);
    const gc_node_ref_t port = camel::runtime::addParameterPort(draft, type);
    // A node the graph did not have: the port node the edit made, which the commit answers for as a
    // parameter the declaration does not name.
    return toSlot(
        Handle::createInTransaction(transaction, port, likeHandle->draft(), mm::autoSpace()));
}

/// The draft a graph handle names, for the field writes (`d.exit = ...`, `d.ports = ...`): those
/// write the draft's own graph, so the handle is a draft's and the draft is open. A graph of a
/// published program has no field an edit writes.
camel::runtime::GraphTransaction &draftTransactionOf(const Handle *handle, const char *site) {
    if (handle->transaction() == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph is a published one, and its fields are a draft's");
    }
    requireOpenDraft(handle, site);
    return *handle->mutableTransaction();
}

/// The draft a field write writes: the handle it is handed names a draft (`Draft<F>`, and not the
/// published graph it commits to). Whether a handle is a draft is the type's own answer
/// (`OtherType::isGraphDraft`, through `isGraphDraftType`), the one question the checker, the graph
/// builder and these field operators ask: a published graph has no field an edit writes.
camel::runtime::GraphTransaction &draftFieldTransaction(ArgsView &norm, const char *site) {
    if (!camel::core::type::isGraphDraftType(norm.type(0))) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the handle is no draft: the exit and the parameter ports are a draft's fields");
    }
    return draftTransactionOf(norm.get<Handle *>(0), site);
}

/// The node a field write puts into the draft, by its handle: a node of the same draft (the one
/// `d` names). A node of a published program, of another draft, or of another graph is refused: a
/// draft's field holds the nodes of the draft's own graph and nothing else.
gc_node_ref_t writtenNodeOf(
    const Handle *value, camel::runtime::GraphTransaction &transaction, const char *site) {
    if (value == nullptr || value->kind() != HandleKind::Node) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the value is no node");
    }
    auto *nodeTxn = value->mutableTransaction();
    if (nodeTxn == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is a node of a published program, and a draft's field holds the nodes of "
            "the draft");
    }
    requireOpenDraft(value, site);
    if (nodeTxn != &transaction) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is not a node of this draft: a field write names a node of the graph the "
            "draft holds");
    }
    if (!transaction.graph().alive(value->index())) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the node was removed");
    }
    return value->index();
}

/// The parameter port a `d.ports` write names: a port node (`GCNodeKind::Port`) of the draft, and
/// not one of its capture (`with`) ports. A node the body computes with is no parameter port: the
/// port list is the nodes a caller's arguments bind to, and only a port node is one.
gc_node_ref_t
portNodeOf(const Handle *value, camel::runtime::GraphTransaction &transaction, const char *site) {
    const gc_node_ref_t ref                     = writtenNodeOf(value, transaction, site);
    auto &draft                                 = transaction.graph();
    const camel::runtime::DraftNode *const node = draft.node(ref);
    if (node == nullptr || node->header.kind != GCNodeKind::Port) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is not a parameter port: `d.ports` holds the nodes `add_param` and `params` "
            "answer");
    }
    const auto with = draft.withPorts();
    if (std::find(with.begin(), with.end(), ref) != with.end()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is a capture (`with`) port, and `d.ports` lists the ordinary parameters");
    }
    return ref;
}

/// `d.exit = c`: the node the graph hands its value out of, as an edit of the draft. The exit, the
/// output and the value the graph returns are the one statement `setGraphReturnFromResult` lays
/// down (compile/gir/builder_helpers.h), so the write moves all three together: a graph whose
/// exit is `c` and whose returned value is still another node would read `exit(d)` as `c` and
/// return the old value. For a graph that handed nothing out the returned value becomes `c` as
/// well: whether the block declares a value its head writes, and the commit answers for it there.
slot_t setDraftExitKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.set_draft_exit";
    const auto *handle      = norm.get<Handle *>(0);
    auto &transaction       = draftFieldTransaction(norm, site);
    refuseInSaturateAction(handle, site, "d.exit = ...");
    auto &draft             = transaction.edit();
    refuseWhenSeveralWritings(
        draft,
        site,
        "d.exit = ...",
        "the exit is the graph's shape, and a class's equality is not kept by changing the exit");
    const gc_node_ref_t ref = writtenNodeOf(norm.get<Handle *>(1), transaction, site);
    const camel::runtime::DraftNode *const node = draft.node(ref);
    if (node == nullptr || node->header.dataType == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node has no value, so it is not a node the graph can hand out");
    }
    if (draft.entryNode() != kInvalidNodeRef && ref == draft.entryNode()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is the entry the graph runs from, and not a value it hands out");
    }
    const camel::runtime::GraphDraft::NamedEdit named(draft, camel::runtime::EditKind::ExitValue);
    draft.setExitNode(ref);
    draft.setOutputNode(ref);
    draft.setReturnNode(
        ref,
        draft.returnKind() == camel::runtime::GCReturnKind::None
            ? camel::runtime::GCReturnKind::Self
            : draft.returnKind());
    return NullSlot;
}

/// `d.ports = [...]`: the ordinary parameter ports as one list, as an edit of the draft. Every
/// entry is a port node of the draft (the nodes `add_param` makes and `params(d)` answers), listed
/// once; the list replaces the old one, so a parameter port the list leaves out is no longer one
/// the graph takes from the caller. The signature is not written here: the block head states the
/// declaration the commit publishes (`commitKernel`), and the commit answers whether the ports and
/// that declaration are the one thing.
slot_t setDraftPortsKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.set_draft_ports";
    const auto *handle      = norm.get<Handle *>(0);
    auto &transaction       = draftFieldTransaction(norm, site);
    refuseInSaturateAction(handle, site, "d.ports = ...");
    auto &draft       = transaction.edit();
    refuseWhenSeveralWritings(
        draft,
        site,
        "d.ports = ...",
        "the parameter ports are the graph's shape, and a class's equality is not kept by changing "
        "them");
    const auto *array = norm.get<Array *>(1);
    if (array == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the parameter ports are no list of nodes");
    }
    std::vector<gc_node_ref_t> ports;
    ports.reserve(array->size());
    for (size_t i = 0; i < array->size(); ++i) {
        const auto *item = array->get<Handle *>(i);
        if (item == nullptr || item->kind() != HandleKind::Node) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the list holds a value that is no node");
        }
        const gc_node_ref_t ref = portNodeOf(item, transaction, site);
        if (std::find(ports.begin(), ports.end(), ref) != ports.end()) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the list names the same port twice: a parameter port stands at one place");
        }
        ports.push_back(ref);
    }
    const camel::runtime::GraphDraft::NamedEdit named(draft, camel::runtime::EditKind::ParamPort);
    draft.setNormPorts(ports);
    return NullSlot;
}

/// `d.ports[i] = p`: one place of the ordinary parameter port list put to another port node. The
/// index names the place in the list the draft holds now; a place the list does not have is
/// refused, as is a node that is no parameter port.
slot_t setDraftPortKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.set_draft_port";
    const auto *handle      = norm.get<Handle *>(0);
    auto &transaction       = draftFieldTransaction(norm, site);
    refuseInSaturateAction(handle, site, "d.ports[i] = ...");
    auto &draft      = transaction.edit();
    refuseWhenSeveralWritings(
        draft,
        site,
        "d.ports[i] = ...",
        "the parameter ports are the graph's shape, and a class's equality is not kept by changing "
        "them");
    const auto index = static_cast<int64_t>(norm.get<Int64>(1));
    const auto held  = draft.normPorts();
    if (index < 0 || static_cast<uint64_t>(index) >= held.size()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            std::format(
                "the place {} is outside the draft's {} parameter port(s)",
                index,
                held.size()));
    }
    const gc_node_ref_t ref = portNodeOf(norm.get<Handle *>(2), transaction, site);
    std::vector<gc_node_ref_t> ports(held.begin(), held.end());
    for (size_t i = 0; i < ports.size(); ++i) {
        if (i != static_cast<size_t>(index) && ports[i] == ref) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the list would name the same port twice: a parameter port stands at one place");
        }
    }
    ports[static_cast<size_t>(index)] = ref;
    const camel::runtime::GraphDraft::NamedEdit named(draft, camel::runtime::EditKind::ParamPort);
    draft.setNormPorts(ports);
    return NullSlot;
}

/// The operands of an operator whose values are static slots of the graph: the argument view a
/// kernel reads, the way the C++ fold builds one (generic.cpp's StaticArgsView).
class StaticArgsView final : public ArgsView {
  public:
    StaticArgsView(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    TypeCode code(size_t index) const override { return types_[index]->code(); }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

/// The static value and its type, or nothing: what `eval` reads its operands from and what the
/// C++ fold's `staticValueOf` reads (minus its walk through a GATE, which the module's reads do
/// not make; docs/internals/passes-rewrite.cn.md).
template <class Draft>
std::optional<std::pair<slot_t, Type *>> staticValue(const Draft &draft, gc_node_ref_t ref) {
    const auto *h = draft.header(ref);
    if (h == nullptr || h->kind != GCNodeKind::Data || h->dataIndex >= 0) {
        return std::nullopt;
    }
    const size_t index = static_cast<size_t>(-h->dataIndex);
    if (index >= draft.staticSlots().size()) {
        return std::nullopt;
    }
    Type *type = draft.staticSlotTypes()[index];
    return std::make_pair(draft.staticSlots()[index], type != nullptr ? type : h->dataType);
}

/// Evaluates the pure operator of `n` over its constant operands and gives the node that holds
/// the result, or null when there is no value to compute. This is what a fold written in Camel
/// needs and the transaction did not have: `constant` reads the value of a constant node and
/// `add_constant` mints a value the pass already holds, while neither evaluates an operator.
/// The result is a node of the graph, not a Camel value, because the value is the graph's.
///
/// Null when `n` is no operation (a conversion, a copy, a fill and an access are not evaluated
/// here; the C++ fold has a case for each), when an operand is no constant of the graph, when
/// the operator has no kernel, or when evaluating it faults. A fault is not an error value: a
/// constant expression that can only fault is left as written (design principles 3.6), so this
/// raises the warning the C++ fold raises and answers null, and the program behaves the same
/// with and without the fold.
slot_t evalKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    static const char *site = "graph.eval";
    const auto *nodeHandle  = norm.get<Handle *>(0);
    auto [transaction, ref] = draftOf(nodeHandle, site);
    auto &draft             = transaction.edit();
    const auto *header      = draft.header(ref);
    if (header == nullptr || header->kind != GCNodeKind::Oper || header->dataType == nullptr ||
        !draft.withInputsOf(ref).empty()) {
        return NullSlot;
    }
    const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(ref).data());
    // The record's answer for the operator (`sem::Effect`): only the empty stated clause is a
    // computation this may evaluate, and a draft node is not something a fact can be anchored on.
    if (body == nullptr || camel::core::OperatorTable::instance().effectOf(body->oper) !=
                               camel::core::sem::Effect::Pure) {
        return NullSlot;
    }
    std::vector<slot_t> slots;
    std::vector<Type *> types;
    for (gc_node_ref_t in : draft.normInputsOf(ref)) {
        const auto value = staticValue(draft, in);
        if (!value || value->second == nullptr) {
            return NullSlot;
        }
        slots.push_back(value->first);
        types.push_back(value->second);
    }
    // A pure operator that is its ordinary operand 0's value and touches no resource
    // (`OperatorTable::valueIdentity`, the public `tiles:upload` and `tiles:download`) is a value
    // identity. A constant's value lives on the host and is not moved
    // (docs/design/targets/gpu/values.cn.md 4), so the result is that constant rather than a
    // moved block: the fold replaces the call by the constant itself. Only a call over constants
    // is evaluated here; a call over a changing value stays where it is to move that value.
    StaticArgsView with({}, {});
    slot_t result = NullSlot;
    if (slots.size() == 1 && types[0] != nullptr && header->dataType != nullptr &&
        types[0]->equals(header->dataType) &&
        camel::core::OperatorTable::instance().valueIdentity(body->oper)) {
        result = slots[0];
    } else {
        operator_t kernel = body->op;
        if (kernel == nullptr) {
            const auto found = ctx.execMgr().find(std::string(body->uri()));
            if (!found) {
                return NullSlot;
            }
            kernel = *found;
        }
        // The kernel of an operator reads its operands by the operator's declared signature: the
        // two argument views are as the scheduler builds them, with the node's own result type.
        StaticArgsView normal(std::move(slots), std::move(types));
        normal.setResultType(header->dataType);
        try {
            result = kernel(with, normal, ctx);
        } catch (const camel::core::error::RuntimeFault &fault) {
            raisePassWarning(
                ctx,
                camel::core::error::RuntimeDiag::ConstantExpressionFaults,
                draft.nodeOrigin(ref),
                fault.what());
            return NullSlot;
        } catch (...) {
            return NullSlot; // the failure is reported when the program runs, as the C++ fold
                             // leaves it
        }
    }
    // The draft is a copy of a graph of the program it was opened on; a handle that named a graph
    // of another program would be no node of this draft (the node walk refused it already, and this
    // is the same statement about the graph). A node handle the rewrite engine hands a rule's block
    // names the transaction alone -- the engine holds the draft, and no Camel value holds the
    // session -- so there is no program to check the graph against: `draftOf` has already said the
    // graph is the transaction's draft.
    if (nodeHandle->draft() != nullptr) {
        const TxnState &state = openState(nodeHandle, site);
        if (state.base == nullptr || state.base->graph(nodeHandle->graph()) == nullptr) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the graph does not exist");
        }
    }
    // The kind this edit is (`eval`, the table's row 3) and where it was written: the record names
    // it instead of the last row, so a draft whose only edit evaluated a constant is not asked the
    // effect and order questions -- a constant carries no access and orders nothing. The position
    // the kernel can state is the one of the node the operator was given: what has no call-site
    // origin yet.
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Eval,
        draft.nodeOrigin(ref));
    const gc_node_ref_t value = draft.materializeStaticValue(result, header->dataType);
    // The node exists in the draft and nowhere else, so the handle that names it names the
    // transaction holding it: a program-backed handle here would claim a published node that
    // does not exist yet.
    Handle *valueNode =
        Handle::createInTransaction(transaction, value, nodeHandle->draft(), mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(valueNode),
        TupleType::nullable(HandleType::get(HandleKind::Node)));
    // The answer's box holds the node; the hold the making took is given back.
    valueNode->releaseCount();
    return answer;
}

/// Whether `target` runs before `start`: whether walking up the inputs of `start` -- values,
/// `with`, control, sync and order -- reaches `target`. An input edge `u -> v` says `u` runs before
/// `v` (design principles 3.1), so this is the reading an order edge asks before it is written: an
/// edge that ordered `before` before `after` while the graph already computes `before` from `after`
/// puts the graph on a cycle of runs. The seal check refuses that cycle, and a commit that wrote it
/// would be refused with a message about a graph this operator made; asking here names the
/// operator's own mistake instead.
bool runsBefore(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t target, gc_node_ref_t start) {
    auto &draft = transaction.edit();
    if (start == target) {
        return true;
    }
    std::vector<gc_node_ref_t> work{start};
    std::vector<bool> seen(draft.nodeSlotCount(), false);
    while (!work.empty()) {
        const gc_node_ref_t node = work.back();
        work.pop_back();
        if (node == target) {
            return true;
        }
        if (node >= seen.size() || seen[node] || draft.header(node) == nullptr) {
            continue;
        }
        seen[node] = true;
        for (const auto &group : std::views::single(draft.dependenciesOf(node, true))) {
            work.insert(work.end(), group.begin(), group.end());
        }
    }
    return false;
}

/// How deep the region `region` lies: the body is 0, every region one more than the region it is
/// in.
uint32_t regionDepthOf(const camel::runtime::GraphDraft &draft, uint32_t region) {
    uint32_t depth = 0;
    for (uint32_t steps = 0;
         region != 0 && region < draft.regionCount() && steps <= draft.regionCount();
         ++steps) {
        const camel::runtime::GCRegion &one = draft.region(region);
        if (one.parent == region) {
            break; // a region that is its own parent: the walk would not end
        }
        region = one.parent;
        ++depth;
    }
    return depth;
}

/// The region both ends of an edge are judged in: the innermost region that holds both, which is
/// the body when the two lie in different branches.
uint32_t commonRegionOf(const camel::runtime::GraphDraft &draft, gc_node_ref_t a, gc_node_ref_t b) {
    uint32_t regionA = draft.nodeRegion(a);
    uint32_t regionB = draft.nodeRegion(b);
    uint32_t depthA  = regionDepthOf(draft, regionA);
    uint32_t depthB  = regionDepthOf(draft, regionB);
    while (depthA > depthB && regionA != 0) {
        regionA = draft.region(regionA).parent;
        --depthA;
    }
    while (depthB > depthA && regionB != 0) {
        regionB = draft.region(regionB).parent;
        --depthB;
    }
    while (regionA != regionB && regionA != 0 && regionB != 0) {
        regionA = draft.region(regionA).parent;
        regionB = draft.region(regionB).parent;
    }
    return regionA;
}

/// Whether a region only records where its code came from: an inlined body, a block carrying
/// tags or a decorator, or an atomic block. Such a region "holds no execution of its own" -- it is
/// a grouping mark a pass may dissolve, and its nodes are the nodes of the region around it
/// (docs/design/graph-model/model.cn.md 6) -- so it is looked through wherever the graph is read.
bool regionIsLookedThrough(camel::runtime::GCRegionKind kind) {
    return kind == camel::runtime::GCRegionKind::Inline ||
           kind == camel::runtime::GCRegionKind::Block ||
           kind == camel::runtime::GCRegionKind::Atomic;
}

/// The node that stands for `ref` in the region `common`, walking out of the regions it is in.
///
/// The commit asks order completeness per region, and a node of an arm or of a part of a loop is
/// judged where its owner stands: the owner stands in the region around it for everything under
/// it. So one end of an order edge that lies deeper is lifted to that owner, step by step, until it
/// reaches the region the two ends share.
///
/// A region that is looked through has no owner to lift to, and the pure `GATE` standing at its
/// boundary is no node of its own either: a gate orders the value it reads and runs nothing
/// (design principles 3.1), so what the end names there is the value behind it (`ungated`). That is
/// why the end is the value and not the gate: ordering the forwarder would leave the write it
/// forwards unordered with the access on the other side.
gc_node_ref_t
representativeIn(const camel::runtime::GraphDraft &draft, gc_node_ref_t ref, uint32_t common) {
    gc_node_ref_t at = ref;
    uint32_t region  = draft.nodeRegion(at);
    if (region != common && region != 0 && region < draft.regionCount() &&
        regionIsLookedThrough(draft.region(region).kind)) {
        const gc_node_ref_t behind = camel::runtime::ungated(draft, at);
        if (behind != kInvalidNodeRef && behind != at && draft.alive(behind)) {
            at     = behind;
            region = draft.nodeRegion(at);
        }
    }
    for (uint32_t steps = 0; region != common && region != 0 && region < draft.regionCount() &&
                             steps <= draft.regionCount();
         ++steps) {
        const camel::runtime::GCRegion &one = draft.region(region);
        if (one.owner != kInvalidNodeRef && one.owner != at && draft.alive(one.owner)) {
            at     = one.owner;
            region = draft.nodeRegion(at);
            continue;
        }
        if (one.parent == region) {
            break;
        }
        region = one.parent;
    }
    return at;
}

/// `order(t, before, after)`: adds an order edge, so that when both nodes run `before` runs before
/// `after`. An order edge only orders and never makes a node run (design principles 3.1), which is
/// why the whole promise is the edge and nothing else is written. Refused when the two nodes are
/// not two nodes of one graph, and when the edge would close a cycle; an edge that is there already
/// changes nothing and is not a refusal, because the promise the caller asks for holds.
///
/// Two ends in one region are the edge they name. Two ends in different regions are lifted to the
/// nodes that stand for them in the region they share: the commit reads access
/// by region, so the edge is written between the pair that region sees, and `order` speaks
/// the same words the check does.
slot_t orderKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.order";
    const auto *before      = norm.get<Handle *>(0);
    const auto *after       = norm.get<Handle *>(1);
    // Both ends are read the same way, and not only the second: a node this draft just made
    // (`inline`, `outline` and `eval` answer one) names the transaction and not a program, and
    // ordering the body a splice just wrote among the accesses already there is the caller's, as
    // the documentation of `inline` promises. Two ends that resolve to one transaction are two
    // nodes of one draft; anything else is two graphs, whichever way the handles name them.
    auto [beforeTransaction, beforeRef] = draftOf(before, site);
    auto [afterTransaction, afterRef]   = draftOf(after, site);
    refuseInSaturateAction(before, site, "order");
    if (&beforeTransaction != &afterTransaction) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two nodes are not nodes of the same graph");
    }
    auto &draft = afterTransaction.edit();
    if (beforeRef == afterRef) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the two nodes are the same node");
    }
    // The pair the region the two ends share sees. Two ends in one region name that pair already;
    // two ends in different regions are lifted out of the regions they lie in, because the check
    // judges an access where the region runs it, not where the code was written (see
    // `representativeIn`). When both ends stand on one node there the accesses are one access and
    // the edge would be a self edge: the pair is left as it was named, so the caller sees what the
    // edge it wrote does.
    if (draft.nodeRegion(beforeRef) != draft.nodeRegion(afterRef)) {
        const uint32_t common            = commonRegionOf(draft, beforeRef, afterRef);
        const gc_node_ref_t liftedBefore = representativeIn(draft, beforeRef, common);
        const gc_node_ref_t liftedAfter  = representativeIn(draft, afterRef, common);
        if (liftedBefore != liftedAfter) {
            beforeRef = liftedBefore;
            afterRef  = liftedAfter;
        }
    }
    if (runsBefore(afterTransaction, afterRef, beforeRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph computes 'before' from 'after' already: the edge would form a cycle");
    }
    // A named edit: an order edge adds an ordering and never makes a node run, so the table asks
    // this edit no question about the effect or the ordering (`GraphDraft::NamedEdit`).
    {
        const camel::runtime::GraphDraft::NamedEdit named(
            draft,
            camel::runtime::EditKind::Order,
            draft.nodeOrigin(beforeRef));
        draft.appendOrderDependency(afterRef, beforeRef);
    }
    return NullSlot;
}

/// The node a region's value and its writes leave by: the graph's own exit for the body, and the
/// region's result for a control region (both are a `GATE` when the region writes).
gc_node_ref_t exitOfRegion(const camel::runtime::GraphDraft &draft, uint32_t region) {
    if (region != 0 && region < draft.regionCount()) {
        return draft.region(region).result;
    }
    if (draft.exitNode() != kInvalidNodeRef) {
        return draft.exitNode();
    }
    if (draft.outputNode() != kInvalidNodeRef) {
        return draft.outputNode();
    }
    return draft.returnNode();
}

/// Hangs the code a splice brought on the exit `GATE` of the region it landed in, so that the
/// region that runs the code waits for what it writes (design principles 3.1: "每个区域的出口是
/// `GATE`， 第一个普通输入是区域的值，其余是区域的写").
///
/// A body spliced at a node that holds no place in its block's chain lands in an `Inline` region
/// beside it, and nothing in the block reads that region: the body's value has no user, so nothing
/// makes its statements run. The region it landed in does run whenever the node's region does, so
/// what it writes is that region's write and belongs on that region's exit `GATE` -- the front end
/// lays that `GATE` once (`Builder::layRegionWriteEdges`) and every rewrite that brings a region
/// its first write owes it as well. A `GATE` only orders and makes nothing run, so the statements
/// hung on it keep the wait they have among themselves; the ordering of those writes against the
/// accesses already there is still `order`'s to say, which is what `inline`'s documentation
/// promises.
///
/// The nodes carried are the splice's own nodes in that region that arrange themselves nowhere: an
/// effect or a computation that may fault, which is exactly the set the model does not let a pass
/// move (design principles 3.4, the reading the splice's own order edges take). A `GATE` is not one
/// of them -- it runs nothing of its own and only forwards a value, so hanging it would add a wait
/// on what the write already waits for -- and neither is a node that owns a region: that one stands
/// in the region for what is under it. Nothing else is carried -- a pure value runs when something
/// reads it. A region that had no write when it was built has no exit `GATE` either, and this
/// operator lays that one the way the front end does rather than leaving the write on no chain: a
/// region's first write is the case design `graph-editing` 7 names.
size_t
hangSplicedStatements(camel::runtime::GraphDraft &draft, gc_node_ref_t atRef, size_t slotsBefore) {
    const uint32_t region =
        camel::runtime::decidingRegionOf(camel::graph::DraftGraphAdapter(draft), atRef);
    const gc_node_ref_t exit = exitOfRegion(draft, region);
    if (exit == kInvalidNodeRef || !draft.alive(exit)) {
        return 0;
    }
    const camel::runtime::DraftNodeHeader *const exitHeader = draft.header(exit);
    // Whether the region already has the exit `GATE` the front end lays. A region that had no write
    // when the graph was built has none: `Builder::layRegionWriteEdges` lays one only when there is
    // a value and a write. A splice that brings the region its **first** write owes it all the
    // same (design `graph-editing` 7: the body's writes go into the chosen region's exit `GATE`,
    // "even when that region had no write before"), and it is laid the same way -- one mechanism,
    // the runtime's `layRegionGate`, called here and by the build.
    const bool hasExitGate = exitHeader != nullptr && exitHeader->kind == GCNodeKind::Gate &&
                             !draft.normInputsOf(exit).empty();
    std::vector<gc_node_ref_t> carried;
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        const camel::runtime::DraftNodeHeader *const header = draft.header(id);
        // Which kinds are not statements of this region is a rule, and the rule is written once,
        // beside the graph: a `GATE` only orders and forwards a value, a branch's `merge` is the
        // branch's own value, and a node that owns control regions -- a `PICK`'s arms, a `LOOP`'s
        // condition and body, an `EACH`'s -- stands in the region for what is under it
        // (`ownsControlRegions`, the predicate `GraphDraft::eraseNode` dissolves those regions by).
        // Asking it, rather than listing the kinds here, is what keeps the next region owner out of
        // the carried set: an `EACH` was missing from the list this replaced, and nothing would
        // have reported it -- a list one name short still compiles and still runs. No gct tree
        // builds an EACH today (`Tree::makeEach` has no caller; a comprehension is
        // `makeComprehension`, and the graph builder decides which shape it takes), so the stale
        // list and this rule carry the same nodes today. The rule is here for the change that makes
        // a comprehension lower to an EACH, whose copies a splice then brings into the region.
        if (!draft.alive(id) || header == nullptr || header->kind == GCNodeKind::Dead ||
            header->kind == GCNodeKind::Gate || draft.view().isBranchValue(id) ||
            camel::runtime::ownsControlRegions(header->kind)) {
            continue;
        }
        if (!draft.regionWithin(draft.nodeRegion(id), region) ||
            camel::facts::nodeIsFreelyArrangeable(draft, id)) {
            continue;
        }
        const std::vector<camel::graph::NodeRef> waits =
            draft.view().predecessors(exit, camel::graph::EdgeKind::Sync);
        if (std::ranges::find(waits, id) == waits.end()) {
            carried.push_back(id);
        }
    }
    if (!hasExitGate) {
        if (carried.empty()) {
            return 0;
        }
        // The gate is laid on the region's own exit, the way the front end lays it: the value the
        // region hands out stays the value it hands out, and the writes this splice brought wait on
        // it -- no edge joins one write to another. A region whose value has no reader, or no
        // type, gets no gate: the writes would be carried by nothing, which is the reading this
        // function exists to prevent. The count answers how many were carried, so a caller can
        // tell.
        const gc_node_ref_t gate =
            camel::runtime::layRegionGate(draft, region, std::span<const gc_node_ref_t>(carried));
        return gate == kInvalidNodeRef ? 0 : carried.size();
    }
    for (const gc_node_ref_t id : carried) {
        draft.appendInput(camel::runtime::DraftEdgeKind::Sync, exit, id);
    }
    return carried.size();
}

/// Expands the call `atRef` where it stands: the callee's body is spliced into the call's place,
/// takes over the place the call held in its block's chain and its order edges, and the call itself
/// is gone (draft_inline.h, `inlineCallableInDraft`). The call's own arguments are the actuals, so
/// the body's parameters are bound to them; the captures of the callee come with its function value
/// -- a closure built in the graph being edited is lifted first, its captures becoming the trailing
/// arguments of the call, so they are bound the same way.
///
/// One splice, two operators: `inline(t, at, fn)` expands a call of the function value it is
/// handed, and `inline_call(t, at)` expands the call it is handed. They differ in what names the
/// callee, not in how a call is spliced, so the sequence -- find the callee, lift a closure,
/// splice, refuse where there is nothing to splice -- is written once, here.
///
/// A callee that is not known (the call goes through a parameter, or through a closure that is
/// being assembled) and a call of the graph being edited itself (a recursive call) are refused: an
/// inline that guessed either would be writing a program the source did not. Both are reported at
/// the call's own place, where the reader can see the call.
gc_node_ref_t spliceCallInDraft(
    TxnState &state, camel::runtime::GraphTransaction &transaction, gc_node_ref_t atRef,
    const char *site) {
    auto &draft                                           = transaction.edit();
    const camel::runtime::DraftNodeHeader *const atHeader = draft.header(atRef);
    if (atHeader == nullptr) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the node was removed");
    }
    if (atHeader->kind != GCNodeKind::Func && atHeader->kind != GCNodeKind::Call) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is not a call: `inline_call` expands a call, and a node that is not one has "
            "no body to splice");
    }
    if (atHeader->kind == GCNodeKind::Call &&
        !camel::runtime::devirtualizeStaticCallInDraft(state.session, transaction, atRef, true)) {
        refuseAtOrigin(
            draft.nodeOrigin(atRef),
            site,
            "the callee of the call is not known in this graph: run `std::defunctionalize` on it "
            "first");
    }
    const GCGraph *calleeGraph = draft.calleeGraphOf(atRef);
    if (calleeGraph == nullptr) {
        refuseAtOrigin(
            draft.nodeOrigin(atRef),
            site,
            "the callee of the call is not known in this graph: a call that goes through a "
            "parameter, or through a closure still being assembled, has no body to splice");
    }
    if (calleeGraph->id() == draft.id()) {
        refuseAtOrigin(
            draft.nodeOrigin(atRef),
            site,
            "the call is of the graph being edited (a recursive call): expanding it would splice "
            "the graph into itself");
    }
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Inline,
        draft.nodeOrigin(atRef));
    const camel::runtime::DraftInlineResult inlined =
        camel::runtime::inlineCallableInDraft(state.session, transaction, atRef);
    if (!inlined) {
        named.dismiss(); // no splice happened: no edit for the record or the tier to answer for
        refuseAtOrigin(
            draft.nodeOrigin(atRef),
            site,
            "the call cannot be expanded here (a callee that writes a captured variable keeps the "
            "value it hands on, and is left as it is)");
    }
    return inlined.valueExit;
}

/// `inline(t, at, fn, args…)`: the body of the function value `fn` spliced into the region `at` is
/// in, answering the node that holds the body's value. `args` are the actuals, by position: the
/// first binds the callee's first parameter and so on, and the count is the callee's parameter
/// count. An argument that is a node of the draft is the call's input at that position; any other
/// value is written into the draft as a constant of its type. `at` decides the place as well
/// (docs/design/graph-editing/edit.cn.md 3):
///
/// * `at` is the call `fn` is made at, written with no argument list -- the shape
///   `replace(call, inline(call, ...))` expands in place: the body is spliced where the call stood,
///   takes over its place in the block's chain and its order edges, and the call is gone. The
///   call's own arguments are the actuals.
/// * `at` is another statement of its block's chain -- an effect or a node that may fault, or a
/// call
///   with an argument list of its own -- it hands that place over to the code the body becomes and
///   is gone afterwards; the body's parameters are bound to `args`.
/// * `at` stands in no chain -- a pure node -- it only selects the region: the body lands in an
///   Inline region inside `at`'s, and `at` itself and its readers are left as they are. The body's
///   writes are writes of the region it landed in, so that region's exit `GATE` waits for them
///   (`hangSplicedStatements`); where they run among the accesses already there is `order`'s to
///   say, which is the caller's (the operator writes no order edge into that region).
///
/// Only a function value that captures nothing is expanded: the captures of a callee are values of
/// the frame the value was made in, and a splice into another graph cannot name them. So is a
/// function value that takes `with` parameters, which a call carries and an argument list cannot.
/// The argument types and their visibility in `at`'s region are the commit's to check, not this
/// operator's: no predicate states them, and guessing would be a second type checker.
slot_t inlineKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.inline";
    const auto *at          = norm.get<Handle *>(0);
    // `inline` splices a function's body into the graph: a shape change, which a saturation's block
    // does not write (README 16.2's row for adding a writing by splicing is not implemented yet;
    // the operation is refused rather than half-done).
    refuseInSaturateAction(at, site, "inline");
    TxnState &state         = openState(at, site);
    auto *function          = norm.get<::Function *>(1);
    GCGraph *calleeGraph    = function != nullptr ? function->graph() : nullptr;
    if (calleeGraph == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the function value has no graph to expand");
    }
    if (!calleeGraph->closureNodes().empty()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the function value captures variables: run `std::defunctionalize` on it and expand "
            "the call it leaves");
    }
    // The function value may be another than the transaction's base (a pass holds the function it
    // was handed and the library function value it calls): the draft has to see the graphs its
    // graph and table reach to name it.
    if (function != state.function) {
        state.session.adoptFunction(*function);
    }
    auto [transaction, atRef]                             = draftOf(at, site);
    auto &draft                                           = transaction.edit();
    const camel::runtime::DraftNodeHeader *const atHeader = draft.header(atRef);
    const bool atIsCall = atHeader != nullptr && (atHeader->kind == GCNodeKind::Func ||
                                                  atHeader->kind == GCNodeKind::Call);
    if (atIsCall) {
        if (atHeader->kind == GCNodeKind::Call && !camel::runtime::devirtualizeStaticCallInDraft(
                                                      state.session,
                                                      transaction,
                                                      atRef,
                                                      true)) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the callee of the call is not known in this graph: run `std::defunctionalize` on "
                "it first");
        }
    }
    // `at` is the call this very function is made at: its arguments are the actuals, and the splice
    // does the whole of the expansion -- the body takes the call's place in the chain and the order
    // edges, and the call is erased (draft_inline.h, inlineCallableInDraft). A call of *another*
    // function is a statement like any other and takes the branch below: what is expanded there is
    // the function value the operator was given. Written with an argument list, the operator is
    // asked for those arguments and not for the call's: the call is then a statement like any other
    // and the body takes its place (the branch below), which is the same reading of `at`.
    const size_t givenArgs = norm.size() > 2 ? norm.size() - 2 : 0;
    if (atIsCall && givenArgs == 0 && draft.calleeGraphOf(atRef) == calleeGraph) {
        const gc_node_ref_t valueExit = spliceCallInDraft(state, transaction, atRef, site);
        return toSlot(
            Handle::createInTransaction(transaction, valueExit, at->draft(), mm::autoSpace()));
    }
    // A call takes up a place in the chain only by the rule's own words (design principles 3.1): it
    // is not a node whose place a statement holds, so there is nothing for the body to take over.
    // Guessing one would put the body beside the call and leave the call's value read, which is not
    // what the writer asked for -- and a call of *this* function was spliced above. So the operator
    // refuses, and says where the call stands.
    if (atIsCall) {
        refuseAtOrigin(
            draft.nodeOrigin(atRef),
            site,
            "the node is a call of a function, and a call has no place of its own for a body to "
            "take "
            "over: `inline` splices a function at a call of that same function, or at a node whose "
            "place a statement holds. Pass the call this function is made at, or `replace` the "
            "call "
            "with the value it should leave");
    }
    // Every other `at`: the body is made as a call of its own, `args` are that call's actuals, and
    // the call is spliced where `at` stands. An argument that is a node of the draft is the call's
    // input at its position; any other value is written into the draft as a constant of its type,
    // which is what a value written into a graph is (design principles 2.3: a closure `(y) => f(3,
    // y)` is how a constant is specialized in, and `add_constant` was the `inline(at, () => v)`
    // case of the same).
    //
    // The argument types are asked here, and the relation is the one the commit's own checks use
    // for a call's arguments: `camel::runtime::typesCompatible` (camel/runtime/type_agreement.h),
    // which is what `EdgeChecker::checkCall` asks. Asking it here as well is the readable refusal:
    // a `string` argument written into a `float` parameter reaches the graph as an operator node
    // whose inputs are the wrong types, and the step that wrote the argument can still say which
    // argument it was.
    //
    // Whether every argument is *visible* in `at`'s region stays the commit's: that is a question
    // about the graph after the splice, and no operator answers it.
    if (!calleeGraph->withPorts().empty()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the function value takes `with` parameters: expand it at a call of it, which carries "
            "them");
    }
    if (givenArgs != calleeGraph->normPorts().size()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            std::format(
                "the function value takes {} argument(s), {} were given",
                calleeGraph->normPorts().size(),
                givenArgs));
    }
    const camel::core::type::FunctionType *const calleeType = calleeGraph->funcType();
    std::vector<gc_node_ref_t> actuals;
    actuals.reserve(givenArgs);
    for (size_t i = 2; i < norm.size(); ++i) {
        camel::core::type::Type *const argType = norm.type(i);
        if (argType == nullptr) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "an argument has no type at this call");
        }
        camel::core::type::Type *const paramType =
            calleeType != nullptr && i - 2 < calleeType->normTypesCount()
                ? calleeType->normTypeAt(i - 2)
                : nullptr;
        // A node argument stands at the parameter as the value the node carries, so the type the
        // parameter is asked about is that node's value type and not the handle type `Node`: a
        // handle names a place in the draft, and what a splice writes into the graph is the value
        // at that place (design `graph-editing` 2: `inline(out, …, out)` hands the inserted body
        // the value `out` carries). The node's value type is the draft's own answer for it, because
        // a program's `nodes(d)` hands out a node without one: the handle says nothing about the
        // value, and reading it off the handle would only refuse a node whose value the draft
        // knows. A parameter that is itself a handle keeps meeting the handle: those arguments are
        // handle values, and no value stands for them.
        const bool argIsNode                   = HandleType::is(argType, HandleKind::Node);
        const auto *argHandle                  = argIsNode ? norm.get<Handle *>(i) : nullptr;
        camel::core::type::Type *judgedArgType = argType;
        if (argIsNode && argHandle != nullptr && paramType != nullptr &&
            !HandleType::is(paramType, HandleKind::Node)) {
            const camel::runtime::DraftNodeHeader *const argHeader =
                draft.header(argHandle->index());
            if (argHeader != nullptr && argHeader->dataType != nullptr) {
                judgedArgType = argHeader->dataType;
            }
        }
        // The judgement is the seal's own `typesCompatible` (camel/runtime/type_agreement.h), the
        // one `EdgeChecker::checkCall` and `checkOperator` ask -- so the argument a splice writes
        // and the commit that reads it back are two askings of one question, not two rules. Before
        // this the operator carried its own rule (`castSafetyFrom != Forbidden`), and the two could
        // say different things about one edge.
        if (paramType != nullptr && judgedArgType != nullptr &&
            !camel::runtime::typesCompatible(paramType, judgedArgType)) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                std::format(
                    "argument {} of the argument list has type {}, the function value's parameter "
                    "is {}",
                    i - 1,
                    judgedArgType->toString(),
                    paramType->toString()));
        }
        if (argIsNode) {
            const auto *handle = argHandle;
            if (handle == nullptr || handle->transaction() != &transaction) {
                err::throwRuntimeFault(
                    err::RuntimeDiag::InvalidArgument,
                    site,
                    "an argument that is a node is not a node of the graph this edit is making");
            }
            actuals.push_back(handle->index());
            continue;
        }
        actuals.push_back(draft.materializeStaticValue(norm.slot(i), argType));
    }
    camel::core::type::Type *const valueType =
        calleeGraph->funcType() != nullptr ? calleeGraph->funcType()->loweredExitType() : nullptr;
    if (valueType == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the function value has no result type");
    }
    const bool takesPlace = camel::runtime::occupiesChainPlace(draft, atRef);
    if (takesPlace && !camel::passes::generic::isReplaceable(transaction, atRef)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node anchors its graph (an exit, an output, a return or the end of a branch arm)");
    }
    // The call the body is spliced out of: the splice replaces a call node by the body it names, so
    // the place is written on this call and the splice hands it on to the body's own code. The
    // region is `at`'s either way -- that is the one thing `at` always says. What the splice makes
    // is every node from `slotsBefore` on, which is what a caller that has to keep the body's
    // effects alive reads.
    // The kind this splice is (`inline`, the table's row 5) and where it was written: the splice
    // puts a callee's accesses into a region, which is what both questions are about, so the record
    // naming `inline` keeps them both asked.
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Inline,
        draft.nodeOrigin(atRef));
    const size_t slotsBefore = draft.nodeSlotCount();
    const gc_node_ref_t call = draft.addFuncNode(calleeGraph->id(), valueType);
    draft.setNodeRegion(call, draft.nodeRegion(atRef));
    draft.setNodeOrigin(call, draft.nodeOrigin(atRef));
    // The actuals are the call's ordinary inputs, in the order they were written: the splice binds
    // them to the callee's parameters in that order (draft_inline.cpp, orderedFuncActualInputs).
    for (const gc_node_ref_t actual : actuals) {
        draft.appendInput(camel::runtime::DraftEdgeKind::Data, call, actual);
    }
    if (takesPlace) {
        draft.takeStatementPlace(atRef, call);
    }
    const camel::runtime::DraftInlineResult inlined =
        camel::runtime::inlineCallableInDraft(state.session, transaction, call);
    if (!inlined) {
        named.dismiss(); // nothing was spliced: no edit for the record or the tier to answer for
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the function's body cannot be spliced into this graph");
    }
    if (takesPlace) {
        // The statement is gone and the body's value is what it held: the node `at` named is
        // replaced by the code the body became.
        draft.replaceAllValueUses(atRef, inlined.valueExit);
        draft.replaceCompletionRefs(atRef, inlined.valueExit);
        draft.eraseNode(atRef);
    } else {
        // `at` stands in no chain, so the body's value has no reader and nothing in the block
        // reaches the region the body landed in. What it writes is a write of the region it landed
        // in all the same, and that region's exit `GATE` is what makes the region wait for it; the
        // ordering among the accesses already there is still `order`'s to say.
        hangSplicedStatements(draft, atRef, slotsBefore);
    }
    return toSlot(
        Handle::createInTransaction(transaction, inlined.valueExit, at->draft(), mm::autoSpace()));
}

/// `inline_call(t, at)`: the call `at` is expanded where it stands -- the callee's body is spliced
/// into the call's place, its parameters bound to the call's arguments and its captures carried in
/// by the function value -- and the node that holds the body's value is what the operator answers.
/// The call is gone afterwards, and the body has its place in the block's chain and its order edges
/// (docs/design/graph-editing/edit.cn.md 3).
///
/// It is the same splice `inline(t, at, fn)` makes, asked with the call alone: the callee is
/// whatever graph that call names, read the way `callee(at)` reads it, and not a function value the
/// caller already had. The rules a call is expanded under are therefore the splice's own
/// (`spliceCallInDraft`): a callee that cannot be determined and a call of the graph being edited
/// are refused at the call's place, and the edit is one `Inline` edit.
/// @fails fault `InvalidArgument` when the node is not a call, when its callee is not known in this
/// graph, or when the call is of the graph being edited
slot_t inlineCallKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site       = "graph.inline_call";
    const auto *at                = norm.get<Handle *>(0);
    refuseInSaturateAction(at, site, "inline");
    TxnState &state               = openState(at, site);
    auto [transaction, atRef]     = draftOf(at, site);
    const gc_node_ref_t valueExit = spliceCallInDraft(state, transaction, atRef, site);
    return toSlot(
        Handle::createInTransaction(transaction, valueExit, at->draft(), mm::autoSpace()));
}

/// `fuse(consumer)`: the for-loop `consumer` and the stream-delivering loop that is its iteration
/// space become one loop in the consumer's place, whenever the fused loop can hand on exactly the
/// value the consumer handed on. A shape the primitive does not recognise answers nothing and
/// leaves the draft as it was; what is not a for loop at all is refused here, before any edit.
/// @fails fault `InvalidArgument` when the node is not a for loop, when it was removed, when it
/// belongs to another graph, or when the draft is over
slot_t fuseKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site                             = "graph.fuse";
    const auto *consumer                                = norm.get<Handle *>(0);
    TxnState &state                                     = openState(consumer, site);
    auto [transaction, consumerRef]                     = draftOf(consumer, site);
    auto &draft                                         = transaction.edit();
    refuseInSaturateAction(consumer, site, "fuse");
    const camel::runtime::DraftNodeHeader *const header = draft.header(consumerRef);
    if (header == nullptr || !draft.alive(consumerRef)) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the node was removed");
    }
    if (header->kind != GCNodeKind::Loop) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the node is not a loop: `fuse` takes the consuming for loop");
    }
    const camel::runtime::LoopView view(draft, consumerRef);
    if (view.kind() != camel::core::LoopKind::For &&
        view.kind() != camel::core::LoopKind::ForWhile) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the loop has no iteration space: `fuse` takes the consuming for loop");
    }
    const camel::runtime::GraphDraft::NamedEdit named(
        draft,
        camel::runtime::EditKind::Fuse,
        draft.nodeOrigin(consumerRef));
    std::optional<gc_node_ref_t> fused;
    try {
        fused = camel::runtime::fuseLoopConsumer(draft, consumerRef);
    } catch (const std::exception &failure) {
        named.dismiss();
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, failure.what());
    }
    if (!fused) {
        named.dismiss();
        return NullSlot;
    }
    Handle *fusedNode =
        Handle::createInTransaction(transaction, *fused, consumer->draft(), mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(fusedNode),
        TupleType::nullable(HandleType::get(HandleKind::Node)));
    // The answer's box holds the node; the hold the making took is given back.
    fusedNode->releaseCount();
    return answer;
}

/// `callee_is_self(t, at)`: whether the call `at` names the graph it is being edited in -- the
/// recursive call `inline_call` refuses. It asks the question `spliceCallInDraft` asks before that
/// refusal (`calleeGraphOf` against the draft's own id), as a read and without an edit, so a pass
/// that walks the calls of a draft leaves such a call as it is instead of asking for a splice that
/// would fault.
///
/// Every other node answers `false` and none of them refuses: a node that is not a call, a call
/// whose callee is not known (through a parameter, or a closure still being assembled), and a node
/// of a published graph all name no graph that is being edited, so the answer to the question the
/// operator asks is no. `inline_call` is where those calls are refused; this read is not a second
/// place for the same refusal, and a pass reads it as "leave this one alone" or "expand it".
slot_t calleeIsSelfKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *at = norm.get<Handle *>(0);
    if (at->transaction() == nullptr) {
        return toSlot(false);
    }
    auto &draft                                         = at->transaction()->graph();
    const camel::runtime::DraftNodeHeader *const header = draft.header(at->index());
    if (header == nullptr || !draft.alive(at->index()) ||
        header->kind != camel::runtime::GCNodeKind::Func) {
        return toSlot(false);
    }
    const camel::runtime::GCGraph *callee = draft.calleeGraphOf(at->index());
    return toSlot(callee != nullptr && callee->id() == draft.id());
}

/// `outline(t, ns)`: the group `ns` of one graph becomes a graph of its own and a call of it takes
/// the place of the value the group handed on; that call is what the operator answers. It is
/// `inline`'s reverse (docs/design/graph-editing/edit.cn.md 3), and the graph it makes is a
/// graph this transaction *made* -- in no program before the edit -- so the commit delivers it
/// through `noteMadeGraph` and not through what the drafts reach (2.5, 8.1).
///
/// What the group's boundary has to be, and how the graph is built from it, is
/// `camel::runtime::outlineDraftNodes` (draft_outline.h): a group of operations whose values come
/// from outside it and go out through one node, no anchor, no access, no ordering or chain place.
/// The boundary is read before anything is made, so a group that is not that is refused with the
/// rule it broke and the draft is as the operator found it.
slot_t outlineKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.outline";
    auto *array             = norm.get<Array *>(0);
    const size_t count      = array->size();
    if (count == 0) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the group is empty");
    }
    std::vector<gc_node_ref_t> group;
    group.reserve(count);
    camel::runtime::GraphId graphId = camel::runtime::GraphId::Invalid;
    for (size_t i = 0; i < count; ++i) {
        auto *handle = array->get<Handle *>(i);
        if (handle == nullptr || handle->kind() != HandleKind::Node) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the group holds a node that is no node");
        }
        // Every node of the group is read through the draft: a group of a published program is no
        // group an edit can take out of it.
        if (handle->transaction() == nullptr) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "a node of the group is a node of a published program, and no edit changes a "
                "program");
        }
        if (graphId == camel::runtime::GraphId::Invalid) {
            graphId = handle->graph();
        } else if (graphId != handle->graph()) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the group names nodes of two graphs: a group is outlined out of one graph");
        }
        group.push_back(handle->index());
    }
    // The session, from a node of the group: every handle a draft answered carries it.
    refuseInSaturateAction(array->get<Handle *>(0), site, "outline");
    TxnState &state = openState(array->get<Handle *>(0), site);
    auto *graph     = state.base->graph(graphId);
    if (graph == nullptr) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the graph does not exist");
    }
    auto &transaction = state.session.edit(graph);
    for (const gc_node_ref_t ref : group) {
        if (!transaction.edit().alive(ref)) {
            err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "a node was removed");
        }
    }
    const std::string name =
        std::format("{}$outline{}", graph->name(), static_cast<unsigned>(std::ranges::min(group)));
    // The kind this edit is (`outline`, the table's row 6) and where it was written: the group it
    // moves out is pure by the boundary it is judged by (`outlineDraftNodes` refuses a group that
    // carries an access), so the call it leaves carries none either -- the effect question is
    // answered by the theorem, and the pairs it leaves are read by the order question, which the
    // record keeps asked.
    camel::runtime::GraphDraft::NamedEdit named(
        transaction.edit(),
        camel::runtime::EditKind::Outline,
        transaction.edit().nodeOrigin(group.front()));
    try {
        const camel::runtime::DraftOutlineResult outlined =
            camel::runtime::outlineDraftNodes(state.session, transaction, group, name);
        // A node the graph did not have: the call the group's value is now read from, whose callee
        // is the graph this edit made (read back with `callee`).
        return toSlot(
            Handle::createInTransaction(
                transaction,
                outlined.call,
                array->get<Handle *>(0)->draft(),
                mm::autoSpace()));
    } catch (const mm::MemoryExhausted &) {
        throw;
    } catch (const std::exception &failure) {
        named
            .dismiss(); // the boundary refused the group: nothing was outlined, so nothing happened
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, failure.what());
    }
}

/// Whether a declared parameter takes no port: it is typed `()`, the empty tuple. The count shape
/// the commit's port check reads (`EdgeChecker::checkPortTypes`,
/// src/kernel/runtime/graph_edges.cpp): a parameter of the empty tuple is an answer rather than an
/// argument, and a graph that takes nothing for it holds no port.
bool declaresNoPort(const camel::core::type::Type *type) {
    if (type == nullptr || type->code() != TypeCode::Tuple) {
        return false;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
    return tuple->size() == 0;
}

/// Whether a port node carries the value of the type a declaration names for that place: both read
/// by value (a `var` parameter holds the variable and is typed by its value), judged by the one
/// relation a value and the place it goes into hold (`typesCompatible`).
bool portCarriesType(
    const camel::runtime::GraphDraft &draft, gc_node_ref_t port, const Type *declared) {
    const camel::runtime::DraftNode *const node = draft.node(port);
    if (node == nullptr || node->header.dataType == nullptr || declared == nullptr) {
        return false;
    }
    return camel::runtime::typesCompatible(
        camel::core::type::valueTypeOf(const_cast<Type *>(declared)),
        camel::core::type::valueTypeOf(node->header.dataType));
}

/// Whether the ports the draft's root graph holds are the parameters the declaration the block
/// states names: a port at every place a declared parameter takes one (a `()` parameter takes
/// none), of the parameter's type, and a port for each declared `with` parameter. The block head is
/// what writes the signature the commit publishes, so the ports the graph holds have to be the
/// parameters that signature names; a declared parameter with no port node is the shape this
/// refuses, because a caller handing an argument at that place would have nothing to bind it to.
/// The commit's own port check answers the other direction after the fact (a graph taking more
/// ports than its signature names, `EdgeChecker::checkPortTypes`).
bool portsMatchDeclaration(
    const camel::runtime::GraphDraft &draft, const camel::core::type::FunctionType &declaration) {
    const auto with = draft.withPorts();
    if (with.size() < declaration.withTypesCount()) {
        return false;
    }
    for (size_t i = 0; i < declaration.withTypesCount(); ++i) {
        if (!portCarriesType(draft, with[i], declaration.withTypeAt(i))) {
            return false;
        }
    }
    const auto norm = draft.normPorts();
    size_t taken    = 0;
    if (norm.size() == declaration.normTypesCount()) {
        for (size_t i = 0; i < norm.size(); ++i) {
            if (!portCarriesType(draft, norm[i], declaration.normTypeAt(i))) {
                return false;
            }
        }
        return true;
    }
    for (size_t i = 0; i < declaration.normTypesCount(); ++i) {
        if (declaresNoPort(declaration.normTypeAt(i))) {
            continue;
        }
        if (taken >= norm.size()) {
            return false;
        }
        if (!portCarriesType(draft, norm[taken], declaration.normTypeAt(i))) {
            return false;
        }
        ++taken;
    }
    return taken == norm.size();
}

/// The changed function (of the type that was opened, `F`), or the error value `GraphInvalid` when
/// a graph it edited breaks an invariant (the message names it). The transaction is over either
/// way. The commit is a value: it never installs the context's program, whoever the transaction
/// was opened on (design principles 10.1: a transform gives a new value and changes nothing
/// another holder sees). Only the pass driver installs a program, the one a pass hands on
/// (src/kernel/execute/camel_pass.cpp).
slot_t commitKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    // The draft the edits were written through is the argument: it is the one value that holds the
    // session, and it is what `open` answered (design 15.3 has no transaction value to pass).
    auto *draft = norm.get<Handle *>(0);
    if (draft->draft() != nullptr) {
        auto *wrapper = static_cast<ForeignResourceObject *>(draft->draft());
        if (wrapper->disposed()) {
            return makeErrorAt(
                std::source_location::current(),
                "TxnUsed",
                "the draft was committed or aborted already",
                "<graph::commit>");
        }
        auto *state                 = wrapper->resourceAs<TxnState>();
        const TupleType *resultType = asFallible(norm.resultType());
        ASSERT(resultType != nullptr, "commit answers an F!");
        // The declaration this commit answers for: `G`, the type the call states for it. An `edit`
        // block states the type its position wrote (design `graph-editing` 2: the expectation is
        // the declaration the commit answers for); a program's `commit(d)` states none, and then
        // the declaration is the function the draft holds -- the one that was opened -- which is
        // what `commit` has always answered for. One entry, one judge: the kernel below passes the
        // declaration it was given and no path judges a published body against a type it was not
        // asked about.
        const Type *payload     = resultType->payloadType();
        const auto *declaration = payload != nullptr && payload->code() == TypeCode::Function
                                      ? static_cast<const FunctionType *>(payload)
                                      : static_cast<const FunctionType *>(state->functionType);
        // A declaration is stated when the call asked for a type other than the one the draft was
        // opened on -- asking for the same type adds no question the commit does not already ask.
        // The whole type is compared, the resources it names included: a block whose position
        // writes the same parameters and another clause is stating the effect question, and that is
        // the question its clause decides. A stated declaration is also the signature the commit
        // publishes: the head writes the type its value makes (design `graph-editing` 1), so a
        // block that adds a parameter port states the widened type there and the published graph
        // is that function. The session writes the stated declaration onto the root draft
        // (`RuntimeGraphDraftSession::commit`, src/kernel/runtime/draft_session.cpp), and the
        // commit's own checks -- ports, the returned value, effects, order -- answer the body
        // against it. The head is the one entry that writes a signature for an edit; no operator
        // does.
        const bool declarationStated = payload != nullptr && state->functionType != nullptr &&
                                       !payload->equals(state->functionType);
        // Before the commit publishes the stated type, the ports the draft holds must be the
        // parameters that declaration names: a graph whose ports are not its declaration's
        // parameters is not the function the block declares (`add_param` writes a port the
        // declaration has to name, `d.ports` writes the list the declaration has to be the list
        // of). The refusal is the declaration's, worded as the commit words the same question
        // below; a graph that takes an argument no port binds is not a graph a commit can publish
        // under the stated type.
        slot_t result;
        if (declarationStated && declaration != nullptr &&
            !portsMatchDeclaration(state->session.rootDraft().edit(), *declaration)) {
            state->done = true;
            result      = makeErrorAt(
                std::source_location::current(),
                "GraphInvalid",
                camel::runtime::commitViolationMessage(
                    "graph::commit",
                    camel::runtime::CommitViolation{
                        .check = camel::runtime::CommitCheck::DeclaredSignature,
                        .text  = std::string(
                                     "the published graph is not usable where the block's "
                                     "declaration is used: ") +
                                 camel::core::type::typeToString(state->functionType)}),
                "<graph::commit>");
            wrapper->dispose();
            return result;
        }
        try {
            if (state->function != nullptr && !state->session.hasEdits() && !declarationStated) {
                // Nothing was edited and the block states no other type: the function the draft was
                // opened on is the answer, so an edit that changes nothing leaves the function it
                // was given.
                state->done = true;
                // Reading the held function after `dispose()` is a use-after-free: the wrapper owns
                // the state, and disposing it frees the graph the function points into.
                const slot_t held = toSlot(state->function);
                wrapper->dispose();
                return makeOkAt(std::source_location::current(), held, resultType);
            }
            const Program *committed = state->session.commit(declaration, declarationStated);
            const auto *published = committed != nullptr ? committed->root()->funcType() : nullptr;
            if (declaration != nullptr && published != nullptr &&
                !declaration->assignableFrom(const_cast<FunctionType *>(published))) {
                // The second of the declaration's questions: what the commit published is not
                // usable where the block's declaration is used. It is a usability question and not
                // an identity one (design principles 7.2): a body that writes fewer resources than
                // the declaration names goes through, and one that writes past it is refused -- the
                // published type in the words below names the resources it reaches. Answered here,
                // at the same entry, so no commit answer is asked twice and none is asked
                // elsewhere. The refusal is the value this `commit` hands back, worded as the
                // diagnostic words it: a stored run-time diagnostic would end the run before the
                // program could read the value (design `graph-editing` 6.4: the block's value is
                // the error value).
                result = makeErrorAt(
                    std::source_location::current(),
                    "GraphInvalid",
                    camel::runtime::commitViolationMessage(
                        "graph::commit",
                        camel::runtime::CommitViolation{
                            .check = camel::runtime::CommitCheck::DeclaredSignature,
                            .text  = std::string(
                                         "the published graph is not usable where the block's "
                                         "declaration is used: ") +
                                     camel::core::type::typeToString(published)}),
                    "<graph::commit>");
            } else {
                result = functionOf(*state, committed, resultType);
            }
        } catch (const mm::MemoryExhausted &) {
            throw;
        } catch (const camel::runtime::GraphCommitRefused &refused) {
            // The two commit checks of analysis 4.1 refused the graphs this commit changed. The
            // refusal is this `commit`'s value, not a fault: a commit that cannot keep its
            // promises answers an error value, and the program decides what to do with it (design
            // `graph-editing` 6.4). It is worded as the reading words it, so a commit in a pass and
            // one in a block say one thing.
            result = makeErrorAt(
                std::source_location::current(),
                "GraphInvalid",
                camel::runtime::commitViolationMessage("graph::commit", refused.violation()),
                "<graph::commit>");
        } catch (const std::exception &failure) {
            result = makeErrorAt(
                std::source_location::current(),
                "GraphInvalid",
                failure.what(),
                "<graph::commit>");
        }
        state->done = true;
        wrapper->dispose();
        return result;
    }
    return makeErrorAt(
        std::source_location::current(),
        "GraphInvalid",
        "the graph is no draft: only `open` makes one",
        "<graph::commit>");
}

slot_t graphOfKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    auto *function = norm.get<::Function *>(0);
    // The handle reads one whole-program closure of the value: its graph and the tables that
    // resolve the names its calls carry. A value without a table of its own -- a graph a transform
    // made, or a function a commit returned -- reads the program it names; its closure is that
    // program's tables and graphs. A value with a table reads a closure held for the handle's own
    // lifetime. The handle pins the closure, so the hold ends with this call while the handle keeps
    // the program rooted.
    const camel::runtime::Program *owner =
        function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
                  *function->graph(),
                  function->envTable())
            : nullptr;
    camel::runtime::ProgramHold ownerHold(ctx, owner);
    camel::runtime::ProgramHold closure;
    const camel::runtime::Program *program = owner;
    if (function->envTable() != nullptr) {
        closure = camel::runtime::ProgramHold(ctx, ctx.reserveProgram());
        camel::runtime::ProgramGraphHold(*closure).holdClosureOf(*function);
        closure->setContext(ctx.handle());
        program = closure.get();
    }
    return toSlot(
        Handle::create(
            HandleKind::Graph,
            function,
            program,
            function->graph() != nullptr ? function->graph()->id()
                                         : camel::runtime::kInvalidGraphId,
            0,
            nullptr,
            mm::autoSpace()));
}

/// The node a transaction added for `value` in `graph`. A string is copied into the permanent
/// space first: the draft's static slots are raw references outside the object graph, and a
/// transaction value that has become old may not be traced at every safepoint (its wrapper is
/// not moved, and a foreign resource's references are visited when the wrapper is). The
/// permanent space is never collected nor moved, so the new value is safe without that tracing;
/// a number is the slot itself. The transaction's tracer handles the other static values a
/// draft holds (TxnState's descriptor, `traceStaticSlots`).
slot_t addConstantKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.add_constant";
    const auto *handle      = norm.get<Handle *>(0);
    TxnState &state         = openState(handle, site);
    Type *type              = norm.type(1);
    if (handle->kind() != HandleKind::Graph || handle->closure() != state.base) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph belongs to another program than the draft");
    }
    auto *graph = state.base->graph(handle->graph());
    if (graph == nullptr) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the graph does not exist");
    }
    slot_t value = norm.slot(1);
    if (type->code() == TypeCode::String) {
        auto *text = fromSlot<::String *>(value);
        value = toSlot<::String *>(static_cast<::String *>(text->clone(mm::permSpace(), type)));
    }
    auto &transaction                      = state.session.edit(graph);
    auto &draft                            = transaction.edit();
    const camel::runtime::gc_node_ref_t id = draft.materializeStaticValue(value, type);
    // The node was just made in the draft, so the handle names the transaction and the draft that
    // holds it: naming the program would claim a published node that is not there.
    return toSlot(Handle::createInTransaction(transaction, id, handle->draft(), mm::autoSpace()));
}

// The fixed operators of a transaction: their signature is in stdlib/graph.cml, so the table
// carries the kernel of each name and nothing else.
struct TxnOp {
    const char *name;
    operator_t kernel;
};

const std::vector<TxnOp> &txnOps() {
    static const std::vector<TxnOp> ops = {
        {"open", openKernel},
        {"replace", replaceKernel},
        {"replace_input", replaceInputKernel},
        {"equate", equateKernel},
        {"writings", writingsKernel},
        {"same_value", sameValueKernel},
        {"erase", eraseKernel},
        {"merge_attributes", mergeAttributesKernel},
        {"commit", commitKernel},
        {"eval", evalKernel},
        {"order", orderKernel},
        {"inline", inlineKernel},
        {"inline_call", inlineCallKernel},
        {"fuse", fuseKernel},
        {"callee_is_self", calleeIsSelfKernel},
        {"outline", outlineKernel},
        {"add_param", addParamKernel},
        {"set_draft_exit", setDraftExitKernel},
        {"set_draft_ports", setDraftPortsKernel},
        {"set_draft_port", setDraftPortKernel},
    };
    return ops;
}

} // namespace

/// The graph handles of the draft: the function's own graph and every graph it reaches, each as
/// the draft of that graph, so a node read through one of them is a node an edit changes.
void requireOpenDraft(const Handle *handle, const char *site) {
    const auto *wrapper = static_cast<const ForeignResourceObject *>(handle->draft());
    if (wrapper != nullptr && wrapper->disposed()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the draft was committed or aborted already");
    }
}
RuntimeGraphDraftSession &draftSessionOf(const Handle *handle, const char *site) {
    return openState(handle, site).session;
}
std::vector<Handle *> draftGraphHandles(const Handle *draftHandle, const char *site) {
    TxnState &state = openState(draftHandle, site);
    auto *wrapper   = static_cast<ForeignResourceObject *>(draftHandle->draft());
    auto *root      = state.base != nullptr ? state.base->graph(draftHandle->graph()) : nullptr;
    if (root == nullptr) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the graph does not exist");
    }
    auto graphs = camel::runtime::collectReachableGraphs(*state.base, root);
    std::sort(graphs.begin(), graphs.end(), [](const auto *a, const auto *b) {
        return toValue(a->id()) < toValue(b->id());
    });
    std::vector<Handle *> items;
    for (auto *graph : graphs) {
        auto &transaction = state.session.edit(graph);
        items.push_back(
            Handle::createDraft(transaction, wrapper, state.base, graph->id(), mm::autoSpace()));
    }
    return items;
}

const std::unordered_map<std::string, operator_t> &txnKernels() {
    static const std::unordered_map<std::string, operator_t> kernels = [] {
        std::unordered_map<std::string, operator_t> out;
        for (const TxnOp &op : txnOps()) {
            out.emplace(op.name, op.kernel);
        }
        out.emplace("graph_of", graphOfKernel);
        out.emplace("add_constant", addConstantKernel);
        return out;
    }();
    return kernels;
}

} // namespace camel::graphmod
