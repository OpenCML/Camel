// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The deletion permission: whether a rule may drop a computation (design principles 11.1).

#include "camel/runtime/operator_instance.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/writings.h"

#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/graph_txn.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace camel::runtime {

/// Why the selected local guards do not admit discarding `node`, and the node of its computation
/// the scan stopped at; nullopt when deleting it is admitted. Unknown calls and control-region
/// summaries are conservative. This is not an exact execution-set analysis: outside users may keep
/// a discarded binding running.
///
/// One question here is not the caller's to answer: whether the computation is an external access
/// or a write of a variable that outlives the running function (design principles 11.1). Those are
/// kept by the region or the exit that holds them, and only the graph interface's dedicated
/// effect-deleting operation removes one, so this engine refuses the discard instead of letting a
/// guard decide it: `protect_order` reaches the order a computation carries and not them, and
/// `protect_faults` is what the caller still chooses. A computation whose value nobody reads and
/// which does neither is the one the guards are about.
///
/// The refusal names its law or guard for `why_not` (design principles 11.2, 11.1): the delete law
/// allows only a computation that writes no resource to be deleted, and the two guards are the
/// caller's selection. The fact is the condition that refused, not a guess at the caller's intent.
std::optional<DraftWritings::DeletionRefusal> DraftWritings::deletionRefusal(gc_node_ref_t node) {
    std::vector<gc_node_ref_t> work{node};
    std::vector<gc_node_ref_t> seen;
    while (!work.empty()) {
        const gc_node_ref_t at = work.back();
        work.pop_back();
        if (std::find(seen.begin(), seen.end(), at) != seen.end()) {
            continue;
        }
        seen.push_back(at);
        const auto *h = draft_.header(at);
        if (h == nullptr || !draft_.alive(at)) {
            continue;
        }
        // The order guard keeps the computations whose place in the order is not the program's to
        // drop: one that carries an ordering edge, one something waits on, one whose value is
        // written in place. It asks only when the fault guard is selected too -- the conservative
        // compatibility guard the two selections have always bought together.
        if (protection_.order && protection_.faults &&
            (carriesOrdering(draft_, at) || !draft_.waitInputsOf(at).empty() ||
             writtenInPlace(at))) {
            DeletionRefusal refusal;
            refusal.kind = DeletionRefusal::Kind::Order;
            refusal.at   = at;
            if (carriesOrdering(draft_, at)) {
                refusal.fact = DeletionRefusal::Fact::CarriesOrdering;
            } else if (!draft_.waitInputsOf(at).empty()) {
                refusal.fact = DeletionRefusal::Fact::WaitedOn;
            } else {
                refusal.fact = DeletionRefusal::Fact::WrittenInPlace;
            }
            return refusal;
        }
        if (protection_.faults && nodeMayFault(draft_, at, true)) {
            return DeletionRefusal{
                DeletionRefusal::Kind::Fault,
                DeletionRefusal::Fact::MayFault,
                at};
        }
        // The effect itself, which no selected guard may take away (9.7): an external access, a
        // write of state the program owns, or a write of a value the program keeps in a variable.
        // `writtenInPlace` is the tree's answer to "some user writes this value" -- the cell a
        // variable lives in, or an argument an operator or a `var` parameter writes -- which is the
        // write that outlives the call when the variable is not this function's own. A call, a
        // loop, a branch and an each carry no local summary, so they are kept as if they had one:
        // an each is a repetition whose rounds may write, and nothing local says they do not.
        //
        // A write of the program's own state is its own case, and its judgement is
        // `camel::runtime::deadWriteOnceUnread` -- `deadWrite` with the reads set aside, because
        // the reads this deletion takes away are what the rule is doing. It is asked on the draft,
        // from the same implementation the pass boundary's check and the generic rewrite's keeper
        // answer from, so the three cannot disagree (design principles 11.1).
        bool effect = false;
        std::optional<DeletionRefusal::Fact> fact;
        const auto first = [&](DeletionRefusal::Fact f) {
            if (!fact) {
                fact = f;
            }
        };
        if (writtenInPlace(at)) {
            first(DeletionRefusal::Fact::WriteOutlivesCall);
            effect = true;
        }
        if (h->kind == GCNodeKind::Oper) {
            const auto bytes = draft_.payloadOf(at);
            if (bytes.size() < sizeof(GCOperBody)) {
                first(DeletionRefusal::Fact::NoSummary);
                effect = true;
            } else if (
                !camel::core::OperatorTable::instance().mayBeRecomputed(
                    reinterpret_cast<const GCOperBody *>(bytes.data())->oper) &&
                !camel::runtime::deadWriteOnceUnread(draft_, at)) {
                first(DeletionRefusal::Fact::WritesResource);
                effect = true;
            }
        } else if (
            h->kind == GCNodeKind::Call || h->kind == GCNodeKind::Func ||
            h->kind == GCNodeKind::Loop || h->kind == GCNodeKind::Pick ||
            h->kind == GCNodeKind::Each) {
            first(DeletionRefusal::Fact::NoSummary);
            effect = true; // No local summary proves these computations effect-free.
        }
        if (effect) {
            DeletionRefusal refusal;
            refusal.kind = DeletionRefusal::Kind::Effect;
            refusal.fact = fact.value_or(DeletionRefusal::Fact::WritesResource);
            refusal.at   = at;
            return refusal;
        }
        for (auto part : {draft_.normInputsOf(at), draft_.withInputsOf(at)}) {
            for (gc_node_ref_t in : part) {
                work.push_back(in);
            }
        }
        for (gc_node_ref_t in : draft_.view().predecessors(at, camel::graph::EdgeKind::Sync)) {
            work.push_back(in);
        }
    }
    return std::nullopt;
}

std::optional<DraftWritings::DeletionRefusal> DraftWritings::protectedDrop(
    const Rule &rule, std::span<const gc_node_ref_t> bind, const MatchRemainder &remainder) {
    std::vector<uint8_t> read(bind.size(), 0);
    const std::function<void(const Pattern &)> mark = [&](const Pattern &p) {
        if (p.kind == Pattern::Kind::Var) {
            if (p.var < read.size()) {
                read[p.var] = 1;
            }
            return;
        }
        for (const Pattern &arg : p.args) {
            mark(arg);
        }
        for (const Pattern &statement : p.statements) {
            mark(statement);
        }
    };
    mark(rule.rhs);
    for (size_t var = 0; var < bind.size(); ++var) {
        if (bind[var] == kInvalidNodeRef || read[var]) {
            continue;
        }
        if (remainder.set && remainder.var == var) {
            // The terms the left side did not name: the right side builds them into one value, so
            // they are dropped only if it does not read that variable at all.
            for (gc_node_ref_t term : remainder.terms) {
                if (auto refusal = deletionRefusal(term)) {
                    return refusal;
                }
            }
            continue;
        }
        if (auto refusal = deletionRefusal(bind[var])) {
            return refusal;
        }
    }
    return std::nullopt;
}

bool DraftWritings::deletionAllowed(gc_node_ref_t node) {
    return !deletionRefusal(node).has_value();
}

bool DraftWritings::dropsProtected(
    const Rule &rule, std::span<const gc_node_ref_t> bind, const MatchRemainder &remainder) {
    return protectedDrop(rule, bind, remainder).has_value();
}

} // namespace camel::runtime
