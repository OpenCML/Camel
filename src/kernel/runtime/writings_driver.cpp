// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The drivers: `rewrite`'s rounds, saturation, and the root scope a condition needs.

#include "camel/runtime/operator_instance.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/rules.h"
#include "camel/runtime/writings.h"
#include "writings_internal.h"

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/tuple.h"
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
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

// ---------------------------------------------------------------- engine roots

namespace {

/// Closes a journal segment on every way out of a scope: a segment left open would keep recording
/// bodies for a caller that is not going to ask for them, and the next segment would not know where
/// its own records begin.
class JournalSegment {
  public:
    explicit JournalSegment(GraphDraft &draft) : draft_(draft) {}
    JournalSegment(const JournalSegment &)            = delete;
    JournalSegment &operator=(const JournalSegment &) = delete;
    ~JournalSegment() { draft_.endUndo(); }

  private:
    GraphDraft &draft_;
};

/// The number of variables one rule's two sides use: the binding a match writes has this many
/// entries. A concrete rule knows its own count; a generic rule's instances can differ.
size_t ruleVarCount(const Rule &rule) {
    size_t count    = 0;
    const auto walk = [&](auto &self, const Pattern &pattern) -> void {
        if (pattern.kind == Pattern::Kind::Var) {
            count = std::max<size_t>(count, pattern.var + 1);
        }
        for (const Pattern &arg : pattern.args) {
            self(self, arg);
        }
        for (const Pattern &statement : pattern.statements) {
            self(self, statement);
        }
    };
    walk(walk, rule.lhs);
    walk(walk, rule.rhs);
    return count;
}

/// How one node is written, for a pack written in its argument list or tuple: a call or function
/// node counts its arguments, an aggregate construction its members (the template excluded), an
/// operator its operands; every other node is not a site a pack's run can be read from. `depth` is
/// how many levels of operand sites to build below this node: 0 leaves `sites` empty, 1 builds the
/// sites of the operands, and so on. The engine asks for them only for a rule whose left side
/// writes a pack spread, and only as deep as that spread's operand path reads.
RuleNodeSite siteAt(const GraphDraft &draft, gc_node_ref_t node, int depth) {
    RuleNodeSite site;
    const auto *header = draft.header(node);
    if (header == nullptr) {
        return site;
    }
    for (gc_node_ref_t input : draft.normInputsOf(node)) {
        const auto *inputHeader = draft.header(input);
        site.operands.push_back(
            inputHeader != nullptr ? camel::core::type::valueTypeOf(inputHeader->dataType)
                                   : nullptr);
        if (depth > 0) {
            site.sites.push_back(siteAt(draft, input, depth - 1));
        }
    }
    if (header->kind == GCNodeKind::Oper) {
        const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(node).data());
        site.oper        = body->oper;
        if (body->oper == camel::core::constructedOperators().fill) {
            site.kind = 2;
            if (!site.operands.empty()) {
                site.operands.erase(site.operands.begin()); // the template is no member
                if (!site.sites.empty()) {
                    site.sites.erase(site.sites.begin()); // nor is it an operand site
                }
            }
        } else {
            site.kind = 3;
        }
    } else if (header->kind == GCNodeKind::Func || header->kind == GCNodeKind::Call) {
        site.kind = 1;
    }
    return site;
}

/// The types a node gives a generic rule materializer: its own result and its operands, with the
/// callee of a call or function node read separately. A statement-block value's operands are the
/// node's own inputs; the block's statements are not part of the value's type. For a rule that
/// writes a pack spread, its root's and operands' own shapes travel with the types, so a pack
/// written inside an argument list or a tuple reads the count and member types of the list it is
/// written in; `packSiteDepth` says how many levels of operand sites below the root to build (-1:
/// none, which is every rule with no pack spread).
RuleNodeTypes nodeTypesAt(GraphDraft &draft, gc_node_ref_t node, int packSiteDepth) {
    RuleNodeTypes types;
    const auto *header = draft.header(node);
    if (header == nullptr) {
        return types;
    }
    // A node's data type is the type of what it holds: for a value kept in a cell that is the
    // cell, and a rule's type variables are solved at the value the node gives. The callee is
    // the first `with` input of a call; a call's remaining `with` inputs are not the callee.
    types.result = camel::core::type::valueTypeOf(header->dataType);
    for (gc_node_ref_t input : draft.normInputsOf(node)) {
        const auto *inputHeader = draft.header(input);
        types.operands.push_back(
            inputHeader != nullptr ? camel::core::type::valueTypeOf(inputHeader->dataType)
                                   : nullptr);
    }
    if (packSiteDepth >= 0) {
        types.root = siteAt(draft, node, packSiteDepth);
    }
    if (header->kind == GCNodeKind::Call) {
        const auto with = draft.withInputsOf(node);
        if (!with.empty()) {
            if (const auto *calleeHeader = draft.header(with[0]); calleeHeader != nullptr) {
                types.callee = camel::core::type::valueTypeOf(calleeHeader->dataType);
            }
        }
    } else if (header->kind == GCNodeKind::Func) {
        types.callee = camel::core::type::valueTypeOf(header->dataType);
    }
    return types;
}

/// The operator roots a descriptor can be reached from: the URIs its token head resolved to at
/// declaration time, and every overload the group has now that the program's modules are loaded.
/// A module can add an overload after the rule was declared (`tensor:add` joins `__add__`), so the
/// group is read here, where the engine has the program in hand.
std::vector<camel::core::OperId> operatorRootsOf(const Rule &rule) {
    std::vector<camel::core::OperId> roots = rule.rootOpers;
    if (!rule.headGroup.empty()) {
        for (const std::string &uri :
             camel::core::OperatorTable::instance().groupOperators(rule.headGroup)) {
            const std::optional<camel::core::OperId> oper =
                camel::core::OperatorTable::instance().lookup(uri);
            if (oper && std::find(roots.begin(), roots.end(), *oper) == roots.end()) {
                roots.push_back(*oper);
            }
        }
    }
    return roots;
}

/// Keeps what the engine holds outside the graph relocatable across the safepoints of a rule
/// condition: the draft's static values and the constant slots the compiled patterns copied out
/// of it. The rules' Program keeps the objects alive; this only updates the copies.
class EngineRootScope {
  public:
    EngineRootScope(
        GraphTransaction &transaction, std::span<const Rule> rules,
        const std::vector<std::shared_ptr<const RuleBatch>> *batches = nullptr)
        : transaction_(transaction), rules_(rules), batches_(batches) {
        camel::core::mm::autoSpace().registerExternalRootTracer(
            this,
            "rewrite.engineRoots",
            [this](const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
                transaction_.edit().relocateStaticValues(relocate);
                traceRuleConstants(rules_, relocate);
                if (batches_ != nullptr) {
                    for (const auto &batch : *batches_) {
                        if (batch != nullptr) {
                            traceRuleConstants(batch->rules, relocate);
                        }
                    }
                }
            });
#ifndef NDEBUG
        // The Debug-only safepoint draft-root check counts this scope for this draft only: a
        // session that rewrites several graphs still needs its RootScope for the others.
        debugDraftRootOpened(transaction_);
#endif
    }
    ~EngineRootScope() {
#ifndef NDEBUG
        debugDraftRootClosed(transaction_);
#endif
        camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
    }
    EngineRootScope(const EngineRootScope &)            = delete;
    EngineRootScope &operator=(const EngineRootScope &) = delete;

  private:
    GraphTransaction &transaction_;
    std::span<const Rule> rules_;
    const std::vector<std::shared_ptr<const RuleBatch>> *batches_;
};
} // namespace

using namespace detail;

namespace {

/// One application of an action rule landed (rewrite design, graph-editing README 16.2): count it
/// under the rule's name, in the order the rules first matched.
void noteActionApplied(std::vector<ActionRuleReport> &reports, const std::string &rule) {
    for (ActionRuleReport &entry : reports) {
        if (entry.rule == rule) {
            ++entry.applied;
            return;
        }
    }
    ActionRuleReport entry;
    entry.rule    = rule;
    entry.applied = 1;
    reports.push_back(std::move(entry));
}

/// Whether an action block's value has the same type as the matched value: the block is another
/// writing of that value (graph-editing README 16.1), so a node of another type cannot stand for
/// it. A missing type is only the same as another missing type; it is never another type.
bool actionTypeMatches(
    const camel::core::type::Type *matched, const camel::core::type::Type *made) {
    if (matched == nullptr || made == nullptr) {
        return matched == made;
    }
    return camel::core::type::sameCanonicalType(made, matched);
}

/// The drop reason for an action block that answered a value of the wrong type; both types are
/// named as the program writes them.
std::string actionTypeMismatchReason(
    const camel::core::type::Type *matched, const camel::core::type::Type *made) {
    const auto text = [](const camel::core::type::Type *type) {
        return type != nullptr ? camel::core::type::typeToString(type) : std::string("unknown");
    };
    return std::format(
        "its block answered a node of type {}, where the matched value has type {}",
        text(made),
        text(matched));
}

/// One application of an action rule was dropped: count it under the rule's name with the reason
/// the block gave (or the operation or fault that voided it).
void noteActionDrop(
    std::vector<ActionRuleReport> &reports, const std::string &rule, std::string reason) {
    for (ActionRuleReport &entry : reports) {
        if (entry.rule == rule) {
            entry.reasons.push_back(std::move(reason));
            return;
        }
    }
    ActionRuleReport entry;
    entry.rule = rule;
    entry.reasons.push_back(std::move(reason));
    reports.push_back(std::move(entry));
}

/// The operator a node's body names: only asked of a node `rootedOperator` said is an operator
/// term.
camel::core::OperId rootOperatorOf(const GraphDraft &draft, gc_node_ref_t node) {
    return reinterpret_cast<const GCOperBody *>(draft.payloadOf(node).data())->oper;
}

/// Whether a node may be a rule's root at all: an operator term the draft still has. Which rules
/// exist is not this question -- a driver looks its rules up by the operator at the node -- so the
/// draft's table holds every operator node and each driver asks its own rules of it.
bool rootedOperator(const GraphDraft &draft, gc_node_ref_t node) {
    if (!draft.alive(node)) {
        return false;
    }
    const auto *h = draft.header(node);
    return h != nullptr && (h->kind == GCNodeKind::Oper || h->kind == GCNodeKind::Call ||
                            h->kind == GCNodeKind::Func);
}

/// Whether a rule side builds or arranges anything beyond a value writing (2.12): a statement
/// block, a resource access, or a call whose callee is expanded rather than folded as a static
/// pure computation. Such an instance is a rewrite (`改写型`), not an additive writing.
bool patternRewrites(const Pattern &pattern) {
    if (pattern.kind == Pattern::Kind::Segment || !pattern.accesses.empty()) {
        return true;
    }
    if (pattern.kind == Pattern::Kind::Bind ||
        (pattern.kind == Pattern::Kind::Call && !pattern.staticCall)) {
        return true;
    }
    for (const Pattern &arg : pattern.args) {
        if (patternRewrites(arg)) {
            return true;
        }
    }
    for (const Pattern &statement : pattern.statements) {
        if (patternRewrites(statement)) {
            return true;
        }
    }
    return false;
}

bool ruleAdditive(const Rule &rule) {
    // A call root is an effect of its own; replacing the call itself is not merely adding a
    // writing, so a rule rooted at one is conservative (rewrite-type).
    if (rule.lhs.kind == Pattern::Kind::Call || rule.lhs.kind == Pattern::Kind::Segment) {
        return false;
    }
    return !patternRewrites(rule.lhs) && !patternRewrites(rule.rhs);
}

} // namespace

RuleNodeTypes DraftWritings::nodeTypes(gc_node_ref_t node, int packSiteDepth) {
    return nodeTypesAt(draft_, node, packSiteDepth);
}

void DraftWritings::rebuildRootCandidates() {
    index_->roots.order.clear();
    index_->roots.byOper.clear();
    appendRootCandidates(0);
}

void DraftWritings::appendRootCandidates(size_t from) {
    Index::RootCandidates &roots = index_->roots;
    for (gc_node_ref_t node = from; node < draft_.nodeSlotCount(); ++node) {
        if (!rootedOperator(draft_, node)) {
            continue;
        }
        roots.order.push_back(node);
        if (draft_.header(node)->kind == GCNodeKind::Oper) {
            roots.byOper[rootOperatorOf(draft_, node)].push_back(node);
        }
    }
}

RewriteStats DraftWritings::rewrite(
    std::span<const Rule> rules, size_t maxRounds, RewriteLog *log,
    const RewriteSelection &selection) {
    for (const Rule &rule : rules) {
        if (rule.twoWay) {
            throw std::invalid_argument(
                "Rule '" + rule.name +
                "' holds both ways (<=>): rewriting applies a rule one way, saturation uses both.");
        }
        if (rule.action && (selection.measure || selection.byCost)) {
            // A selected rewrite measures each candidate by building its right side; an action
            // rule's right side is a block the engine runs, not a value it can build and compare.
            throw RuleCompileError(
                std::format(
                    "Rule '{}': an action rule is not supported in a selected rewrite (a metric or "
                    "a `by:` cost measures a right side the rule builds).",
                    rule.name));
        }
    }
    if (!draft_.writings().empty()) {
        throw std::logic_error("A rewrite needs a draft with one writing per value.");
    }
    GraphDraft::WritingScope scope(draft_);
    std::vector<std::shared_ptr<const RuleBatch>> materializedRules;
    EngineRootScope roots(transaction(), rules, &materializedRules);
    // A rewrite is one edit ("一次 rewrite 全成或全不成"): a failure partway takes the draft back to
    // what the call found, so a caller that runs the rewrite again over the same draft gets the
    // result the first run that finished gave. The journal is open for the whole call, and every
    // application marks a point inside it, so one application's all-or-nothing is the inner case of
    // the same mechanism.
    const ApplicationMark start = beginApplication();
    greedy_                     = true;
    RewriteStats stats;
    // A deferred static call is expanded in the application that built it. A RuleSkipped out of a
    // custom expander is the same "this step cannot be done" a failed result carries.
    const auto expandDeferred = [this](gc_node_ref_t call) -> StaticExpansion {
        if (!staticCallExpander_) {
            return StaticExpansion{
                kInvalidNodeRef,
                "static call expansion: no expander is installed"};
        }
        try {
            return staticCallExpander_(call);
        } catch (const RuleSkipped &e) {
            return StaticExpansion{kInvalidNodeRef, e.what()};
        }
    };
    try {
        auto &ix = *index_;
        // The constants there are, so that a constant a rule needs is found, not made again.
        for (gc_node_ref_t node = 0; node < draft_.nodeSlotCount(); ++node) {
            if (draft_.alive(node) && draft_.header(node)->kind == GCNodeKind::Data &&
                takesPart(node)) {
                const auto *h = draft_.header(node);
                NodeKey key;
                key.kind             = static_cast<uint8_t>(GCNodeKind::Data);
                key.perms            = h->permissions;
                key.region           = controlRegionOf(draft_, node);
                const auto slotIndex = static_cast<size_t>(-h->dataIndex);
                const slot_t value   = draft_.staticSlots()[slotIndex];
                const Type *keyType  = h->dataType;
                if (const Type *ty = draft_.staticSlotTypes()[slotIndex]) {
                    keyType = ty;
                }
                key.payload = constantPayload(value, keyType);
                key.typeId  = canonicalTypeIdOf(keyType);
                ix.byKey.try_emplace(key, node);
                if (node >= ix.keyOf.size()) {
                    ix.keyOf.resize(draft_.nodeSlotCount());
                }
                ix.keyOf[node] = key;
            }
        }

        // Nodes the graph keeps by name; they are never erased. The list is the draft's own answer
        // (`GraphDraft::namesNode`), not a copy of it kept here: the names a graph keeps are the
        // same ones extraction starts from, and the same ones the commit checks a region against,
        // so a second spelling is a second policy -- it was one, and it did not know a control
        // region is entered with its ports. A statement both sides keep (an anchor, principle 11.2)
        // is never erased by the application that matched it; the list is the one the current
        // application is using.
        std::vector<gc_node_ref_t> anchored;
        const auto isAnchored = [&](gc_node_ref_t node) {
            return std::find(anchored.begin(), anchored.end(), node) != anchored.end();
        };
        // Remove unread nodes admitted by the selected guards, then their unread inputs. The graph
        // questions -- alive, named, written in place, remaining readers and the replacement -- are
        // the draft's (`eraseUnusedInputs`); this engine adds only the rule's admission: an anchor
        // keeps its node, the selected guards decide whether a node that takes no part may go, and
        // a statement-block rule forces the first statement it removes (principle 11.2). No keeper
        // restores a guard the caller disabled; a node that takes no part in a rewrite is asked
        // again whether it may go, so an external access or a write that outlives the call is not
        // erased on this path either. `step` records physical erasure, which is distinct from
        // whether a retained node executes.
        // What this application erased: the worksheet below counts it among the changes a round has
        // to answer for, and the nodes it took out can no longer be asked about anything.
        std::vector<gc_node_ref_t> erasedHere;
        const auto discardUnusedInputs = [&](gc_node_ref_t first,
                                             gc_node_ref_t replacement,
                                             RewriteStep *step,
                                             bool forceFirst = false) {
            draft_.eraseUnusedInputs(
                std::span<const gc_node_ref_t>(&first, 1),
                replacement,
                [&](gc_node_ref_t node, bool forced) {
                    return !isAnchored(node) &&
                           (forced || shapeOf(node) != 2 || deletionAllowed(node));
                },
                forceFirst,
                [&](gc_node_ref_t node) {
                    if (node < ix.keyOf.size() && ix.keyOf[node].has_value()) {
                        auto found = ix.byKey.find(*ix.keyOf[node]);
                        if (found != ix.byKey.end() && found->second == node) {
                            ix.byKey.erase(found);
                        }
                        ix.keyOf[node].reset();
                    }
                    if (step != nullptr) {
                        step->erased.push_back(node);
                        step->erasedText.push_back(nodeText(transaction(), node));
                    }
                    ++stats.erased;
                    erasedHere.push_back(node);
                });
        };

        // The rules by the operator their left side is rooted at, in the set's own order. A rule
        // whose left side is not an operator term can never fire at a node (the driver skips such
        // a rule below, as it always has), so it has no bucket: it named no operator to be found
        // by.
        ix.byRoot.clear();
        ix.callRules.clear();
        for (size_t at = 0; at < rules.size(); ++at) {
            const Rule &rule = rules[at];
            if (rule.materialize) {
                for (const camel::core::OperId oper : operatorRootsOf(rule)) {
                    ix.byRoot[oper].push_back(static_cast<uint32_t>(at));
                }
                if (rule.callRoot) {
                    ix.callRules.push_back(static_cast<uint32_t>(at));
                }
                continue;
            }
            const Pattern &lhs  = rule.lhs;
            const Pattern &root = lhs.kind == Pattern::Kind::Segment ? lhs.args[0] : lhs;
            if (root.kind == Pattern::Kind::Op) {
                ix.byRoot[root.oper].push_back(static_cast<uint32_t>(at));
            } else if (root.kind == Pattern::Kind::Call) {
                ix.callRules.push_back(static_cast<uint32_t>(at));
            }
        }

        // The nodes a rule can be rooted at, ascending, kept instead of walking every slot each
        // round: an operator term every round's walk would reach. Nothing an application does
        // changes a slot's own kind or operator -- a rule hands its place to a node it built and
        // the node it replaced is erased rather than rewritten in place -- and an erased id is
        // never handed out again, so a node an application makes is appended at the end of its
        // round (`appendRootCandidates`) and the table holds what walking every slot would give,
        // in that order. The table is the draft's, shared with the saturation driver; this one
        // walks it, and a node whose operator no rule names is passed over below, where the rule
        // buckets are asked.
        rebuildRootCandidates();

        // The roots a round looks at after the first. A match is read off the terms below its root,
        // so an answer can only move when one of those terms changed: the first round looks at
        // every candidate and later rounds look at what an application made or erased and at every
        // node that reads one of those, transitively. Nothing else moved, so nothing else is asked
        // -- this is the worksheet of design 8.2 item 1 (`final.cn.md`), the part the greedy driver
        // lacked. An application still applies at the first matching rule in the bucket, in
        // ascending node order, because the roots it is given are ascending and are a subsequence
        // of the walk a full scan makes.
        std::vector<uint8_t> dirty;         // by node id: this round's changes, closed up
        std::vector<gc_node_ref_t> pending; // ascending roots for the next round
        const auto markDirty = [&](gc_node_ref_t changed) {
            std::vector<gc_node_ref_t> work{changed};
            while (!work.empty()) {
                const gc_node_ref_t at = work.back();
                work.pop_back();
                if (at == kInvalidNodeRef || at >= draft_.nodeSlotCount()) {
                    continue;
                }
                if (at >= dirty.size()) {
                    dirty.resize(draft_.nodeSlotCount(), 0);
                }
                if (dirty[at] != 0) {
                    continue;
                }
                dirty[at] = 1;
                for (auto users :
                     {draft_.normUsersOf(at), draft_.withUsersOf(at), draft_.syncUsersOf(at)}) {
                    for (gc_node_ref_t user : users) {
                        work.push_back(user);
                    }
                }
            }
        };

        // One rule's first match at a root, with everything the application of it needs: the
        // bindings, the waits the match read (what the replacement has to wait for), the
        // operator terms the left side read below its root (what may leave the chain with it) and
        // the remainder of the last match taken, which the caller's deletion guards ask about.
        struct RootMatch {
            const Rule *rule = nullptr;
            /// The rule made for this match when its side was a template over the values the left
            /// side matched; keeps the `rule` pointer alive for as long as the match is held.
            std::shared_ptr<const Rule> ownedRule;
            /// The batch a concrete instance came from when it was made for this node; keeps the
            /// `rule` pointer and its constant slots alive for as long as the match is held.
            std::shared_ptr<const RuleBatch> materialized;
            std::vector<gc_node_ref_t> bind;
            std::vector<gc_node_ref_t> waits;
            std::vector<gc_node_ref_t> terms;
            std::vector<gc_node_ref_t> segment;
            MatchRemainder remainder;
            double score = 0.0;
            int64_t cost = 1;
            bool hasKey  = false;
            uint64_t key = 0;
        };
        // The value a rule side is rooted at: a statement block's value is its one argument, and an
        // expression side is the pattern itself.
        const auto sideValuePattern = [](const Pattern &side) -> const Pattern & {
            return side.kind == Pattern::Kind::Segment ? side.args[0] : side;
        };
        // The gate through which a pure block value reaches the block end, when the block's
        // statements are a chain: it forwards the value and waits on the chain's tail
        // (docs/design/graph-model/model.cn.md 5.3). A value with more than one such gate is not
        // one block's own value, and the caller treats it as having no gate.
        const auto valueGateOf = [&](gc_node_ref_t value) -> gc_node_ref_t {
            gc_node_ref_t gate = kInvalidNodeRef;
            for (gc_node_ref_t user : draft_.normUsersOf(value)) {
                const DraftNodeHeader *header = draft_.header(user);
                if (header != nullptr && header->kind == GCNodeKind::Gate &&
                    draft_.hasWaits(user)) {
                    if (gate != kInvalidNodeRef) {
                        return kInvalidNodeRef;
                    }
                    gate = user;
                }
            }
            return gate;
        };
        // Whether a node is a statement of a block in the effect sense: an operator that is not
        // recomputable, or a call (whose effects the draft has no summary for). Pure computations
        // are value structure, not statements (principle 11.2).
        const auto statementNode = [&](gc_node_ref_t id) {
            const DraftNodeHeader *header = draft_.header(id);
            if (header == nullptr) {
                return false;
            }
            if (header->kind == GCNodeKind::Call) {
                return true;
            }
            if (header->kind != GCNodeKind::Oper) {
                return false;
            }
            const auto bytes = draft_.payloadOf(id);
            if (bytes.size() < sizeof(GCOperBody)) {
                return true;
            }
            const auto oper = reinterpret_cast<const GCOperBody *>(bytes.data())->oper;
            return !camel::core::OperatorTable::instance().mayBeRecomputed(oper);
        };
        const auto existsBefore = [&](gc_node_ref_t a, gc_node_ref_t b) {
            if (a == kInvalidNodeRef || b == kInvalidNodeRef || a == b) {
                return false;
            }
            std::vector<gc_node_ref_t> work{b};
            std::vector<gc_node_ref_t> seen;
            while (!work.empty()) {
                const gc_node_ref_t at = work.back();
                work.pop_back();
                if (at == a) {
                    return true;
                }
                if (std::find(seen.begin(), seen.end(), at) != seen.end()) {
                    continue;
                }
                seen.push_back(at);
                for (auto group : {draft_.normInputsOf(at), draft_.withInputsOf(at)}) {
                    work.insert(work.end(), group.begin(), group.end());
                }
                for (auto kind : {camel::graph::EdgeKind::Sync, camel::graph::EdgeKind::Order}) {
                    const auto preds = draft_.view().predecessors(at, kind);
                    work.insert(work.end(), preds.begin(), preds.end());
                }
            }
            return false;
        };
        // The first match of one statement pattern at an exact target node, the bindings it made.
        const auto matchStatementAt = [&](camel::core::sem::PermissionMask context,
                                          const Pattern &pattern,
                                          gc_node_ref_t target,
                                          std::vector<gc_node_ref_t> &trialBind,
                                          std::vector<uint8_t> &trialBound,
                                          std::vector<gc_node_ref_t> *trialTerms) {
            std::vector<Item> work{{&pattern, target}};
            bool matched = false;
            matchFrom(
                context,
                work,
                0,
                trialBind,
                trialBound,
                nullptr,
                trialTerms,
                !ordered_,
                [&] {
                    matched = true;
                    return true;
                },
                nullptr);
            return matched;
        };
        // The segment a statement rule's left side matches at `root`, its statements in writing
        // order, or nothing when no contiguous segment holds. A `sync` target's statements are its
        // chain and the segment is the run immediately before the value; a non-`sync` target's
        // segment is a set of statement nodes that is order-convex in the target's data, order and
        // sync relation, so no statement of the block lies between two members of the left side
        // (principle 11.2).
        const auto matchStatementSegment = [&](const Rule &rule,
                                               gc_node_ref_t root,
                                               camel::core::sem::PermissionMask context,
                                               const std::vector<gc_node_ref_t> &baseBind,
                                               const std::vector<uint8_t> &baseBound,
                                               const std::vector<gc_node_ref_t> &rootTerms,
                                               std::vector<gc_node_ref_t> &chosenSegment,
                                               std::vector<gc_node_ref_t> &chosenBind) -> bool {
            const Pattern &lhs = rule.lhs;
            if (lhs.kind != Pattern::Kind::Segment || lhs.statements.empty()) {
                chosenSegment.clear();
                chosenBind = baseBind;
                return true;
            }
            const size_t count     = lhs.statements.size();
            // A `sync` block's value is behind a GATE that waits on the value itself: the value
            // is the chain's tail. A read in a plain block also carries a sync predecessor -- the
            // write it reads -- and the plain block's value may have a GATE user (the function's
            // return), but that gate waits on the block's writes, not on the value. Neither is a
            // link of a statement chain (docs/design/evaluation/evaluation.cn.md 2: a read's
            // waits on the writes it reads are not part of the chain); taking either for one
            // would make a plain block look like a sync block and hide its statements from a
            // segment rule.
            const gc_node_ref_t valueGate = valueGateOf(root);
            bool rootOnChain              = false;
            if (valueGate != kInvalidNodeRef) {
                const auto gateWaits = draft_.waitInputsOf(valueGate);
                rootOnChain =
                    std::find(gateWaits.begin(), gateWaits.end(), root) != gateWaits.end();
            }
            if (rootOnChain) {
                // The run immediately before the value's place, read backwards from the value. The
                // statement before a statement is its chain link; a sync edge beside it is a read's
                // wait on a write, not part of the chain (resources.cn.md 7).
                gc_node_ref_t cursor    = root;
                std::vector<gc_node_ref_t> waits = draft_.chainPredecessorsOf(cursor);
                std::vector<gc_node_ref_t> matched(count);
                std::vector<gc_node_ref_t> bind = baseBind;
                std::vector<uint8_t> bound      = baseBound;
                for (size_t i = count; i-- > 0;) {
                    if (waits.size() != 1) {
                        return false;
                    }
                    const gc_node_ref_t target    = waits.front();
                    const DraftNodeHeader *header = draft_.header(target);
                    if (header == nullptr || header->kind != GCNodeKind::Oper || target == root ||
                        std::find(matched.begin() + i + 1, matched.end(), target) !=
                            matched.end()) {
                        return false;
                    }
                    std::vector<gc_node_ref_t> trialBind = bind;
                    std::vector<uint8_t> trialBound      = bound;
                    if (!matchStatementAt(
                            context,
                            lhs.statements[i],
                            target,
                            trialBind,
                            trialBound,
                            nullptr)) {
                        return false;
                    }
                    bind                 = std::move(trialBind);
                    bound                = std::move(trialBound);
                    matched[i]           = target;
                    waits                = draft_.chainPredecessorsOf(target);
                }
                chosenSegment = std::move(matched);
                chosenBind    = std::move(bind);
                return true;
            }
            // A non-`sync` block has no chain: its statements are its effect nodes, and the
            // segment is chosen from them in the target's data, order and sync relation.
            std::vector<gc_node_ref_t> statements;
            const uint32_t region = draft_.nodeRegion(root);
            for (gc_node_ref_t id = 0; id < draft_.nodeSlotCount(); ++id) {
                // A plain block's value may itself be a statement (the last `get` of a
                // statement rule that reads the value it returns): the value is then the
                // segment's last member and not an effect beside it.
                if (!draft_.alive(id) || draft_.nodeRegion(id) != region) {
                    continue;
                }
                if (statementNode(id)) {
                    statements.push_back(id);
                }
            }
            std::vector<gc_node_ref_t> matched(count, kInvalidNodeRef);
            // The operator terms each statement pattern matched: the effect nodes a pattern writes
            // out (a `get` inside a statement's argument) are part of the matched segment, not
            // statements lying between its members.
            std::vector<std::vector<gc_node_ref_t>> matchedTerms(count);
            std::vector<gc_node_ref_t> bind = baseBind;
            std::vector<uint8_t> bound      = baseBound;
            std::function<bool(size_t)> dfs = [&](size_t i) -> bool {
                if (i == count) {
                    for (gc_node_ref_t target : matched) {
                        if (existsBefore(root, target)) {
                            return false;
                        }
                    }
                    std::vector<gc_node_ref_t> members = matched;
                    members.insert(members.end(), rootTerms.begin(), rootTerms.end());
                    for (const std::vector<gc_node_ref_t> &terms : matchedTerms) {
                        members.insert(members.end(), terms.begin(), terms.end());
                    }
                    for (gc_node_ref_t other : statements) {
                        if (std::find(members.begin(), members.end(), other) != members.end()) {
                            continue;
                        }
                        for (size_t a = 0; a < members.size(); ++a) {
                            if (!existsBefore(members[a], other)) {
                                continue;
                            }
                            for (size_t b = 0; b < members.size(); ++b) {
                                if (a != b && existsBefore(other, members[b])) {
                                    return false;
                                }
                            }
                        }
                    }
                    return true;
                }
                for (gc_node_ref_t target : statements) {
                    // The root can stand for the segment's last statement when the block's
                    // value is itself an effect.
                    if ((target == root && i + 1 != count) ||
                        std::find(matched.begin(), matched.begin() + i, target) !=
                            matched.begin() + i) {
                        continue;
                    }
                    bool orderKept = true;
                    for (size_t j = 0; j < i; ++j) {
                        if (existsBefore(target, matched[j])) {
                            orderKept = false;
                            break;
                        }
                    }
                    if (!orderKept) {
                        continue;
                    }
                    std::vector<gc_node_ref_t> trialBind = bind;
                    std::vector<uint8_t> trialBound      = bound;
                    std::vector<gc_node_ref_t> trialTerms;
                    if (!matchStatementAt(
                            context,
                            lhs.statements[i],
                            target,
                            trialBind,
                            trialBound,
                            &trialTerms)) {
                        continue;
                    }
                    const std::vector<gc_node_ref_t> savedBind = bind;
                    const std::vector<uint8_t> savedBound      = bound;
                    bind                                       = std::move(trialBind);
                    bound                                      = std::move(trialBound);
                    matched[i]                                 = target;
                    matchedTerms[i]                            = std::move(trialTerms);
                    if (dfs(i + 1)) {
                        return true;
                    }
                    bind  = savedBind;
                    bound = savedBound;
                }
                return false;
            };
            if (!dfs(0)) {
                return false;
            }
            chosenSegment = std::move(matched);
            chosenBind    = std::move(bind);
            return true;
        };
        // The first match of a rule at a root whose condition holds, or nothing. This is the one
        // place a rule is matched at a root: the round asks it, and anything else that has to know
        // whether a rule matches here asks the same question here.
        const auto matchRuleAt = [&](gc_node_ref_t node,
                                     camel::core::sem::PermissionMask context,
                                     const Rule &rule) -> std::optional<RootMatch> {
            // A statement-block side names operators that have an effect, as statements and in the
            // value: let them take part in the match for this rule only.
            struct EffectMatchGuard {
                bool &flag;
                bool old;
                EffectMatchGuard(bool &flag, bool value) : flag(flag), old(flag) { flag = value; }
                ~EffectMatchGuard() { flag = old; }
            };
            const EffectMatchGuard effectMatch(
                matchEffects_,
                rule.lhs.kind == Pattern::Kind::Segment);
            // The first match of the rule whose condition holds.
            const Pattern &rootPattern = sideValuePattern(rule.lhs);
            std::vector<Item> work{{&rootPattern, node}};
            const size_t neededVars = ruleVarCount(rule);
            std::vector<gc_node_ref_t> bind(neededVars, kInvalidNodeRef);
            std::vector<uint8_t> bound(neededVars, 0);
            std::vector<gc_node_ref_t> matchedWaits;
            // The operator terms the left side read below its root. The replacement takes
            // the left side's place, and the terms it no longer reads have to leave the
            // block's chain with it (below, before the place is handed over).
            std::vector<gc_node_ref_t> matchedTerms;
            // A statement of a `sync` block is ordered by the statement written before it, and
            // that edge is a sync edge (docs/design/evaluation/evaluation.cn.md 2); that is the
            // wait such a statement carries, and each one taken from the node already sits in
            // `matchedWaits`. It is "everything the match read that ordered it" (below): a law over
            // data inputs is sound whatever the node is ordered after, and the writing that
            // replaces it must not be moved across an effect.
            for (gc_node_ref_t wait : draft_.waitInputsOf(node)) {
                if (std::find(matchedWaits.begin(), matchedWaits.end(), wait) ==
                    matchedWaits.end()) {
                    matchedWaits.push_back(wait);
                }
            }
            std::optional<std::vector<gc_node_ref_t>> chosen;
            std::optional<std::vector<gc_node_ref_t>> chosenWaits;
            std::optional<std::vector<gc_node_ref_t>> chosenTerms;
            std::optional<std::vector<gc_node_ref_t>> chosenSegment;
            MatchRemainder remainder;
            std::optional<MatchRemainder> chosenRemainder;
            matchFrom(
                context,
                work,
                0,
                bind,
                bound,
                &matchedWaits,
                &matchedTerms,
                !ordered_,
                [&] {
                    std::vector<gc_node_ref_t> trialBind = bind;
                    std::vector<gc_node_ref_t> trialSegment;
                    if (!matchStatementSegment(
                            rule,
                            node,
                            context,
                            bind,
                            bound,
                            matchedTerms,
                            trialSegment,
                            trialBind)) {
                        return false;
                    }
                    if (!chosen &&
                        (!rule.when ||
                         rule.when(Match{*this, node, trialBind, remainder, trialSegment}))) {
                        chosen          = std::move(trialBind);
                        chosenWaits     = matchedWaits;
                        chosenTerms     = matchedTerms;
                        chosenSegment   = std::move(trialSegment);
                        chosenRemainder = remainder;
                        return true;
                    }
                    return false;
                },
                &remainder);
            if (!chosen) {
                return std::nullopt;
            }
            // A rule whose right side is a template over values the left side matched is made
            // again here, once the match gives those values; the rule that is applied is the one
            // made for them. A value that is not a constant, or a right side that cannot be built
            // from these values, leaves no rule to apply: the application is abandoned and
            // `why_not` reads the reason from the same callback.
            std::shared_ptr<const Rule> specialized;
            if (rule.specialize) {
                std::string why;
                try {
                    specialized = rule.specialize(
                        Match{*this, node, *chosen, *chosenRemainder, *chosenSegment},
                        why);
                } catch (const std::exception &e) {
                    why = e.what();
                }
                if (!specialized) {
                    return std::nullopt;
                }
            }
            RootMatch found;
            found.rule      = specialized ? specialized.get() : &rule;
            found.ownedRule = std::move(specialized);
            found.bind      = std::move(*chosen);
            found.waits     = std::move(*chosenWaits);
            found.terms     = std::move(*chosenTerms);
            found.segment   = std::move(*chosenSegment);
            found.remainder = *chosenRemainder;
            return found;
        };

        // The selection's budget and the keys it has charged live across rounds: a key is charged
        // the first time a candidate with it is selected, not once per round.
        int64_t budgetSpent = 0;
        std::unordered_set<uint64_t> paidKeys;
        const bool selected   = selection.measure != nullptr;
        const auto budgetLeft = [&]() -> int64_t {
            return selection.budget < 0 ? std::numeric_limits<int64_t>::max()
                                        : selection.budget - budgetSpent;
        };
        for (; stats.rounds < maxRounds;) {
            if (selected && selection.budget >= 0 && budgetLeft() <= 0) {
                // The budget is spent: a selected rewrite does not borrow from a later one, and
                // a budget of zero selects nothing at all.
                stats.fixpoint = false;
                break;
            }
            ++stats.rounds;
            size_t appliedInRound = 0;
            const size_t slots    = draft_.nodeSlotCount();
            // The roots this round asks: every candidate the first time, and after that only what
            // the previous round's changes could have reached (`pending`, ascending). The first
            // round's list is the candidate table the index keeps.
            const std::vector<gc_node_ref_t> &roots = stats.rounds == 1 ? ix.roots.order : pending;
            // The roots this round tries, with the operator roots before the call roots. A law
            // over an expression reads the call under it before the call's own rule replaces the
            // call with the callee's body: `h(x) + 0 => h(x + 1)` has to see the `h(x)` its left
            // side names, not a call the `h(x) => static h(x)` rule has already expanded. Within
            // each kind the table's ascending order is kept.
            std::vector<gc_node_ref_t> orderedRoots;
            orderedRoots.reserve(roots.size());
            for (const gc_node_ref_t node : roots) {
                if (draft_.alive(node) && draft_.header(node)->kind == GCNodeKind::Oper) {
                    orderedRoots.push_back(node);
                }
            }
            for (const gc_node_ref_t node : roots) {
                if (!draft_.alive(node)) {
                    continue;
                }
                const GCNodeKind kind = draft_.header(node)->kind;
                if (kind == GCNodeKind::Call || kind == GCNodeKind::Func) {
                    orderedRoots.push_back(node);
                }
            }
            // The collection pass: every match this round will consider is found before any is
            // applied (rewrite design, one round). A root contributes the matches of every rule
            // that names its operator, in the bucket's order, so that the apply pass can try them
            // in the order the first-match walk used to.
            struct RootPlan {
                gc_node_ref_t node = kInvalidNodeRef;
                std::vector<RootMatch> matches;
            };
            std::vector<RootPlan> plan;
            for (const gc_node_ref_t node : orderedRoots) {
                if (!draft_.alive(node)) {
                    continue;
                }
                // The root of a match is the node itself, and a rule names one operator at that
                // root, so a node whose operator no rule names has nothing to answer: it is not
                // visited. The bucket keeps the set's order, so the first rule that matches here
                // is the one that matched when every rule was tried.
                const auto *head = draft_.header(node);
                // A call root has no operator to look up: every call rule is a candidate there.
                // An operator root is a call too: a call pattern whose callee is a function
                // parameter binds that parameter to the operator application, so the call rules
                // are candidates beside the rules that name the operator; the two sets keep the
                // set's order between them.
                std::vector<uint32_t> operatorCandidates;
                const std::vector<uint32_t> *bucket = nullptr;
                if (head->kind == GCNodeKind::Call || head->kind == GCNodeKind::Func) {
                    if (ix.callRules.empty()) {
                        continue;
                    }
                    bucket = &ix.callRules;
                } else {
                    const auto found = ix.byRoot.find(rootOperatorOf(draft_, node));
                    const bool hasCall = !ix.callRules.empty();
                    if (found == ix.byRoot.end() && !hasCall) {
                        continue;
                    }
                    if (!hasCall) {
                        bucket = &found->second;
                    } else if (found == ix.byRoot.end()) {
                        bucket = &ix.callRules;
                    } else {
                        operatorCandidates.reserve(found->second.size() + ix.callRules.size());
                        std::merge(
                            found->second.begin(),
                            found->second.end(),
                            ix.callRules.begin(),
                            ix.callRules.end(),
                            std::back_inserter(operatorCandidates));
                        bucket = &operatorCandidates;
                    }
                }
                // A statement-block rule names an access at its root (its value is a read, say);
                // such a rule is rooted at the operator that has the effect, so the node takes
                // part in the match even though a value law's root may not (principle 11.2). A
                // call root is an effect of its own (the call happens), and a rule that names it
                // is the reason the node is visited; its values take part in the match as the
                // call's operands.
                if (head->kind != GCNodeKind::Call && head->kind != GCNodeKind::Func &&
                    !takesPart(node)) {
                    bool statementRoot = false;
                    for (uint32_t ruleAt : *bucket) {
                        statementRoot = statementRoot ||
                                        rules[ruleAt].lhs.kind == Pattern::Kind::Segment ||
                                        rules[ruleAt].statementRoot;
                    }
                    if (!statementRoot) {
                        continue;
                    }
                }
                ++stats.visited;
                const camel::core::sem::PermissionMask context = contextOf(node);
                matchPerms_                                    = head->permissions;
                RootPlan entry;
                entry.node = node;
                // A generic rule's materializer reads operand sites only when the rule's left side
                // writes a pack spread; the sites are built once for the node, as deep as the
                // deepest spread among the rules tried here.
                int packSiteDepth = -1;
                for (uint32_t ruleAt : *bucket) {
                    const Rule &candidate = rules[ruleAt];
                    if (candidate.materialize && candidate.packSiteDepth > packSiteDepth) {
                        packSiteDepth = candidate.packSiteDepth;
                    }
                }
                std::optional<RuleNodeTypes> nodeTypes;
                const auto typesAt = [&]() -> const RuleNodeTypes & {
                    if (!nodeTypes) {
                        nodeTypes = nodeTypesAt(draft_, node, packSiteDepth);
                    }
                    return *nodeTypes;
                };
                for (uint32_t ruleAt : *bucket) {
                    const Rule &rule = rules[ruleAt];
                    if ((rule.needs & ~context) != 0) {
                        continue;
                    }
                    if (rule.materialize) {
                        std::shared_ptr<const RuleBatch> batch = rule.materialize(typesAt());
                        if (!batch) {
                            continue;
                        }
                        materializedRules.push_back(batch);
                        for (const Rule &concrete : batch->rules) {
                            if ((concrete.needs & ~context) != 0) {
                                continue;
                            }
                            std::optional<RootMatch> found = matchRuleAt(node, context, concrete);
                            if (!found) {
                                continue;
                            }
                            if (selection.pickRoot && !selection.pickRoot(concrete, node)) {
                                continue;
                            }
                            found->materialized = batch;
                            entry.matches.push_back(std::move(*found));
                        }
                        continue;
                    }
                    std::optional<RootMatch> found = matchRuleAt(node, context, rule);
                    if (!found) {
                        continue;
                    }
                    if (selection.pickRoot && !selection.pickRoot(rule, node)) {
                        continue;
                    }
                    entry.matches.push_back(std::move(*found));
                }
                if (!entry.matches.empty()) {
                    plan.push_back(std::move(entry));
                }
            }
            // Two different rules matching the same root collide (2.12). Instantiate the candidates
            // in one temporary area: the draft's node index merges structurally equal results, so
            // two candidates with one canonical form are one writing. A candidate that abandons or
            // faults is no match. One writing left applies. Several rewrites are ambiguous; several
            // additive writings are chosen locally by `by:`, or are an error when it is absent.
            const auto canonicalResultLess = [&](gc_node_ref_t left, gc_node_ref_t right) {
                if (left == right) {
                    return false;
                }
                const auto leftConstant  = constantOf(left);
                const auto rightConstant = constantOf(right);
                if (leftConstant && rightConstant && leftConstant->second != nullptr &&
                    rightConstant->second != nullptr &&
                    leftConstant->second->code() == rightConstant->second->code()) {
                    const auto code = leftConstant->second->code();
                    if (code == camel::core::type::TypeCode::Int32) {
                        const auto a = camel::core::rtdata::fromSlot<camel::core::rtdata::Int32>(
                            leftConstant->first);
                        const auto b = camel::core::rtdata::fromSlot<camel::core::rtdata::Int32>(
                            rightConstant->first);
                        if (a != b) {
                            return a < b;
                        }
                    } else if (code == camel::core::type::TypeCode::Int64) {
                        const auto a = camel::core::rtdata::fromSlot<camel::core::rtdata::Int64>(
                            leftConstant->first);
                        const auto b = camel::core::rtdata::fromSlot<camel::core::rtdata::Int64>(
                            rightConstant->first);
                        if (a != b) {
                            return a < b;
                        }
                    } else if (code == camel::core::type::TypeCode::Bool) {
                        const auto a = camel::core::rtdata::fromSlot<camel::core::rtdata::Bool>(
                            leftConstant->first);
                        const auto b = camel::core::rtdata::fromSlot<camel::core::rtdata::Bool>(
                            rightConstant->first);
                        if (a != b) {
                            return a < b;
                        }
                    }
                }
                // A tie between two non-scalar results is settled by the order the candidates
                // were built, which is the rule set's order; the candidates are otherwise equal
                // in cost and both are writings of the same value.
                return left < right;
            };
            if (selection.collectOnly) {
                for (RootPlan &entry : plan) {
                    for (RootMatch &match : entry.matches) {
                        if (selection.onMatch) {
                            selection.onMatch(
                                *match.rule,
                                entry.node,
                                Match{
                                    *this,
                                    entry.node,
                                    match.bind,
                                    match.remainder,
                                    match.segment});
                        }
                    }
                }
                plan.clear();
            }
            for (RootPlan &entry : plan) {
                bool collides = false;
                for (size_t i = 1; i < entry.matches.size(); ++i) {
                    if (entry.matches[i].rule != entry.matches[0].rule) {
                        collides = true;
                        break;
                    }
                }
                if (!collides) {
                    continue;
                }
                const gc_node_ref_t node = entry.node;
                const auto *head         = draft_.header(node);
                if (head == nullptr || !draft_.alive(node)) {
                    entry.matches.clear();
                    continue;
                }
                DraftNodeInit base;
                base.dataType              = head->dataType;
                base.permissions           = head->permissions;
                base.region                = draft_.nodeRegion(node);
                base.origin                = draft_.nodeOrigin(node);
                base.attrs                 = draft_.nodeAttrs(node);
                matchPerms_                = head->permissions;
                const ApplicationMark mark = markApplication();
                const bool savedGreedy     = greedy_;
                struct Built {
                    size_t at          = 0;
                    const Rule *rule   = nullptr;
                    gc_node_ref_t made = kInvalidNodeRef;
                    double cost        = 0.0;
                };
                std::vector<Built> built;
                try {
                    greedy_ = false;
                    for (size_t at = 0; at < entry.matches.size(); ++at) {
                        RootMatch &match = entry.matches[at];
                        std::vector<gc_node_ref_t> rhsStatements;
                        gc_node_ref_t made = kInvalidNodeRef;
                        Match buildMatch{*this, node, match.bind, match.remainder, match.segment};
                        buildMatch.paramNames = match.rule->paramNames;
                        try {
                            made = build(match.rule->rhs, buildMatch, base, &rhsStatements);
                        } catch (const RuleSkipped &) {
                            continue;
                        }
                        if (made == kInvalidNodeRef || made == node) {
                            continue;
                        }
                        const double cost =
                            selection.byCost
                                ? selection.byCost(RewriteCandidate{*match.rule, buildMatch, made})
                                : 0.0;
                        built.push_back(Built{at, match.rule, made, cost});
                    }
                    greedy_ = savedGreedy;
                } catch (...) {
                    greedy_ = savedGreedy;
                    abandonApplication(mark);
                    throw;
                }
                abandonApplication(mark);
                std::vector<Built> unique;
                for (const Built &candidate : built) {
                    bool same = false;
                    for (const Built &kept : unique) {
                        if (kept.made == candidate.made) {
                            same = true;
                            break;
                        }
                    }
                    if (!same) {
                        unique.push_back(candidate);
                    }
                }
                if (unique.empty()) {
                    entry.matches.clear();
                    continue;
                }
                std::vector<const Rule *> rulesLeft;
                for (const Built &candidate : unique) {
                    if (std::find(rulesLeft.begin(), rulesLeft.end(), candidate.rule) ==
                        rulesLeft.end()) {
                        rulesLeft.push_back(candidate.rule);
                    }
                }
                if (rulesLeft.size() == 1) {
                    std::vector<RootMatch> kept;
                    for (RootMatch &match : entry.matches) {
                        if (match.rule == rulesLeft.front()) {
                            kept.push_back(std::move(match));
                        }
                    }
                    entry.matches = std::move(kept);
                    continue;
                }
                std::string names;
                for (size_t i = 0; i < rulesLeft.size(); ++i) {
                    if (i != 0) {
                        names += (i + 1 == rulesLeft.size() ? " and '" : ", '");
                    }
                    names += rulesLeft[i]->name;
                    names += "'";
                }
                for (const Built &candidate : unique) {
                    if (!ruleAdditive(*candidate.rule)) {
                        throw RuleCompileError(
                            std::format(
                                "Rules {} both match the same node in one rewrite, and at least "
                                "one of "
                                "them rewrites the skeleton or a value; this site is ambiguous "
                                "(2.12). "
                                "Narrow the rules with 'when' or split the rewrites.",
                                names));
                    }
                }
                if (!selection.byCost) {
                    throw RuleCompileError(
                        std::format(
                            "Rules {} both match the same node in one rewrite, and the rewrite has "
                            "no "
                            "'by:' to choose between their writings (that choice is part of 2.12). "
                            "Write one rule for the site or split the rewrites.",
                            names));
                }
                const Built *best = &unique.front();
                for (const Built &candidate : unique) {
                    if (candidate.cost < best->cost ||
                        (candidate.cost == best->cost &&
                         canonicalResultLess(candidate.made, best->made))) {
                        best = &candidate;
                    }
                }
                std::vector<RootMatch> kept;
                for (RootMatch &match : entry.matches) {
                    if (match.rule == best->rule) {
                        kept.push_back(std::move(match));
                    }
                }
                entry.matches = std::move(kept);
            }
            if (selected) {
                struct Pick {
                    size_t entry = 0;
                    size_t match = 0;
                    double score = 0.0;
                    int64_t cost = 1;
                    bool hasKey  = false;
                    uint64_t key = 0;
                };
                std::vector<Pick> picks;
                const auto measureMatch =
                    [&](const RootMatch &match, gc_node_ref_t node, RewriteMeasure &out) -> bool {
                    const auto *h = draft_.header(node);
                    if (h == nullptr || !draft_.alive(node)) {
                        return false;
                    }
                    DraftNodeInit base;
                    base.dataType              = h->dataType;
                    base.permissions           = h->permissions;
                    base.region                = draft_.nodeRegion(node);
                    base.origin                = draft_.nodeOrigin(node);
                    base.attrs                 = draft_.nodeAttrs(node);
                    matchPerms_                = h->permissions;
                    const ApplicationMark mark = markApplication();
                    const bool savedGreedy     = greedy_;
                    std::vector<gc_node_ref_t> rhsStatements;
                    gc_node_ref_t made = kInvalidNodeRef;
                    try {
                        // The candidate is measured after its right side is instantiated. Static
                        // calls expand now, as they would when the right side is built outside a
                        // rewrite, and the preview goes back before the next candidate is measured.
                        greedy_ = false;
                        Match buildMatch{*this, node, match.bind, match.remainder, match.segment};
                        buildMatch.paramNames = match.rule->paramNames;
                        made    = build(match.rule->rhs, buildMatch, base, &rhsStatements);
                        greedy_ = savedGreedy;
                        if (made == kInvalidNodeRef || made == node) {
                            abandonApplication(mark);
                            return false;
                        }
                        const RewriteCandidate candidate{*match.rule, buildMatch, made};
                        out = selection.measure(candidate);
                    } catch (const RuleSkipped &) {
                        greedy_ = savedGreedy;
                        abandonApplication(mark);
                        return false;
                    } catch (...) {
                        greedy_ = savedGreedy;
                        abandonApplication(mark);
                        throw;
                    }
                    abandonApplication(mark);
                    return true;
                };
                for (size_t entryAt = 0; entryAt < plan.size(); ++entryAt) {
                    const gc_node_ref_t node = plan[entryAt].node;
                    for (size_t matchAt = 0; matchAt < plan[entryAt].matches.size(); ++matchAt) {
                        RewriteMeasure measure;
                        if (!measureMatch(plan[entryAt].matches[matchAt], node, measure)) {
                            continue;
                        }
                        picks.push_back(
                            Pick{
                                entryAt,
                                matchAt,
                                measure.score,
                                measure.cost,
                                measure.hasKey,
                                measure.key});
                    }
                }
                std::stable_sort(picks.begin(), picks.end(), [](const Pick &a, const Pick &b) {
                    return a.score > b.score;
                });
                std::vector<RootPlan> chosenPlan;
                for (const Pick &pick : picks) {
                    const RootMatch &match = plan[pick.entry].matches[pick.match];
                    if (selection.budget >= 0) {
                        // The cost and the key are what the candidate measured, not the defaults
                        // the plan was collected with: a metric may charge more than one unit, and
                        // two candidates may name the same key and pay for it only once.
                        const bool charge   = !(pick.hasKey && paidKeys.contains(pick.key));
                        const int64_t spend = charge ? std::max<int64_t>(0, pick.cost) : 0;
                        if (spend > budgetLeft()) {
                            continue;
                        }
                        if (charge && pick.hasKey) {
                            paidKeys.insert(pick.key);
                        }
                        budgetSpent += spend;
                    }
                    RootPlan chosen;
                    chosen.node    = plan[pick.entry].node;
                    RootMatch copy = match;
                    copy.score     = pick.score;
                    copy.cost      = pick.cost;
                    copy.hasKey    = pick.hasKey;
                    copy.key       = pick.key;
                    chosen.matches.push_back(std::move(copy));
                    chosenPlan.push_back(std::move(chosen));
                }
                plan = std::move(chosenPlan);
            }
            // The apply pass: the collected matches in the order the collection found them, each
            // re-checked against the draft as it stands now -- the applications before it may have
            // changed the terms it read -- and skipped, for a later round to find again, when it
            // does not hold any more (rewrite design, one round). A match that is applied ends its
            // root, as the first match that applied always did.
            for (RootPlan &entry : plan) {
                if (selection.singleApplication && stats.applied > 0) {
                    break;
                }
                if (!draft_.alive(entry.node)) {
                    continue;
                }
                const gc_node_ref_t node                       = entry.node;
                matchPerms_                                    = draft_.header(node)->permissions;
                const camel::core::sem::PermissionMask context = contextOf(node);
                for (RootMatch &match : entry.matches) {
                    if (selection.singleApplication && stats.applied > 0) {
                        break;
                    }
                    const Rule &rule = *match.rule;
                    // The re-check: the same rule, matched again at the same root. What it
                    // binds now is what the application uses -- the applications before it may
                    // have changed the terms its left side reads -- and a rule that does not
                    // match any more is skipped, for a later round to find whatever is there then.
                    const std::optional<RootMatch> again = matchRuleAt(node, context, rule);
                    if (!again) {
                        continue;
                    }
                    // The caller selects which local deletion guards veto discarded bindings.
                    // Matching, numeric permissions and structural repair remain independent.
                    if (dropsProtected(rule, again->bind, again->remainder)) {
                        continue;
                    }
                    if (rule.action) {
                        // An action rule (graph-editing README 16): the right side is a block over
                        // the draft, not a pattern the engine builds. The block runs after a
                        // savepoint, in the mode that says what its graph operations may do, and
                        // answers the node the matched value became -- or that the application is
                        // dropped and why. A dropped application is taken back to the savepoint,
                        // and the rule is treated as one that did not match at this node.
                        erasedHere.clear();
                        const ApplicationMark mark = markApplication();
                        RuleActionOutcome outcome;
                        // What the block takes over: the root's place, its type and the waits it
                        // had. The block may erase the root or any other node, so these are read
                        // before it runs. The live nodes and their text are kept for the erasures
                        // the block itself makes; the engine's own cleanup sees only its own.
                        const gc_node_ref_t rootRegion = draft_.nodeRegion(node);
                        const camel::core::type::Type *const rootType =
                            draft_.header(node)->dataType;
                        const std::vector<gc_node_ref_t> rootWaits = again->waits;
                        const size_t nodesBefore                   = draft_.nodeSlotCount();
                        const uint64_t mutationsBefore             = draft_.mutations();
                        std::vector<std::pair<gc_node_ref_t, std::string>> blockNodes;
                        blockNodes.reserve(draft_.nodeCount());
                        for (gc_node_ref_t id = 0; id < draft_.nodeSlotCount(); ++id) {
                            if (draft_.alive(id)) {
                                blockNodes.emplace_back(
                                    id,
                                    log != nullptr ? nodeText(transaction(), id) : std::string{});
                            }
                        }
                        std::vector<std::pair<gc_node_ref_t, std::string>> matchedBefore;
                        if (log != nullptr) {
                            matchedBefore.emplace_back(node, nodeText(transaction(), node));
                            for (gc_node_ref_t bound : again->bind) {
                                if (bound == kInvalidNodeRef || std::find_if(
                                                                    matchedBefore.begin(),
                                                                    matchedBefore.end(),
                                                                    [&](const auto &entry) {
                                                                        return entry.first == bound;
                                                                    }) != matchedBefore.end()) {
                                    continue;
                                }
                                matchedBefore.emplace_back(bound, nodeText(transaction(), bound));
                            }
                        }
                        draft_.beginAction(GraphDraft::ActionMode::Rewrite, node);
                        try {
                            outcome = rule.action(
                                Match{*this, node, again->bind, again->remainder, again->segment});
                        } catch (...) {
                            draft_.endAction();
                            throw;
                        }
                        draft_.endAction();
                        if (!outcome.ok) {
                            abandonApplication(mark);
                            noteActionDrop(stats.actionRules, rule.name, outcome.reason);
                            continue;
                        }
                        gc_node_ref_t made = outcome.value;
                        if (made == kInvalidNodeRef || !draft_.alive(made)) {
                            abandonApplication(mark);
                            noteActionDrop(
                                stats.actionRules,
                                rule.name,
                                "its block answered no node the draft has");
                            continue;
                        }
                        // A block that answers the matched value itself and changes nothing has
                        // made no new writing: it is not an application and must not spend a round.
                        if (made == node && draft_.mutations() == mutationsBefore) {
                            abandonApplication(mark);
                            noteActionDrop(
                                stats.actionRules,
                                rule.name,
                                "its block answered the matched value itself and changed nothing");
                            continue;
                        }
                        if (!actionTypeMatches(rootType, draft_.header(made)->dataType)) {
                            abandonApplication(mark);
                            noteActionDrop(
                                stats.actionRules,
                                rule.name,
                                actionTypeMismatchReason(rootType, draft_.header(made)->dataType));
                            continue;
                        }
                        // A value the block made stands where the root stood, so it belongs to
                        // the root's region (docs/design/graph-model/model.cn.md
                        // 5.4). A bound node the block returned keeps its own place.
                        if (made != node && made >= nodesBefore) {
                            draft_.setNodeRegion(made, rootRegion);
                        }
                        // The block edits the draft through graph operations: a node it erased
                        // may still have a congruence row, which is forgotten before anything
                        // reads the index again.
                        forgetErasedRows();
                        std::optional<RewriteStep> step;
                        RewriteStep *recorded = nullptr;
                        if (log != nullptr) {
                            step.emplace();
                            step->rule   = rule.name;
                            step->ruleId = rule.id;
                            step->round  = stats.rounds;
                            for (const auto &[matchedId, text] : matchedBefore) {
                                step->matched.push_back(matchedId);
                                step->matchedText.push_back(text);
                            }
                            step->produced     = made;
                            step->producedText = nodeText(transaction(), made);
                            recorded           = &*step;
                        }
                        // What the block erased is part of this rewrite. Record it before the
                        // engine's own cleanup, which appends after it; the root goes first, as
                        // the engine's own erasures do.
                        const auto recordBlockErased = [&](gc_node_ref_t id,
                                                           const std::string &text) {
                            if (recorded != nullptr) {
                                step->erased.push_back(id);
                                step->erasedText.push_back(text);
                            }
                            ++stats.erased;
                            erasedHere.push_back(id);
                        };
                        if (!draft_.alive(node)) {
                            for (const auto &[id, text] : blockNodes) {
                                if (id == node) {
                                    recordBlockErased(id, text);
                                    break;
                                }
                            }
                        }
                        for (const auto &[id, text] : blockNodes) {
                            if (id != node && !draft_.alive(id)) {
                                recordBlockErased(id, text);
                            }
                        }
                        if (made != node && draft_.alive(node)) {
                            // The block's value stands where the matched root stood: its readers,
                            // its completion references and its place on the chain move to the new
                            // writing, and what the root read that nothing reads any more goes
                            // the way a built replacement's unused inputs go.
                            draft_.takeStatementPlace(node, made);
                            if (draft_.alive(node) && draft_.hasWaits(node)) {
                                draft_.setSyncInputs(node, {});
                            }
                            draft_.replaceAllValueUses(node, made);
                            draft_.replaceCompletionRefs(node, made);
                            if (draft_.entryNode() == node) {
                                draft_.setEntryNode(made);
                            }
                            if (draft_.exitNode() == node) {
                                draft_.setExitNode(made);
                            }
                            if (draft_.outputNode() == node) {
                                draft_.setOutputNode(made);
                            }
                            if (draft_.returnNode() == node) {
                                draft_.setReturnNode(made, draft_.returnKind());
                            }
                            for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                                if (draft_.region(r).result == node) {
                                    draft_.setRegionResult(r, made);
                                }
                            }
                            discardUnusedInputs(node, made, recorded);
                        }
                        // A value that takes the root's place waits for what the root waited for,
                        // as one built by a plain rewrite does. The root may have been erased by
                        // the block, so the waits were read before it ran.
                        if (made != node) {
                            for (gc_node_ref_t wait : rootWaits) {
                                if (wait != made && draft_.alive(wait)) {
                                    (void)draft_.appendWait(made, wait);
                                }
                            }
                        }
                        ++appliedInRound;
                        ++stats.applied;
                        noteActionApplied(stats.actionRules, rule.name);
                        markDirty(made);
                        for (gc_node_ref_t erased : erasedHere) {
                            markDirty(erased);
                        }
                        if (log != nullptr) {
                            log->push_back(std::move(*step));
                        }
                        break;
                    }
                    const bool statementRule = rule.lhs.kind == Pattern::Kind::Segment ||
                                               rule.rhs.kind == Pattern::Kind::Segment;
                    const Pattern &lhsSide   = rule.lhs;
                    const Pattern &rhsSide   = rule.rhs;
                    const Pattern &rhsValuePattern =
                        rhsSide.kind == Pattern::Kind::Segment ? rhsSide.args[0] : rhsSide;
                    const bool rhsValueHasAccess = !rhsValuePattern.accesses.empty();
                    if (lhsSide.kind == Pattern::Kind::Segment &&
                        again->segment.size() != lhsSide.statements.size()) {
                        continue;
                    }
                    // The anchors: each right-side statement that names a left-side statement keeps
                    // the very node the left side matched. The left-side statements no anchor names
                    // are the ones only the left side writes.
                    std::vector<gc_node_ref_t> rhsAnchorAt(
                        rhsSide.kind == Pattern::Kind::Segment ? rhsSide.statements.size() : 0,
                        kInvalidNodeRef);
                    std::vector<uint8_t> lhsKept(
                        lhsSide.kind == Pattern::Kind::Segment ? lhsSide.statements.size() : 0,
                        0);
                    std::vector<gc_node_ref_t> rhsAnchors;
                    if (rhsSide.kind == Pattern::Kind::Segment &&
                        lhsSide.kind == Pattern::Kind::Segment) {
                        for (size_t i = 0; i < rhsSide.statements.size(); ++i) {
                            const int32_t anchor =
                                i < rhsSide.anchorOf.size() ? rhsSide.anchorOf[i] : int32_t(-1);
                            if (anchor >= 0 &&
                                static_cast<size_t>(anchor) < again->segment.size()) {
                                rhsAnchorAt[i] = again->segment[static_cast<size_t>(anchor)];
                                rhsAnchors.push_back(rhsAnchorAt[i]);
                                lhsKept[static_cast<size_t>(anchor)] = 1;
                            }
                        }
                    }
                    std::vector<gc_node_ref_t> lhsOnly;
                    if (lhsSide.kind == Pattern::Kind::Segment) {
                        for (size_t i = 0; i < lhsSide.statements.size(); ++i) {
                            if (lhsKept[i] == 0) {
                                lhsOnly.push_back(again->segment[i]);
                            }
                        }
                    }
                    // A statement only the left side writes is dropped only when it is a read or
                    // a pure statement whose value nothing reads; a write is kept, and no
                    // condition here proves the absence of another reader (principle 11.2).
                    bool lhsOnlySafe = true;
                    for (size_t i = 0; i < lhsSide.statements.size() && lhsOnlySafe; ++i) {
                        if (lhsKept[i] != 0) {
                            continue;
                        }
                        const Pattern &statement = lhsSide.statements[i];
                        bool writes              = false;
                        for (const PatternAccess &access : statement.accesses) {
                            writes = writes || (access.mode & 2) != 0;
                        }
                        const gc_node_ref_t target = again->segment[i];
                        if (writes || draft_.namesNode(target) ||
                            !draft_.normUsersOf(target).empty() ||
                            !draft_.withUsersOf(target).empty()) {
                            lhsOnlySafe = false;
                        }
                    }
                    if (!lhsOnlySafe) {
                        continue;
                    }
                    anchored = rhsAnchors;
                    const std::vector<gc_node_ref_t> &chosen{again->bind};
                    const std::vector<gc_node_ref_t> &chosenWaits{again->waits};
                    const std::vector<gc_node_ref_t> &chosenTerms{again->terms};
                    const MatchRemainder &chosenRemainder{again->remainder};
                    const auto *h = draft_.header(node);
                    DraftNodeInit base;
                    base.dataType              = h->dataType;
                    base.permissions           = h->permissions;
                    base.region                = draft_.nodeRegion(node);
                    base.origin                = draft_.nodeOrigin(node);
                    base.attrs                 = draft_.nodeAttrs(node);
                    const size_t before        = draft_.nodeSlotCount();
                    const size_t staticBefore  = staticCalls_.size();
                    const ApplicationMark mark = markApplication();
                    gc_node_ref_t made         = kInvalidNodeRef;
                    std::vector<gc_node_ref_t> rhsStatements;
                    try {
                        Match buildMatch{*this, node, chosen, chosenRemainder, again->segment};
                        buildMatch.paramNames = rule.paramNames;
                        made = build(rule.rhs, buildMatch, base, &rhsStatements);
                    } catch (const RuleSkipped &) {
                        // The right side was abandoned partway through building it (a constant of the
                        // rule faults): one application is all or nothing, so what it had already made
                        // goes back with it and the next rule sees the draft it started from.
                        abandonApplication(mark);
                        continue;
                    }
                    if (made == node) {
                        // A rule whose right side is the same call written `static` (the inline
                        // rule's `h(x) => static h(x)`) makes no new node: the call is expanded in
                        // place, and the other statements of such a right side are abandoned with
                        // the application. The call itself is the call this application deferred;
                        // no other call of the right side survives the rollback to be expanded.
                        const bool deferredRoot = std::find(
                                                      staticCalls_.begin() + staticBefore,
                                                      staticCalls_.end(),
                                                      node) != staticCalls_.end();
                        abandonApplication(mark);
                        if (!deferredRoot) {
                            continue;
                        }
                        // The expansion owns a segment of its own: a step that cannot be done takes
                        // back only what the expansion changed, leaving the draft as the build
                        // found it.
                        const ApplicationMark expansionMark = markApplication();
                        const StaticExpansion expanded      = expandDeferred(node);
                        if (expanded.node == kInvalidNodeRef) {
                            abandonApplication(expansionMark);
                            continue;
                        }
                        markDirty(expanded.node);
                        ++appliedInRound;
                        ++stats.applied;
                        continue;
                    }
                    if (statementRule) {
                        // The value is not one of the statements: a right-side value that binds to
                        // an anchor would have to stand both in the chain and at its end.
                        if (std::find(rhsStatements.begin(), rhsStatements.end(), made) !=
                            rhsStatements.end()) {
                            abandonApplication(mark);
                            continue;
                        }
                        // A value that is an existing effect node has a place of its own already;
                        // the chain and order wiring below only builds new statements.
                        if (made < before && rhsValueHasAccess) {
                            abandonApplication(mark);
                            continue;
                        }
                        bool lhsOnlyStillFree = true;
                        for (gc_node_ref_t target : lhsOnly) {
                            if (!draft_.alive(target)) {
                                continue;
                            }
                            if (!draft_.normUsersOf(target).empty() ||
                                !draft_.withUsersOf(target).empty()) {
                                lhsOnlyStillFree = false;
                                break;
                            }
                        }
                        if (!lhsOnlyStillFree) {
                            abandonApplication(mark);
                            continue;
                        }
                    }
                    // Where the left side's block stood. A statement block's value is the end of
                    // its chain: when the value is itself a statement the root is the chain's tail;
                    // when the value is pure the block's value gate names the chain's tail.
                    // A `sync` block's value gate waits on the value itself: the value is the
                    // chain's tail. A plain block's return gate waits on the block's statements
                    // (the writes that must run before the value leaves), not on the value, so it
                    // is not a chain gate.
                    const gc_node_ref_t candidateGate = valueGateOf(node);
                    bool gateWaitsOnValue             = false;
                    if (candidateGate != kInvalidNodeRef) {
                        const auto gateWaits = draft_.waitInputsOf(candidateGate);
                        gateWaitsOnValue =
                            std::find(gateWaits.begin(), gateWaits.end(), node) != gateWaits.end();
                    }
                    const bool rootOnChain = statementRule && gateWaitsOnValue;
                    const gc_node_ref_t valueGate =
                        statementRule && !rootOnChain && !draft_.hasWaits(node) ? candidateGate
                                                                                : kInvalidNodeRef;
                    const bool syncTarget = rootOnChain || valueGate != kInvalidNodeRef;
                    // The root's own place before the replacement: whether anything followed it on
                    // the chain, and whether it was the block's value. A pure replacement for a
                    // value that ends the block needs a value gate of its own when nothing followed
                    // the root (takeStatementPlace makes one only for the waits it carries over).
                    const bool rootHadSyncUsers = rootOnChain && !draft_.syncUsersOf(node).empty();
                    bool rootWasResult =
                        statementRule &&
                        (draft_.returnNode() == node || draft_.exitNode() == node ||
                         draft_.outputNode() == node || draft_.entryNode() == node);
                    if (statementRule && !rootWasResult) {
                        for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                            rootWasResult = rootWasResult || draft_.region(r).result == node;
                        }
                    }
                    std::vector<gc_node_ref_t> targetRun = again->segment;
                    if (rootOnChain) {
                        targetRun.push_back(node);
                    }
                    if (valueGate != kInvalidNodeRef) {
                        targetRun.push_back(valueGate);
                    }
                    gc_node_ref_t chainPred = kInvalidNodeRef;
                    if (statementRule) {
                        gc_node_ref_t first = kInvalidNodeRef;
                        if (!again->segment.empty()) {
                            first = again->segment.front();
                        } else if (rootOnChain) {
                            first = node;
                        } else if (valueGate != kInvalidNodeRef) {
                            first = valueGate;
                        }
                        if (first != kInvalidNodeRef) {
                            const auto preds = draft_.waitInputsOf(first);
                            if (preds.size() > 1) {
                                abandonApplication(mark);
                                continue;
                            }
                            if (!preds.empty()) {
                                chainPred = preds.front();
                            }
                        }
                    }
                    std::vector<gc_node_ref_t> boundaryPreds;
                    std::vector<gc_node_ref_t> boundarySuccs;
                    if (statementRule && !syncTarget) {
                        for (gc_node_ref_t member : targetRun) {
                            for (gc_node_ref_t pred : draft_.orderedAfterOf(member)) {
                                if (std::find(targetRun.begin(), targetRun.end(), pred) ==
                                        targetRun.end() &&
                                    std::find(boundaryPreds.begin(), boundaryPreds.end(), pred) ==
                                        boundaryPreds.end()) {
                                    boundaryPreds.push_back(pred);
                                }
                            }
                            for (gc_node_ref_t user : draft_.orderUsersOf(member)) {
                                if (std::find(targetRun.begin(), targetRun.end(), user) ==
                                        targetRun.end() &&
                                    std::find(boundarySuccs.begin(), boundarySuccs.end(), user) ==
                                        boundarySuccs.end()) {
                                    boundarySuccs.push_back(user);
                                }
                            }
                        }
                    }
                    // Everything the match read that ordered it: the root's own waits and those of
                    // the operator terms the law stops reading. A law over data inputs is sound
                    // whatever the node is ordered after, but the engine must not move the
                    // computation across an effect, so the writing that replaces it waits for all
                    // of them (design principles 3.3, 3.4).
                    const std::vector<gc_node_ref_t> &waits = chosenWaits;
                    // A node that already existed cannot be made to wait without risking a cycle. A
                    // statement block's chain is rebuilt below instead of moving the root's waits.
                    if (!statementRule && !waits.empty() && made < before) {
                        abandonApplication(mark);
                        continue;
                    }
                    // The attribution of this rewrite (rewrite design 8.7). The step is made only
                    // when a log was asked for, so a plain rewrite allocates nothing for it; the
                    // text of the nodes is read now, because the erased ones lose it below.
                    std::optional<RewriteStep> step;
                    RewriteStep *recorded = nullptr;
                    if (log != nullptr) {
                        step.emplace();
                        step->rule   = rule.name;
                        step->ruleId = rule.id;
                        step->round  = stats.rounds;
                        step->matched.push_back(node);
                        step->matchedText.push_back(nodeText(transaction(), node));
                        for (gc_node_ref_t bound : chosen) {
                            if (bound == kInvalidNodeRef ||
                                std::find(step->matched.begin(), step->matched.end(), bound) !=
                                    step->matched.end()) {
                                continue;
                            }
                            step->matched.push_back(bound);
                            step->matchedText.push_back(nodeText(transaction(), bound));
                        }
                        step->produced     = made;
                        step->producedText = nodeText(transaction(), made);
                        recorded           = &*step;
                    }
                    // The gates that carried the root's value through the block's end. They wait on
                    // the root only because it was the chain's last statement; when the right side
                    // ends in a pure value, its last statement is now the chain's end and those
                    // gates wait on it, not on the value node.
                    std::vector<gc_node_ref_t> rootValueGates;
                    if (statementRule && rootOnChain && !rhsValueHasAccess) {
                        for (gc_node_ref_t user : draft_.syncUsersOf(node)) {
                            if (draft_.alive(user) &&
                                draft_.header(user)->kind == GCNodeKind::Gate) {
                                rootValueGates.push_back(user);
                            }
                        }
                    }
                    draft_.takeStatementPlace(node, made);
                    // The place moved to the replacement: the node it replaces stands after
                    // nothing now, so the chain closed over its old terms below does not find it
                    // there as a second follower and give it a place of its own again (which kept
                    // it alive, and applied the rule to it a second time).
                    if (draft_.alive(node) && draft_.hasWaits(node)) {
                        draft_.setSyncInputs(node, {});
                    }
                    draft_.replaceAllValueUses(node, made);
                    draft_.replaceCompletionRefs(node, made);
                    if (statementRule) {
                        if (!syncTarget) {
                            // A plain block has no statement chain: carrying the root's sync
                            // waits (the read's wait on the write it read) to a pure replacement
                            // would make it the tail of a chain the block does not have and end
                            // that chain on a data node. The block's ordering is rebuilt below.
                            draft_.setSyncInputs(made, {});
                        }
                        if (syncTarget) {
                            gc_node_ref_t chainEnd = kInvalidNodeRef;
                            const bool rootValueGatesTakeWait =
                                rootOnChain && !rhsValueHasAccess && !rootValueGates.empty();
                            if (rootOnChain) {
                                if (rhsValueHasAccess) {
                                    chainEnd = made;
                                } else {
                                    for (gc_node_ref_t user : draft_.normUsersOf(made)) {
                                        const DraftNodeHeader *header = draft_.header(user);
                                        if (header != nullptr && header->kind == GCNodeKind::Gate &&
                                            user >= before && draft_.hasWaits(user)) {
                                            chainEnd = user;
                                            break;
                                        }
                                    }
                                }
                            } else {
                                chainEnd = valueGate;
                            }
                            // Insert the right side's statements, in their written order, between
                            // the chain before the segment and the value's place.
                            gc_node_ref_t prev = chainPred;
                            for (gc_node_ref_t item : rhsStatements) {
                                // A right side's value that the lowering also lists with its
                                // statements is not a statement of the chain: only a node the chain
                                // can place (a GATE, or a statement by the chain's own question)
                                // takes a place. A pure value ends the segment's statements, and
                                // the place it is handed is the value's (taken below).
                                const DraftNodeHeader *itemHeader = draft_.header(item);
                                if (item == made || itemHeader == nullptr ||
                                    (itemHeader->kind != GCNodeKind::Gate &&
                                     !camel::runtime::isChainStatement(draft_, item))) {
                                    continue;
                                }
                                std::vector<gc_node_ref_t> preds;
                                if (prev != kInvalidNodeRef) {
                                    preds.push_back(prev);
                                }
                                // The chain link is rewritten; a wait the right-side statement has
                                // on a write it reads stays beside it (resources.cn.md 7).
                                draft_.setChainInputs(item, preds);
                                prev = item;
                            }
                            if (chainEnd != kInvalidNodeRef) {
                                std::vector<gc_node_ref_t> preds;
                                if (prev != kInvalidNodeRef) {
                                    preds.push_back(prev);
                                }
                                draft_.setChainInputs(chainEnd, preds);
                            } else if (rootValueGatesTakeWait) {
                                // The block's value is still carried by the gates that carried the
                                // root's: they now wait on the right side's last statement, and the
                                // value itself stays out of the chain.
                                std::vector<gc_node_ref_t> waits;
                                if (prev != kInvalidNodeRef) {
                                    waits.push_back(prev);
                                }
                                for (gc_node_ref_t gate : rootValueGates) {
                                    if (draft_.alive(gate)) {
                                        draft_.setSyncInputs(gate, waits);
                                    }
                                }
                                draft_.setSyncInputs(made, {});
                            } else if (rootOnChain && !rhsValueHasAccess) {
                                if (!rootHadSyncUsers && rootWasResult) {
                                    // Nothing follows the root, so no gate took its place: the
                                    // block's value is now the pure replacement, and the value gate
                                    // that carries the chain to the block's end has to be made
                                    // here. It forwards the value and waits on the last right-side
                                    // statement.
                                    const DraftNodeHeader *madeHeader = draft_.header(made);
                                    if (madeHeader != nullptr) {
                                        const gc_node_ref_t gate = draft_.addNode(
                                            DraftNodeInit{
                                                .dataIndex = madeHeader->dataIndex,
                                                .dataType  = madeHeader->dataType,
                                                .kind      = GCNodeKind::Gate,
                                                .region    = draft_.nodeRegion(node),
                                                .normInputs =
                                                    std::span<const gc_node_ref_t>(&made, 1),
                                            });
                                        chainEnd = gate;
                                        // The value is forwarded by the gate, not a statement of
                                        // the chain itself; takeStatementPlace may have given it
                                        // the root's wait when nothing followed the root.
                                        draft_.setSyncInputs(made, {});
                                        draft_.replaceCompletionRefs(made, gate);
                                        if (draft_.outputNode() == made)
                                            draft_.setOutputNode(gate);
                                        if (draft_.returnNode() == made)
                                            draft_.setReturnNode(gate, draft_.returnKind());
                                        for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                                            if (draft_.region(r).result == made)
                                                draft_.setRegionResult(r, gate);
                                        }
                                        std::vector<gc_node_ref_t> gatePreds;
                                        if (prev != kInvalidNodeRef) {
                                            gatePreds.push_back(prev);
                                        }
                                        draft_.setSyncInputs(gate, gatePreds);
                                    }
                                } else {
                                    // The pure value is the end of the chain itself, without a
                                    // gate when nothing takes a place after it and it ends the
                                    // block: it waits on the last right-side statement (or on the
                                    // statement the segment followed when the right side writes
                                    // none), not on the left side's last statement, which may have
                                    // been removed. A pure value that followers take a place after,
                                    // or that does not end the block, needs a GATE to carry the
                                    // chain instead of ending it on the pure value.
                                    std::vector<gc_node_ref_t> preds;
                                    if (prev != kInvalidNodeRef) {
                                        preds.push_back(prev);
                                    }
                                    const DraftNodeHeader *madeHeader = draft_.header(made);
                                    const bool needsGate = rootHadSyncUsers || !rootWasResult ||
                                                           !draft_.syncUsersOf(made).empty();
                                    if (needsGate && madeHeader != nullptr &&
                                        madeHeader->kind != GCNodeKind::Gate) {
                                        const gc_node_ref_t gate = draft_.addNode(
                                            DraftNodeInit{
                                                .dataIndex = madeHeader->dataIndex,
                                                .dataType  = madeHeader->dataType,
                                                .kind      = GCNodeKind::Gate,
                                                .region    = draft_.nodeRegion(made),
                                                .normInputs =
                                                    std::span<const gc_node_ref_t>(&made, 1),
                                            });
                                        const std::vector<gc_node_ref_t> followers(
                                            draft_.syncUsersOf(made).begin(),
                                            draft_.syncUsersOf(made).end());
                                        draft_.setSyncInputs(made, {});
                                        for (gc_node_ref_t user : followers) {
                                            const DraftNodeHeader *userHeader = draft_.header(user);
                                            if (user != gate && draft_.alive(user) &&
                                                userHeader != nullptr &&
                                                userHeader->kind != GCNodeKind::Gate) {
                                                const gc_node_ref_t only[1] = {gate};
                                                draft_.setChainInputs(user, only);
                                            }
                                        }
                                        draft_.replaceCompletionRefs(made, gate);
                                        if (draft_.outputNode() == made)
                                            draft_.setOutputNode(gate);
                                        if (draft_.returnNode() == made)
                                            draft_.setReturnNode(gate, draft_.returnKind());
                                        for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                                            if (draft_.region(r).result == made)
                                                draft_.setRegionResult(r, gate);
                                        }
                                        chainEnd = gate;
                                        draft_.setSyncInputs(gate, preds);
                                    } else {
                                        draft_.setChainInputs(made, preds);
                                    }
                                }
                            }
                            // A pure value that replaced a value with a value gate keeps the
                            // gate's place. When the new value is itself a statement the gate would
                            // wait on its own value, so the gate gives its place and its uses to
                            // the value.
                            if (valueGate != kInvalidNodeRef && rhsValueHasAccess) {
                                draft_.replaceAllValueUses(valueGate, made);
                                draft_.replaceCompletionRefs(valueGate, made);
                                // The value statement takes the gate's place at the end of the
                                // chain; the gate itself leaves the chain with its waits cleared.
                                std::vector<gc_node_ref_t> madePreds;
                                if (prev != kInvalidNodeRef) {
                                    madePreds.push_back(prev);
                                }
                                draft_.setChainInputs(made, madePreds);
                                draft_.setSyncInputs(valueGate, {});
                                if (draft_.entryNode() == valueGate)
                                    draft_.setEntryNode(made);
                                if (draft_.exitNode() == valueGate)
                                    draft_.setExitNode(made);
                                if (draft_.outputNode() == valueGate)
                                    draft_.setOutputNode(made);
                                if (draft_.returnNode() == valueGate)
                                    draft_.setReturnNode(made, draft_.returnKind());
                                for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                                    if (draft_.region(r).result == valueGate)
                                        draft_.setRegionResult(r, made);
                                }
                            }
                            for (gc_node_ref_t target : lhsOnly) {
                                if (draft_.alive(target)) {
                                    draft_.setSyncInputs(target, {});
                                }
                            }
                        } else {
                            // Non-`sync`: a statement's place is given by order edges on the
                            // resources it shares with the statements around it. The new
                            // statements wait for what the left side's statements waited for and
                            // are waited on by what waited on them; that keeps the segment's place
                            // without ordering resources the rule does not share.
                            struct OrderedItem {
                                gc_node_ref_t node                         = kInvalidNodeRef;
                                const std::vector<PatternAccess> *accesses = nullptr;
                                bool isNew                                 = false;
                            };
                            std::vector<OrderedItem> items;
                            for (size_t i = 0; i < rhsStatements.size(); ++i) {
                                const bool isAnchor =
                                    i < rhsAnchorAt.size() && rhsAnchorAt[i] != kInvalidNodeRef;
                                items.push_back(
                                    OrderedItem{
                                        rhsStatements[i],
                                        i < rhsSide.statements.size()
                                            ? &rhsSide.statements[i].accesses
                                            : nullptr,
                                        !isAnchor});
                            }
                            if (rhsValueHasAccess) {
                                items.push_back(OrderedItem{made, &rhsValuePattern.accesses, true});
                            }
                            const auto conflict = [](const std::vector<PatternAccess> *a,
                                                     const std::vector<PatternAccess> *b) {
                                if (a == nullptr || b == nullptr) {
                                    return false;
                                }
                                for (const PatternAccess &x : *a) {
                                    for (const PatternAccess &y : *b) {
                                        if (x.resource == y.resource &&
                                            ((x.mode | y.mode) & 2) != 0) {
                                            return true;
                                        }
                                    }
                                }
                                return false;
                            };
                            for (size_t i = 0; i < items.size(); ++i) {
                                if (items[i].isNew) {
                                    for (gc_node_ref_t pred : boundaryPreds) {
                                        (void)draft_.appendOrderDependency(items[i].node, pred);
                                    }
                                    for (gc_node_ref_t succ : boundarySuccs) {
                                        (void)draft_.appendOrderDependency(succ, items[i].node);
                                    }
                                }
                                for (size_t j = i + 1; j < items.size(); ++j) {
                                    if ((items[i].isNew || items[j].isNew) &&
                                        conflict(items[i].accesses, items[j].accesses)) {
                                        (void)draft_.appendOrderDependency(
                                            items[j].node,
                                            items[i].node);
                                    }
                                }
                            }
                        }
                    } else {
                        for (gc_node_ref_t wait : waits) {
                            if (wait != made) {
                                (void)draft_.appendWait(made, wait);
                            }
                        }
                    }
                    if (draft_.entryNode() == node)
                        draft_.setEntryNode(made);
                    if (draft_.exitNode() == node)
                        draft_.setExitNode(made);
                    if (draft_.outputNode() == node)
                        draft_.setOutputNode(made);
                    if (draft_.returnNode() == node)
                        draft_.setReturnNode(made, draft_.returnKind());
                    for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
                        if (draft_.region(r).result == node) {
                            draft_.setRegionResult(r, made);
                        }
                    }
                    // The replacement stands for the whole matched left side, not for its root
                    // alone. A term the right side no longer reads was a statement of that left
                    // side -- in a `sync` block the computations the matched expression is written
                    // in run as statements of the block's chain -- and the place it held there is
                    // the left side's to give up. The chain closes over the term (`closeChainOver`:
                    // what the term waited for is what the statements after it wait for, in both
                    // the sync and the control kind), so what the block says where the matched
                    // expression stood is the left side's own statements
                    // (docs/design/evaluation/evaluation.cn.md 7).
                    //
                    // A term whose value something outside the left side still reads keeps its
                    // place: closing the chain over a statement another reader waits for would take
                    // an ordering a live statement stands in, so the check asks for terms read by
                    // nothing but the left side itself. A term the right side still reads stands
                    // outside that set by construction -- the code just built for it reads the term
                    // -- so a law that keeps a term as its value keeps the term where it was.
                    //
                    // Closing the chain is all this does. The term is then a value nobody reads on
                    // a chain nobody waits for, and `eraseUnusedInputs` right after is what erases
                    // it, as it erases the root's other discarded inputs. A matched term takes part
                    // in a rule (`takesPart`; the matcher refuses one that does not), so the
                    // deletion is the plain unread-node one and no guard is asked about it: what a
                    // rewrite erases is the pass's to decide (design principles 10.5).
                    {
                        const std::vector<gc_node_ref_t> &leftSide = chosenTerms;
                        const auto sitsInLeftSide = [&](gc_node_ref_t at) {
                            return at == node || std::find(leftSide.begin(), leftSide.end(), at) !=
                                                     leftSide.end();
                        };
                        for (gc_node_ref_t inside : leftSide) {
                            if (inside == node || !draft_.alive(inside) || isAnchored(inside)) {
                                continue;
                            }
                            bool readOutside = false;
                            for (gc_node_ref_t user : draft_.normUsersOf(inside)) {
                                readOutside = readOutside || !sitsInLeftSide(user);
                            }
                            for (gc_node_ref_t user : draft_.withUsersOf(inside)) {
                                readOutside = readOutside || !sitsInLeftSide(user);
                            }
                            if (readOutside) {
                                continue;
                            }
                            draft_.closeChainOver(inside);
                        }
                    }
                    // What this application erases is counted and indexed back only if the
                    // deferred static expansion below takes the application back.
                    const size_t erasedBefore = stats.erased;
                    erasedHere.clear();
                    discardUnusedInputs(node, made, recorded, statementRule);
                    if (rhsValuePattern.kind == Pattern::Kind::Call) {
                        // A rewrite whose value is a call to the function the matched call names
                        // replaces that access: the new call takes the old call's place and
                        // carries its effects. A matched call term the right side no longer reads
                        // is not kept as a second access. Whether the old call is a read or a
                        // write, the new same-callee call stands where it stood: a pure old call
                        // leaves as an unused read would, and an effectful one leaves with its
                        // effect carried by the new call. Calls of other callees keep the
                        // conservative call guard.
                        const auto calleeGraphOf = [&](gc_node_ref_t at) {
                            const auto *header = draft_.header(at);
                            if (header == nullptr) {
                                return kInvalidGraphId;
                            }
                            if (header->kind == GCNodeKind::Func ||
                                header->kind == GCNodeKind::Bind) {
                                if (const GCGraph *target = draft_.calleeGraphOf(at)) {
                                    return target->id();
                                }
                                return draft_.calleeIdOf(at);
                            }
                            if (header->kind == GCNodeKind::Call) {
                                const auto callee = draft_.withInputsOf(at);
                                if (!callee.empty()) {
                                    const auto *calleeHeader = draft_.header(callee[0]);
                                    if (calleeHeader != nullptr &&
                                        (calleeHeader->kind == GCNodeKind::Func ||
                                         calleeHeader->kind == GCNodeKind::Bind)) {
                                        if (const GCGraph *target =
                                                draft_.calleeGraphOf(callee[0])) {
                                            return target->id();
                                        }
                                        return draft_.calleeIdOf(callee[0]);
                                    }
                                }
                            }
                            return kInvalidGraphId;
                        };
                        const GraphId replacementCallee = calleeGraphOf(made);
                        // A callee that is not a Func or Bind is a function value the program
                        // computes at run time. It has no graph to compare, so a call through one
                        // is the same access as an old call through one only when both name the
                        // same function-value node. A different function value keeps the old call:
                        // it may be another function with other effects. An old Func or Bind
                        // callee, and a replacement that is one, stay on the graph comparison
                        // above.
                        const auto dynamicCalleeOf = [&](gc_node_ref_t at) -> gc_node_ref_t {
                            const auto *header = draft_.header(at);
                            if (header == nullptr || header->kind != GCNodeKind::Call) {
                                return kInvalidNodeRef;
                            }
                            const auto callee = draft_.withInputsOf(at);
                            if (callee.empty()) {
                                return kInvalidNodeRef;
                            }
                            const auto *calleeHeader = draft_.header(callee[0]);
                            if (calleeHeader == nullptr || calleeHeader->kind == GCNodeKind::Func ||
                                calleeHeader->kind == GCNodeKind::Bind) {
                                return kInvalidNodeRef;
                            }
                            return callee[0];
                        };
                        const gc_node_ref_t replacementDynamic = dynamicCalleeOf(made);
                        if (isValid(replacementCallee) || replacementDynamic != kInvalidNodeRef) {
                            for (gc_node_ref_t term : chosenTerms) {
                                if (term == made || !draft_.alive(term) || isAnchored(term) ||
                                    draft_.namesNode(term)) {
                                    continue;
                                }
                                const auto *termHeader = draft_.header(term);
                                if (termHeader == nullptr ||
                                    (termHeader->kind != GCNodeKind::Func &&
                                     termHeader->kind != GCNodeKind::Call)) {
                                    continue;
                                }
                                if (isValid(replacementCallee)) {
                                    if (calleeGraphOf(term) != replacementCallee) {
                                        continue;
                                    }
                                } else if (dynamicCalleeOf(term) != replacementDynamic) {
                                    continue;
                                }
                                discardUnusedInputs(term, made, recorded, true);
                            }
                        }
                    }
                    if (statementRule) {
                        // The statements only the left side wrote leave with the root's place; the
                        // chain and order wiring above has already taken them out of the block's
                        // order, so what is left for each is the plain unread-node deletion.
                        for (gc_node_ref_t target : lhsOnly) {
                            if (draft_.alive(target)) {
                                discardUnusedInputs(target, made, recorded, true);
                            }
                        }
                        if (valueGate != kInvalidNodeRef && rhsValueHasAccess &&
                            draft_.alive(valueGate)) {
                            discardUnusedInputs(valueGate, made, recorded);
                        }
                        for (gc_node_ref_t item : rhsStatements) {
                            markDirty(item);
                        }
                    }
                    // The `static` calls this application deferred are expanded now, in the
                    // call's place: the replacement is placed and cleaned up, so an inline splice
                    // writes the callee's statements into the chain that ran through the call. A
                    // step that cannot be done takes the application back whole; no call of this
                    // application is left for a later one to expand.
                    std::vector<gc_node_ref_t> deferred(
                        staticCalls_.begin() + staticBefore,
                        staticCalls_.end());
                    staticCalls_.resize(staticBefore);
                    bool staticFailed = false;
                    std::vector<gc_node_ref_t> expandedValues;
                    gc_node_ref_t expandedMade = kInvalidNodeRef;
                    for (const gc_node_ref_t call : deferred) {
                        if (!draft_.alive(call)) {
                            continue;
                        }
                        const StaticExpansion expanded = expandDeferred(call);
                        if (expanded.node == kInvalidNodeRef) {
                            staticFailed = true;
                            break;
                        }
                        if (call == made) {
                            expandedMade = expanded.node;
                        }
                        expandedValues.push_back(expanded.node);
                    }
                    if (staticFailed) {
                        abandonApplication(mark);
                        // The cleanup above counted and unindexed what it erased; the rollback
                        // put those nodes back, so their rows and the counters come back with
                        // them. The nodes this application queued or deferred are already back at
                        // the mark.
                        stats.erased = erasedBefore;
                        for (gc_node_ref_t erased : erasedHere) {
                            if (draft_.alive(erased)) {
                                index(erased);
                            }
                        }
                        for (gc_node_ref_t call : deferred) {
                            if (draft_.alive(call)) {
                                index(call);
                            }
                        }
                        continue;
                    }
                    if (expandedMade != kInvalidNodeRef) {
                        made = expandedMade;
                    }
                    ++appliedInRound;
                    ++stats.applied;
                    // What the next round has to ask again: the node that took the place, the
                    // values the static calls became, and everything this application erased (a
                    // statement whose chain was closed moved its neighbours' waits). `markDirty`
                    // closes that upwards over the readers.
                    for (gc_node_ref_t expanded : expandedValues) {
                        markDirty(expanded);
                    }
                    markDirty(made);
                    for (gc_node_ref_t erased : erasedHere) {
                        markDirty(erased);
                    }
                    if (log != nullptr) {
                        log->push_back(std::move(*step));
                    }
                    break;
                }
            }
            // The nodes this round made join the table at the end, where walking every slot would
            // have reached them: their ids are larger than every id it holds.
            appendRootCandidates(slots);
            // A call a right side built (and the callee it calls) is a term the next round has to
            // ask: the application marks its replacement and the nodes that read it, but not the
            // terms it made underneath. They are exactly the slots this round added.
            for (gc_node_ref_t at = slots; at < draft_.nodeSlotCount(); ++at) {
                if (draft_.alive(at)) {
                    markDirty(at);
                }
            }
            // The next round's roots: the dirty nodes that can be a rule's root, ascending. A node
            // the walk would have reached and found nothing to do with is not listed again -- its
            // terms did not move, so its answer did not either.
            pending.clear();
            for (gc_node_ref_t at = 0; at < dirty.size(); ++at) {
                if (dirty[at] != 0 && rootedOperator(draft_, at)) {
                    pending.push_back(at);
                }
            }
            std::fill(dirty.begin(), dirty.end(), 0);
            if (appliedInRound == 0) {
                stats.fixpoint = true;
                break;
            }
        }
    } catch (...) {
        greedy_ = false;
        // What the failed run made, changed and erased goes back with it: the inner applications
        // that landed are taken back by the same journal, and the draft a caller holds after a
        // failure is the draft it passed in.
        abandonApplication(start);
        draft_.endUndo();
        throw;
    }
    greedy_ = false;
    draft_.endUndo();
    return stats;
}

SaturateStats DraftWritings::saturate(std::span<const Rule> rules, const Budget &budget) {
    SaturateStats stats;
    for (const Rule &rule : rules) {
        if (rule.lhs.kind == Pattern::Kind::Segment || rule.rhs.kind == Pattern::Kind::Segment ||
            rule.statementRoot) {
            throw RuleCompileError(
                std::format(
                    "Rule '{}' is a statement-block rule: a saturation rewrites values and has no "
                    "definition for adding or removing statements, so use rewrite instead "
                    "(principle 11.2).",
                    rule.name));
        }
    }
    GraphDraft::WritingScope scope(draft_);
    std::vector<std::shared_ptr<const RuleBatch>> materializedRules;
    EngineRootScope roots(transaction(), rules, &materializedRules);
    rebuild();
    struct Found {
        const Rule *rule;
        gc_node_ref_t root;
        std::vector<gc_node_ref_t> vars;
        MatchRemainder remainder;
        std::shared_ptr<const RuleBatch> materialized;
    };
    // The nodes a rule may be rooted at, by operator, ascending: the draft's one candidate table,
    // shared with the greedy driver (`rebuildRootCandidates`, writings_internal.h
    // `Index::RootCandidates`). This driver looks its rules up in the buckets instead of walking
    // the table's order, and asks `alive` at each node because a taken-back round may have erased
    // the node a bucket names (rebuilding from every slot would never have listed it).
    rebuildRootCandidates();
    for (; stats.rounds < budget.rounds; ++stats.rounds) {
        // All the matches of the round are found before any is applied.
        std::vector<Found> found;
        const auto findBegan = std::chrono::steady_clock::now();
        // The slots this round starts with. Read-only for the rest of the round: the draft only
        // appends, so `[slots, nodeSlotCount())` is exactly the ids this round made.
        const size_t slots   = draft_.nodeSlotCount();
        const auto consider  = [&](gc_node_ref_t node,
                                   camel::core::sem::PermissionMask context,
                                   const Rule &rule,
                                   std::shared_ptr<const RuleBatch>
                                       materialized) {
            matchPerms_ = draft_.header(node)->permissions;
            std::vector<Item> work{{&rule.lhs, node}};
            const size_t neededVars = ruleVarCount(rule);
            std::vector<gc_node_ref_t> bind(neededVars, kInvalidNodeRef);
            std::vector<uint8_t> bound(neededVars, 0);
            MatchRemainder remainder;
            matchFrom(
                context,
                work,
                0,
                bind,
                bound,
                nullptr,
                nullptr, // saturation leaves the alternatives standing: nothing is erased
                !ordered_ && !rule.twoWay,
                [&] {
                    if (!rule.when || rule.when(Match{*this, node, bind, remainder})) {
                        // Saturation uses the same selected admission guards as greedy rewriting.
                        // Extraction chooses from admitted alternatives; it cannot restore a guard.
                        if (dropsProtected(rule, bind, remainder)) {
                            return false;
                        }
                        found.push_back(Found{&rule, node, bind, remainder, materialized});
                        return true;
                    }
                    return false;
                },
                &remainder);
        };
        for (size_t r = 0; r < rules.size(); ++r) {
            const Rule &rule = rules[r];
            if (rule.materialize) {
                // Saturation leaves call roots out: a call writes an effect and a saturation keeps
                // alternatives standing. A one-way generic rule is asked at the roots of its head.
                // A two-way rule also has its right side as a left side when the other direction is
                // taken, and that side's root operator is not named by the declaration's head, so
                // such a rule is asked at every operator root; its concrete rules still decide the
                // match.
                const auto atNode = [&](gc_node_ref_t node) {
                    // A round that was taken back erased the nodes it made, and their ids were
                    // appended to these buckets as it went: a bucket may name a node the draft no
                    // longer has, which rebuilding from every slot would never have listed.
                    if (!draft_.alive(node) || !takesPart(node)) {
                        return;
                    }
                    const camel::core::sem::PermissionMask context = contextOf(node);
                    if ((rule.needs & ~context) != 0) {
                        return;
                    }
                    std::shared_ptr<const RuleBatch> batch =
                        rule.materialize(nodeTypesAt(draft_, node, rule.packSiteDepth));
                    if (!batch) {
                        return;
                    }
                    materializedRules.push_back(batch);
                    for (const Rule &concrete : batch->rules) {
                        if ((concrete.needs & ~context) != 0) {
                            continue;
                        }
                        consider(node, context, concrete, batch);
                    }
                };
                if (rule.twoWay) {
                    for (gc_node_ref_t node : index_->roots.order) {
                        if (draft_.header(node)->kind == GCNodeKind::Oper) {
                            atNode(node);
                        }
                    }
                } else {
                    for (const camel::core::OperId oper : operatorRootsOf(rule)) {
                        const auto bucket = index_->roots.byOper.find(oper);
                        if (bucket == index_->roots.byOper.end()) {
                            continue;
                        }
                        for (gc_node_ref_t node : bucket->second) {
                            atNode(node);
                        }
                    }
                }
                continue;
            }
            if (rule.lhs.kind != Pattern::Kind::Op) {
                continue;
            }
            const auto bucket = index_->roots.byOper.find(rule.lhs.oper);
            if (bucket == index_->roots.byOper.end()) {
                continue;
            }
            for (gc_node_ref_t node : bucket->second) {
                if (!draft_.alive(node)) {
                    continue;
                }
                if (!takesPart(node)) {
                    continue;
                }
                const camel::core::sem::PermissionMask context = contextOf(node);
                if ((rule.needs & ~context) != 0) {
                    continue;
                }
                consider(node, context, rule, {});
            }
        }
        stats.matches += found.size();
        const auto applyBegan = std::chrono::steady_clock::now();
        stats.findSeconds += std::chrono::duration<double>(applyBegan - findBegan).count();
        // 一回合 = 一段: what a round applies lands together or not at all. The mark is taken before
        // the first application, and the segment is closed when the round lands (`endUndo`) or takes
        // itself back (`abandonRound`). `found` is the round's only temporary area, so a round the
        // budget cuts has nothing on disk to leave half done.
        const ApplicationMark roundMark = beginApplication();
        const JournalSegment closing(draft_);
        size_t roundWritings     = 0;
        size_t roundUnions       = 0;
        size_t appliedThisRound  = 0;
        bool progress            = false;
        bool stopped             = false;
        for (const Found &match : found) {
            const Rule &rule = *match.rule;
            // The budget is read against what the round has added on top of what the earlier rounds
            // added: a cut is a stop, not an error, and it belongs to the whole run.
            if (stats.newWritings + roundWritings >= budget.newWritings ||
                stats.unions + roundUnions >= budget.unions) {
                stopped = true;
                break;
            }
            const auto *h = draft_.header(match.root);
            DraftNodeInit base;
            base.dataType              = h->dataType;
            base.permissions           = h->permissions;
            base.region                = draft_.nodeRegion(match.root);
            base.origin                = draft_.nodeOrigin(match.root);
            base.attrs                 = draft_.nodeAttrs(match.root);
            const size_t before        = draft_.nodeSlotCount();
            const ApplicationMark mark = markApplication();
            gc_node_ref_t made         = kInvalidNodeRef;
            if (rule.action) {
                // An action rule's application in a saturation (graph-editing README 16.2): the
                // block runs in the temporary area in saturate mode; its value is merged into the
                // class of the matched root as a new writing. An operation or fault the mode
                // refuses fails the block on the spot, the application is taken back whole, and
                // the drop is counted with its reason.
                RuleActionOutcome outcome;
                const camel::core::type::Type *const rootType = h->dataType;
                const uint64_t mutationsBefore                = draft_.mutations();
                draft_.beginAction(GraphDraft::ActionMode::Saturate, match.root);
                try {
                    outcome = rule.action(Match{*this, match.root, match.vars, match.remainder});
                } catch (...) {
                    draft_.endAction();
                    throw;
                }
                draft_.endAction();
                if (!outcome.ok) {
                    abandonApplication(mark);
                    noteActionDrop(stats.actionRules, rule.name, outcome.reason);
                    continue;
                }
                made = outcome.value;
                if (made == kInvalidNodeRef || !draft_.alive(made)) {
                    abandonApplication(mark);
                    noteActionDrop(
                        stats.actionRules,
                        rule.name,
                        "its block answered no node the draft has");
                    continue;
                }
                // An application that answers the matched value itself and changes nothing adds
                // no writing: it is dropped, not counted, and the saturation does not loop on it.
                if (made == match.root && draft_.mutations() == mutationsBefore) {
                    abandonApplication(mark);
                    noteActionDrop(
                        stats.actionRules,
                        rule.name,
                        "its block answered the matched value itself and changed nothing");
                    continue;
                }
                if (!actionTypeMatches(rootType, draft_.header(made)->dataType)) {
                    abandonApplication(mark);
                    noteActionDrop(
                        stats.actionRules,
                        rule.name,
                        actionTypeMismatchReason(rootType, draft_.header(made)->dataType));
                    continue;
                }
                // A value the block made is the root's new writing and shares its control region;
                // without this the region check below would refuse a fold inside an arm. A bound
                // node the block returned keeps its own place and is checked as before.
                if (made != match.root && made >= before) {
                    draft_.setNodeRegion(made, base.region);
                }
            } else {
                try {
                    made = build(
                        rule.rhs,
                        Match{*this, match.root, match.vars, match.remainder},
                        base);
                } catch (const RuleSkipped &) {
                    // One application is all or nothing: the writings it made before the fault go
                    // back, so the round counts what this saturation added and not what it started
                    // and abandoned (16.1, 16.4: `作废就把临时区的指针退回去`).
                    abandonApplication(mark);
                    continue;
                }
            }
            // The writings of one value share a control region: extraction may put any writing of a
            // class in the place of any other, and a node of an arm cannot stand for a value read
            // outside the arm. A right side that is a node of another control region -- a bound
            // variable from an enclosing region, as `x + 1 => x` with `x` outside the arm of `&&`
            // -- is therefore no writing of this value, and the equivalence is not recorded. A
            // region that only annotates where a node came from (Inline, Block) is looked through,
            // so it does not separate values (core.controlRegions, design principles 8.5). The
            // one-way rewrite still makes the replacement: reading an enclosing value inside an
            // arm is a plain edge.
            if (made != match.root &&
                controlRegionOf(draft_, made) != controlRegionOf(draft_, match.root)) {
                abandonApplication(mark);
                if (rule.action) {
                    noteActionDrop(
                        stats.actionRules,
                        rule.name,
                        "its block's value is in another control region than the matched root");
                }
                continue;
            }
            roundWritings += draft_.nodeSlotCount() - before;
            if (draft_.nodeSlotCount() != before) {
                progress = true;
            }
            if (made != match.root && !store_.same(contextOf(match.root), made, match.root)) {
                if (assertEqualDeferred(match.root, made, rule.needs, rule.id)) {
                    ++roundUnions;
                    progress = true;
                }
            }
            ++appliedThisRound;
            if (rule.action) {
                noteActionApplied(stats.actionRules, rule.name);
            }
        }
        if (stopped) {
            // The round did not finish, so none of it lands. What it applied before the cut is
            // reported and taken back: a state with half of a round in it is a state neither the
            // budget nor the fixpoint explains, and the caller could not tell where the budget ran
            // out from it, because the half that stayed is all it would see.
            abandonRound(roundMark);
            stats.appliedThisRound = appliedThisRound;
            stats.stoppedMidRound  = true;
            // The cut round was started, so it is one of the rounds the run reports, and the time it
            // spent is the run's time.
            ++stats.rounds;
            stats.applySeconds +=
                std::chrono::duration<double>(std::chrono::steady_clock::now() - applyBegan).count();
            return stats;
        }
        stats.newWritings      += roundWritings;
        stats.unions           += roundUnions;
        stats.appliedThisRound  = appliedThisRound;
        // The nodes this round made were in no bucket while the round found its matches. They join
        // the table now, at the end of the order and of their own operator's list, where rebuilding
        // would have put them.
        appendRootCandidates(slots);
        rebuild();
        stats.applySeconds +=
            std::chrono::duration<double>(std::chrono::steady_clock::now() - applyBegan).count();
        if (!progress) {
            stats.saturated = true;
            ++stats.rounds;
            break;
        }
    }
    return stats;
}

} // namespace camel::runtime
