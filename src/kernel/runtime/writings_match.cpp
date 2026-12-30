// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The matcher: patterns, the left side against a node, and the node a right side builds.

#include "camel/runtime/graph_flags.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/writings.h"
#include "writings_internal.h"

#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/graph_txn.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace camel::runtime {

using namespace detail;

namespace {

/// Whether a value of this type is one a rule's right side can read as a compile-time constant.
/// This is the shape the build-time reader accepts: scalar and string leaves, tuples of those,
/// and arrays of known rank whose element is itself such a value. An array of tuples or structs is
/// a run-time value, not a compile-time constant a rule can read.
bool readableByRuleConstant(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    using camel::core::type::TypeCode;
    switch (type->code()) {
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Float16:
    case TypeCode::BFloat16:
    case TypeCode::Bool:
    case TypeCode::String:
        return true;
    case TypeCode::Array: {
        const auto *array = static_cast<const camel::core::type::ArrayType *>(type);
        const camel::core::type::Type *element = array->elemType();
        if (element == nullptr || array->rank() == 0) {
            return false;
        }
        const TypeCode elementCode = element->code();
        if (elementCode == TypeCode::Tuple || elementCode == TypeCode::Struct) {
            return false;
        }
        if (elementCode == TypeCode::Array) {
            const auto *nested = static_cast<const camel::core::type::ArrayType *>(element);
            if (nested->anyRank()) {
                return false;
            }
        }
        return readableByRuleConstant(element);
    }
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (!readableByRuleConstant(tuple->typeAt(i))) {
                return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

/// A direct `static` call on a rule's right side is expanded at application time from the matched
/// values; each argument it reads from a rule parameter must be a compile-time constant then. A
/// right side that reads a value it cannot read as one abandons the application, naming the value.
void checkMatchedStaticArguments(const Pattern &arg, const Match &match) {
    if (arg.kind == Pattern::Kind::Var) {
        if (arg.var >= match.vars.size()) {
            return;
        }
        const std::string name = arg.var < match.paramNames.size()
                                     ? match.paramNames[arg.var]
                                     : std::format("parameter {}", arg.var);
        const auto constant    = match.constant(arg.var);
        if (constant.has_value() && readableByRuleConstant(constant->second)) {
            return;
        }
        const std::string reason =
            constant.has_value()
                ? std::format(
                      "type '{}' is not a value the rule can read at application time",
                      constant->second != nullptr ? constant->second->toString()
                                                  : std::string("unknown"))
                : std::string("it has no constant writing when the rule is applied");
        throw RuleSkipped(
            std::format(
                "the matched value of '{}' cannot be read as a compile-time constant for its right "
                "side: {}",
                name,
                reason));
    }
    for (const Pattern &child : arg.args) {
        checkMatchedStaticArguments(child, match);
    }
}

} // namespace

// ---------------------------------------------------------------- rules

Pattern patVar(uint32_t var, camel::core::type::Type *type) {
    Pattern p;
    p.kind = Pattern::Kind::Var;
    p.var  = var;
    p.type = type;
    return p;
}

Pattern patConst(uint32_t var, camel::core::type::Type *type) {
    Pattern p   = patVar(var, type);
    p.constOnly = true;
    return p;
}

Pattern patLiteral(slot_t value, camel::core::type::Type *type) {
    Pattern p;
    p.kind  = Pattern::Kind::Constant;
    p.value = canonicalConstant(value, type);
    p.type  = type;
    return p;
}

Pattern patOp(camel::core::OperId oper, std::vector<Pattern> args, camel::core::type::Type *type) {
    Pattern p;
    p.kind = Pattern::Kind::Op;
    p.oper = oper;
    p.type = type;
    p.args = std::move(args);
    return p;
}

Pattern patCompute(
    camel::core::type::Type *type, std::function<slot_t(std::span<const slot_t>)> compute,
    std::vector<Pattern> args) {
    Pattern p;
    p.kind    = Pattern::Kind::Compute;
    p.type    = type;
    p.compute = std::move(compute);
    p.args    = std::move(args);
    return p;
}

Pattern patCall(std::vector<Pattern> args, camel::core::type::Type *type, bool staticCall) {
    Pattern p;
    p.kind       = Pattern::Kind::Call;
    p.type       = type;
    p.staticCall = staticCall;
    p.args       = std::move(args);
    return p;
}

Pattern patBind(
    GraphId target, const GCGraph *graph, std::vector<Pattern> captures,
    camel::core::type::Type *type) {
    Pattern p;
    p.kind       = Pattern::Kind::Bind;
    p.bindTarget = target;
    p.bindGraph  = graph;
    p.type       = type;
    p.args       = std::move(captures);
    return p;
}

std::optional<std::pair<slot_t, camel::core::type::Type *>> Match::constant(uint32_t var) const {
    return writings.constantOf(vars[var]);
}

namespace {

void tracePatternConstants(
    const Pattern &pattern, const camel::core::rtdata::Object::RefRelocator &relocate) {
    if (pattern.kind == Pattern::Kind::Constant && pattern.type && pattern.type->isGCTraced() &&
        pattern.value != NullSlot) {
        auto *ref = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(pattern.value);
        if (ref) {
            ref = relocate(
                ref,
                pattern.type,
                camel::core::rtdata::RefTraceInfo{
                    .owner     = nullptr,
                    .ownerType = nullptr,
                    .slotType  = pattern.type,
                    .ownerKind = "RulePattern",
                    .slotName  = {},
                    .slotIndex = 0,
                });
            pattern.value = camel::core::rtdata::toSlot(ref);
        }
    }
    for (const Pattern &arg : pattern.args) {
        tracePatternConstants(arg, relocate);
    }
    for (const Pattern &statement : pattern.statements) {
        tracePatternConstants(statement, relocate);
    }
}

} // namespace

void traceRuleConstants(
    std::span<const Rule> rules, const camel::core::rtdata::Object::RefRelocator &relocate) {
    for (const Rule &rule : rules) {
        tracePatternConstants(rule.lhs, relocate);
        tracePatternConstants(rule.rhs, relocate);
    }
}

std::optional<std::pair<slot_t, camel::core::type::Type *>>
DraftWritings::constantOf(gc_node_ref_t node) {
    const camel::core::sem::PermissionMask context = contextOf(node);
    const auto members                             = store_.members(context, node);
    // A pattern reads the value in the static slot, not where that value lives or whether the node
    // takes part in a writing class: a GC-traced constant is a constant like a scalar one, though
    // its writing class is not a store class. A slot a write may land in is not a rule's constant:
    // the value a replacement would share is the one a run writes.
    const auto look = [&](gc_node_ref_t candidate)
        -> std::optional<std::pair<slot_t, camel::core::type::Type *>> {
        const auto *h = draft_.header(candidate);
        if (h == nullptr || !draft_.alive(candidate) || h->kind != GCNodeKind::Data ||
            h->dataIndex >= 0) {
            return std::nullopt;
        }
        const auto index = static_cast<size_t>(-h->dataIndex);
        if (index >= draft_.staticSlots().size() || writtenInPlace(candidate)) {
            return std::nullopt;
        }
        camel::core::type::Type *slotType = draft_.staticSlotTypes()[index];
        camel::core::type::Type *ty       = slotType != nullptr ? slotType : h->dataType;
        return std::pair{canonicalConstant(draft_.staticSlots()[index], ty), ty};
    };
    if (members.empty()) {
        return look(node);
    }
    for (gc_node_ref_t member : members) {
        if (auto found = look(member)) {
            return found;
        }
    }
    return std::nullopt;
}

gc_node_ref_t DraftWritings::constantNode(
    slot_t value, camel::core::type::Type *type, camel::core::sem::PermissionMask perms,
    uint32_t region) {
    const slot_t stored = canonicalConstant(value, type);
    NodeKey key;
    key.kind    = static_cast<uint8_t>(GCNodeKind::Data);
    key.perms   = perms;
    key.region  = controlRegionOfRegion(draft_, region);
    key.typeId  = canonicalTypeIdOf(type);
    key.payload = constantPayload(stored, type);
    auto &ix    = *index_;
    if (auto found = ix.byKey.find(key); found != ix.byKey.end()) {
        return found->second;
    }
    GraphDraft::WritingScope scope(draft_);
    const gc_node_ref_t node = draft_.materializeStaticValue(stored, type);
    if (perms != 0) {
        draft_.setNodePermissions(node, perms);
    }
    if (region != 0) {
        draft_.setNodeRegion(node, region);
    }
    index(node);
    return node;
}

/// Whether a pattern term of `patternType` may match a node of `nodeType`: the type the pattern
/// was written for must accept the node's (a `f32[..]` pattern reads a `f32[3]`,
/// a pattern for `f32[..]` never reads a `int[..]`). The scalar operators have one id per
/// element type, so their id already says this; the tensor operators share one id for every
/// element type, and without the check a tensor law would rewrite another dtype's arithmetic
/// with an f32 rounding argument (rewrite design 2.2).
namespace detail {
bool acceptsType(
    const camel::core::type::Type *patternType, const camel::core::type::Type *nodeType) {
    return patternType == nullptr || nodeType == nullptr ||
           patternType->assignableFrom(const_cast<camel::core::type::Type *>(nodeType));
}
} // namespace

bool DraftWritings::matchFrom(
    camel::core::sem::PermissionMask context, std::vector<Item> &work, size_t at,
    std::vector<gc_node_ref_t> &bind, std::vector<uint8_t> &bound,
    std::vector<gc_node_ref_t> *waits, std::vector<gc_node_ref_t> *termOut, bool commuted,
    const std::function<bool()> &emit, MatchRemainder *remainder) {
    if (at == work.size()) {
        return emit();
    }
    const Item item  = work[at];
    const Pattern &p = *item.pattern;
    switch (p.kind) {
    case Pattern::Kind::Var:
        if (p.constOnly && !constantOf(item.node).has_value()) {
            return false;
        }
        if (const auto *header = draft_.header(item.node);
            header == nullptr || !acceptsType(p.type, header->dataType)) {
            return false;
        }
        if (bound[p.var]) {
            bool same = store_.same(context, bind[p.var], item.node);
            if (!same && p.constOnly) {
                // A repeated `const c` is a repeated constant value, not a repeated node: source
                // `x * 3.0 + x * 3.0` has two DATA nodes of the same value.
                const auto a = constantOf(bind[p.var]);
                const auto b = constantOf(item.node);
                same = a && b && sameConstantValue(a->first, a->second, b->first, b->second);
            }
            return same &&
                   matchFrom(context, work, at + 1, bind, bound, waits, termOut, commuted, emit);
        }
        bound[p.var] = 1;
        bind[p.var]  = item.node;
        {
            const bool matched =
                matchFrom(context, work, at + 1, bind, bound, waits, termOut, commuted, emit);
            bound[p.var] = 0;
            return matched;
        }
    case Pattern::Kind::Constant: {
        const auto found = constantOf(item.node);
        if (!found || !sameConstantValue(found->first, found->second, p.value, p.type)) {
            return false;
        }
        return matchFrom(context, work, at + 1, bind, bound, waits, termOut, commuted, emit);
    }
    case Pattern::Kind::Op: {
        // The root of a rule is the node itself; below it, any writing of the value read.
        std::vector<gc_node_ref_t> candidates;
        if (at == 0) {
            candidates.push_back(item.node);
        } else {
            const auto members = store_.members(context, item.node);
            candidates.assign(members.begin(), members.end());
            if (candidates.empty()) {
                candidates.push_back(item.node);
            }
        }
        // One pairing of the pattern's operands with a candidate's data inputs. `swapped` reads
        // the two inputs in the other order; it is legal only for a binary term whose operator's
        // declared semantics say the exchange gives the same value for this element type.
        const auto matchCandidate = [&](gc_node_ref_t candidate, bool swapped) -> bool {
            const auto *h = draft_.header(candidate);
            if (h == nullptr || !draft_.alive(candidate) || h->kind != GCNodeKind::Oper ||
                (!matchEffects_ && h->permissions != matchPerms_) ||
                !acceptsType(p.type, h->dataType) || (!matchEffects_ && !takesPart(candidate)) ||
                reinterpret_cast<const GCOperBody *>(draft_.payloadOf(candidate).data())->oper !=
                    p.oper) {
                return false;
            }
            const KernelArguments arguments = kernelArgumentsOf(draft_, candidate);
            const auto &inputs              = arguments.norm;
            if (inputs.size() != p.args.size() || !arguments.with.empty()) {
                return false;
            }
            if (swapped && (inputs.size() != 2 || !declaredCommutative(p.oper, h->dataType))) {
                return false;
            }
            // What this term waits for: the rewrite carries it onto the writing that replaces the
            // root, so the law does not move the computation across an edge that orders it -- a
            // control edge, or the sync edge of the `sync` block's chain it is written in.
            const size_t savedWaits = waits != nullptr ? waits->size() : 0;
            if (waits != nullptr) {
                for (gc_node_ref_t wait : draft_.waitInputsOf(candidate)) {
                    if (std::find(waits->begin(), waits->end(), wait) == waits->end()) {
                        waits->push_back(wait);
                    }
                }
            }
            // The terms of the left side, root first: a rewrite replaces the whole left side and
            // not only its root, and the place each term held in a `sync` block's chain is the
            // left side's to close over (`closeChainOver`), which the caller does.
            const size_t savedTerms = termOut != nullptr ? termOut->size() : 0;
            if (termOut != nullptr &&
                std::find(termOut->begin(), termOut->end(), candidate) == termOut->end()) {
                termOut->push_back(candidate);
            }
            const size_t saved = work.size();
            for (size_t i = 0; i < inputs.size(); ++i) {
                const size_t input = swapped ? (i == 0 ? 1 : 0) : i;
                work.push_back({&p.args[i], inputs[input]});
            }
            const bool matched =
                matchFrom(context, work, at + 1, bind, bound, waits, termOut, commuted, emit);
            work.resize(saved);
            if (waits != nullptr) {
                waits->resize(savedWaits);
            }
            if (termOut != nullptr && !matched) {
                termOut->resize(savedTerms);
            }
            return matched;
        };
        bool accepted = false;
        for (gc_node_ref_t candidate : candidates) {
            accepted = matchCandidate(candidate, false) || accepted;
        }
        if (!accepted && commuted) {
            // Nothing matched in the order the law wrote. A law is about values, not about the
            // order the program wrote them in: if the operator's semantics say exchanging its
            // operands gives the same value, the other order denotes the same left side, so the
            // right side (built below from the law's own text) is the same value too. The
            // natural order was tried first, so a law that writes the operands in a particular
            // order keeps that order whenever the program matches it, and the replacement keeps
            // the written shape. Operators that do not declare commutativity are never commuted,
            // and a two-way rule's reverse already reads the other order (`commuted` false).
            for (gc_node_ref_t candidate : candidates) {
                accepted = matchCandidate(candidate, true) || accepted;
            }
        }
        if (!accepted && commuted && remainder != nullptr && at == 0 && p.args.size() >= 2) {
            // A chain of an operator whose own declaration says exchanging its operands and
            // regrouping its chain give the same value is read as the multiset of its terms
            // (rewrite design 6): `a + b + c` is not expanded into every bracketing and order, so a
            // pattern that names fewer terms than the program wrote -- `x + 0` -- finds its `0` in
            // the multiset and leaves the rest to the one variable the left side leaves for it.
            // Reached only when the written order and the exchanged order both missed, and only
            // for a one-way law, as the exchange is.
            const auto matchMultiset = [&](gc_node_ref_t candidate) -> bool {
                const auto *h = draft_.header(candidate);
                if (h == nullptr || !draft_.alive(candidate) || h->kind != GCNodeKind::Oper ||
                    h->permissions != matchPerms_ || !acceptsType(p.type, h->dataType) ||
                    !takesPart(candidate) || !draft_.withInputsOf(candidate).empty() ||
                    reinterpret_cast<const GCOperBody *>(draft_.payloadOf(candidate).data())
                            ->oper != p.oper ||
                    !declaredAssociative(p.oper, h->dataType)) {
                    return false;
                }
                // The terms: what takes part in the chain is a term of it, the rest is a leaf. The
                // intermediate nodes are collected too, because they are the only values the
                // multiset view must not build (design 6 reads a chain that is already there).
                std::vector<gc_node_ref_t> terms;
                const std::function<void(gc_node_ref_t)> collect = [&](gc_node_ref_t in) {
                    const auto *ih = draft_.header(in);
                    const bool inChain =
                        ih != nullptr && draft_.alive(in) && ih->kind == GCNodeKind::Oper &&
                        ih->permissions == matchPerms_ && takesPart(in) &&
                        draft_.withInputsOf(in).empty() && !draft_.hasWaits(in) &&
                        draft_.normInputsOf(in).size() == 2 &&
                        reinterpret_cast<const GCOperBody *>(draft_.payloadOf(in).data())->oper ==
                            p.oper;
                    if (!inChain) {
                        terms.push_back(in);
                        return;
                    }
                    for (gc_node_ref_t next : draft_.normInputsOf(in)) {
                        collect(next);
                    }
                };
                for (gc_node_ref_t in : draft_.normInputsOf(candidate)) {
                    collect(in);
                }
                std::sort(terms.begin(), terms.end());
                // The pattern's own terms: its chain flattens the same way.
                std::vector<const Pattern *> pterms;
                const std::function<void(const Pattern &)> flatten = [&](const Pattern &q) {
                    if (q.kind == Pattern::Kind::Op && q.oper == p.oper) {
                        for (const Pattern &arg : q.args) {
                            flatten(arg);
                        }
                        return;
                    }
                    pterms.push_back(&q);
                };
                for (const Pattern &arg : p.args) {
                    flatten(arg);
                }
                if (pterms.size() > terms.size()) {
                    return false;
                }
                // Which variable may take the terms no pattern term names: one that stands for a
                // single value of the left side and is read exactly once, so a repeated variable
                // (`x + x`) never swallows the rest and nothing is dropped by accident.
                size_t restIndex = pterms.size();
                if (pterms.size() < terms.size()) {
                    std::vector<uint32_t> seen;
                    const std::function<void(const Pattern &)> count = [&](const Pattern &q) {
                        if (q.kind == Pattern::Kind::Var) {
                            seen.push_back(q.var);
                            return;
                        }
                        for (const Pattern &arg : q.args) {
                            count(arg);
                        }
                    };
                    count(p);
                    size_t candidates_ = 0;
                    for (size_t i = 0; i < pterms.size(); ++i) {
                        const Pattern &q = *pterms[i];
                        if (q.kind != Pattern::Kind::Var || q.constOnly) {
                            continue;
                        }
                        if (std::count(seen.begin(), seen.end(), q.var) != 1) {
                            continue;
                        }
                        restIndex = i;
                        ++candidates_;
                    }
                    if (candidates_ != 1) {
                        return false;
                    }
                }
                // The terms the pattern's own terms take, and the ones the rest variable takes:
                // every term of the chain goes to exactly one of them, or the left side would
                // mean a value the program does not have. Which term each pattern term takes is a
                // search, not a walk over every permutation: a chain of two hundred calls must not
                // be permuted to find out that not one of them is the zero a law asks for (the
                // timeout of was this explosion through saturation). So a pattern term that
                // can read no term of the chain ends the search at once, the pattern terms that
                // could read the fewest terms are placed first, and terms that are one value are
                // interchangeable -- the second of two equal terms says nothing the first did not.
                const size_t named = restIndex == pterms.size() ? pterms.size() : pterms.size() - 1;
                std::vector<size_t> namedIndex;
                for (size_t i = 0; i < pterms.size(); ++i) {
                    if (i != restIndex) {
                        namedIndex.push_back(i);
                    }
                }
                // Whether one pattern term could read one term of the chain: the necessary
                // conditions of the cases of the matcher, checked without binding anything.
                const auto reads = [&](const Pattern &q, gc_node_ref_t term) {
                    const auto *th = draft_.header(term);
                    if (th == nullptr || !draft_.alive(term)) {
                        return false;
                    }
                    switch (q.kind) {
                    case Pattern::Kind::Var:
                        if (q.constOnly && !constantOf(term).has_value()) {
                            return false;
                        }
                        return acceptsType(q.type, th->dataType);
                    case Pattern::Kind::Constant: {
                        const auto found = constantOf(term);
                        return found &&
                               sameConstantValue(found->first, found->second, q.value, q.type);
                    }
                    case Pattern::Kind::Op: {
                        // A term stands for its whole class: any writing of it is a candidate,
                        // exactly as it is lower down the pattern.
                        const auto readsWriting = [&](gc_node_ref_t writing) {
                            const auto *wh = draft_.header(writing);
                            return wh != nullptr && draft_.alive(writing) &&
                                   wh->kind == GCNodeKind::Oper &&
                                   (matchEffects_ || wh->permissions == matchPerms_) &&
                                   acceptsType(q.type, wh->dataType) &&
                                   (matchEffects_ || takesPart(writing)) &&
                                   reinterpret_cast<const GCOperBody *>(
                                       draft_.payloadOf(writing).data())
                                           ->oper == q.oper;
                        };
                        const auto members = store_.members(context, term);
                        if (members.empty()) {
                            return readsWriting(term);
                        }
                        for (gc_node_ref_t writing : members) {
                            if (readsWriting(writing)) {
                                return true;
                            }
                        }
                        return false;
                    }
                    case Pattern::Kind::Call:
                        return false;
                    case Pattern::Kind::Compute:
                        return false;
                    case Pattern::Kind::Bind:
                        return false;
                    case Pattern::Kind::Segment:
                        return false;
                    }
                    return false;
                };
                std::vector<size_t> fits(named, 0);
                for (size_t i = 0; i < named; ++i) {
                    for (gc_node_ref_t term : terms) {
                        if (reads(*pterms[namedIndex[i]], term)) {
                            ++fits[i];
                        }
                    }
                    if (fits[i] == 0) {
                        return false;
                    }
                }
                std::vector<size_t> visit(named);
                for (size_t i = 0; i < named; ++i) {
                    visit[i] = i;
                }
                std::sort(visit.begin(), visit.end(), [&](size_t a, size_t b) {
                    return fits[a] < fits[b];
                });
                const size_t savedWaits = waits != nullptr ? waits->size() : 0;
                if (waits != nullptr) {
                    for (gc_node_ref_t wait : draft_.waitInputsOf(candidate)) {
                        if (std::find(waits->begin(), waits->end(), wait) == waits->end()) {
                            waits->push_back(wait);
                        }
                    }
                }
                std::vector<size_t> placement(named, 0);
                std::vector<uint8_t> used(terms.size(), 0);
                const size_t savedWork                  = work.size();
                const std::function<bool(size_t)> place = [&](size_t step) -> bool {
                    if (step == named) {
                        for (size_t i = 0; i < named; ++i) {
                            work.push_back({pterms[namedIndex[i]], terms[placement[i]]});
                        }
                        if (restIndex != pterms.size()) {
                            // What the rest variable stands for, set before the condition and the
                            // right side read it: the terms the pattern's own terms did not take.
                            remainder->set  = true;
                            remainder->var  = pterms[restIndex]->var;
                            remainder->oper = p.oper;
                            remainder->terms.clear();
                            for (size_t i = 0; i < terms.size(); ++i) {
                                if (!used[i]) {
                                    remainder->terms.push_back(terms[i]);
                                }
                            }
                        } else {
                            remainder->set = false;
                            remainder->terms.clear();
                        }
                        const bool matched = matchFrom(
                            context,
                            work,
                            at + 1,
                            bind,
                            bound,
                            waits,
                            termOut,
                            commuted,
                            emit,
                            remainder);
                        work.resize(savedWork);
                        if (!matched) {
                            remainder->set = false;
                            remainder->terms.clear();
                        }
                        return matched;
                    }
                    const size_t pi  = visit[step];
                    const Pattern &q = *pterms[namedIndex[pi]];
                    for (size_t j = 0; j < terms.size(); ++j) {
                        if (used[j] != 0 || !reads(q, terms[j])) {
                            continue;
                        }
                        bool equal = false;
                        for (size_t k = 0; k < j && !equal; ++k) {
                            equal = used[k] == 0 && terms[k] == terms[j];
                        }
                        if (equal) {
                            continue;
                        }
                        used[j]       = 1;
                        placement[pi] = j;
                        if (place(step + 1)) {
                            return true;
                        }
                        used[j] = 0;
                    }
                    return false;
                };
                if (!place(0)) {
                    if (waits != nullptr) {
                        waits->resize(savedWaits);
                    }
                    return false;
                }
                return true;
            };
            for (gc_node_ref_t candidate : candidates) {
                if (matchMultiset(candidate)) {
                    accepted = true;
                    break;
                }
            }
        }
        return accepted;
    }
    case Pattern::Kind::Call: {
        std::vector<gc_node_ref_t> candidates;
        if (at == 0) {
            candidates.push_back(item.node);
        } else {
            const auto members = store_.members(context, item.node);
            candidates.assign(members.begin(), members.end());
            if (candidates.empty()) {
                candidates.push_back(item.node);
            }
        }
        const auto matchCandidate = [&](gc_node_ref_t candidate) -> bool {
            const auto *h = draft_.header(candidate);
            if (h == nullptr || !draft_.alive(candidate) || !acceptsType(p.type, h->dataType) ||
                p.args.empty()) {
                return false;
            }
            gc_node_ref_t callee = kInvalidNodeRef;
            std::span<const gc_node_ref_t> inputs;
            if (h->kind == GCNodeKind::Func) {
                if (!draft_.withInputsOf(candidate).empty()) {
                    return false;
                }
                callee = candidate;
                inputs = draft_.normInputsOf(candidate);
            } else if (h->kind == GCNodeKind::Call) {
                const auto with = draft_.withInputsOf(candidate);
                if (with.size() != 1) {
                    return false;
                }
                callee = with[0];
                inputs = draft_.normInputsOf(candidate);
            } else if (h->kind == GCNodeKind::Oper) {
                if (!draft_.withInputsOf(candidate).empty()) {
                    return false;
                }
                callee = candidate;
                inputs = draft_.normInputsOf(candidate);
            } else {
                return false;
            }
            if (inputs.size() + 1 != p.args.size()) {
                return false;
            }
            const size_t savedWaits = waits != nullptr ? waits->size() : 0;
            if (waits != nullptr) {
                for (gc_node_ref_t wait : draft_.waitInputsOf(candidate)) {
                    if (std::find(waits->begin(), waits->end(), wait) == waits->end()) {
                        waits->push_back(wait);
                    }
                }
            }
            const size_t savedTerms = termOut != nullptr ? termOut->size() : 0;
            if (termOut != nullptr &&
                std::find(termOut->begin(), termOut->end(), candidate) == termOut->end()) {
                termOut->push_back(candidate);
            }
            const size_t saved = work.size();
            work.push_back({&p.args[0], callee});
            for (size_t i = 0; i < inputs.size(); ++i) {
                work.push_back({&p.args[i + 1], inputs[i]});
            }
            const bool matched =
                matchFrom(context, work, at + 1, bind, bound, waits, termOut, commuted, emit);
            work.resize(saved);
            if (waits != nullptr) {
                waits->resize(savedWaits);
            }
            if (termOut != nullptr && !matched) {
                termOut->resize(savedTerms);
            }
            return matched;
        };
        bool accepted = false;
        for (gc_node_ref_t candidate : candidates) {
            accepted = matchCandidate(candidate) || accepted;
        }
        return accepted;
    }
    case Pattern::Kind::Compute:
        return false; // right side only
    case Pattern::Kind::Bind:
        return false; // right side only: a left side does not match a closure by its body
    case Pattern::Kind::Segment:
        return false; // the driver matches a statement segment, not a value position
    }
    return false;
}

gc_node_ref_t DraftWritings::build(
    const Pattern &pattern, const Match &match, const DraftNodeInit &base,
    std::vector<gc_node_ref_t> *statementOut) {
    switch (pattern.kind) {
    case Pattern::Kind::Var:
        if (match.remainder.set && match.remainder.var == pattern.var &&
            !match.remainder.terms.empty()) {
            // The terms of the chain the left side did not name, as one value of the same operator:
            // the canonical form of the multiset, ascending, folded left to right (rewrite design
            // 6; the terms are terms of a bit-exactly associative operator, so the bracketing is
            // the program's to choose and this one only has to be deterministic).
            std::vector<gc_node_ref_t> terms = match.remainder.terms;
            std::sort(terms.begin(), terms.end());
            GCOperBody body;
            body.oper = match.remainder.oper;
            std::vector<std::byte> bytes(sizeof(GCOperBody));
            std::memcpy(bytes.data(), &body, sizeof(body));
            gc_node_ref_t chain = terms.front();
            for (size_t i = 1; i < terms.size(); ++i) {
                DraftNodeInit init          = base;
                init.kind                   = GCNodeKind::Oper;
                init.dataIndex              = 0;
                init.dataType               = writingType(pattern.type, base.dataType);
                init.payload                = bytes;
                const gc_node_ref_t pair[2] = {chain, terms[i]};
                chain                       = lookupOrAdd(init, pair);
            }
            return chain;
        }
        return match.vars[pattern.var];
    case Pattern::Kind::Constant:
        return constantNode(
            pattern.value,
            writingType(pattern.type, base.dataType),
            base.permissions,
            base.region);
    case Pattern::Kind::Bind: {
        if (!isValid(pattern.bindTarget)) {
            throw RuleSkipped("a rule right side builds a closure over no function");
        }
        const GCGraph *target =
            pattern.bindGraph != nullptr && pattern.bindGraph->id() == pattern.bindTarget
                ? pattern.bindGraph
                : nullptr;
        if (target == nullptr) {
            throw RuleSkipped(
                "a rule right side builds a closure over a graph its rule program does not hold");
        }
        if (madeGraphHook_) {
            madeGraphHook_(const_cast<GCGraph *>(target));
        }
        std::vector<gc_node_ref_t> captures;
        captures.reserve(pattern.args.size());
        for (const Pattern &capture : pattern.args) {
            captures.push_back(build(capture, match, base));
        }
        return draft_.addBindNode(
            pattern.bindTarget,
            writingType(pattern.type, base.dataType),
            captures);
    }
    case Pattern::Kind::Call: {
        if (pattern.args.empty()) {
            throw std::logic_error("A call term of a rule has no callee.");
        }
        if (pattern.staticCall && pattern.args[0].kind == Pattern::Kind::Constant) {
            for (size_t i = 1; i < pattern.args.size(); ++i) {
                checkMatchedStaticArguments(pattern.args[i], match);
            }
        }
        // A callee the rule template holds is a function value of its own function type; the
        // call's result type is not the type the value is stored with. The base type is only a
        // fallback for a callee that has no type of its own (a parameter's callee).
        DraftNodeInit calleeBase = base;
        if (pattern.args[0].type != nullptr) {
            calleeBase.dataType = pattern.args[0].type;
        }
        const gc_node_ref_t callee = build(pattern.args[0], match, calleeBase);
        std::vector<gc_node_ref_t> inputs;
        inputs.reserve(pattern.args.size() - 1);
        for (size_t i = 1; i < pattern.args.size(); ++i) {
            inputs.push_back(build(pattern.args[i], match, base));
        }
        const auto *calleeHeader = draft_.header(callee);
        gc_node_ref_t node       = kInvalidNodeRef;
        const size_t nodeBefore  = draft_.nodeSlotCount();
        if (calleeHeader != nullptr && calleeHeader->kind == GCNodeKind::Func) {
            // A right side writes the call it matched: a call written by name has no graph id in
            // the node, and the program's table answers the graph it names, as `callee(h)` does in
            // the condition of the same rule.
            const GCGraph *const target = draft_.calleeNameOf(callee) != camel::core::kEmptySym
                                              ? draft_.calleeGraphOf(callee)
                                              : nullptr;
            const GraphId targetGraph =
                target != nullptr ? target->id() : draft_.calleeIdOf(callee);
            if (targetGraph == kInvalidGraphId) {
                throw RuleSkipped("a rule right side calls a function value with no graph");
            }
            node = draft_.addFuncNode(
                targetGraph,
                pattern.type != nullptr ? pattern.type : calleeHeader->dataType,
                base.runtimeFlags,
                0);
            draft_.setNormInputs(node, inputs);
        } else if (calleeHeader != nullptr && calleeHeader->kind == GCNodeKind::Oper) {
            GCOperBody body =
                *reinterpret_cast<const GCOperBody *>(draft_.payloadOf(callee).data());
            std::vector<std::byte> bytes(sizeof(GCOperBody));
            std::memcpy(bytes.data(), &body, sizeof(body));
            DraftNodeInit init = base;
            init.kind          = GCNodeKind::Oper;
            init.dataIndex     = 0;
            init.dataType      = writingType(pattern.type, base.dataType);
            init.payload       = bytes;
            node               = lookupOrAdd(init, inputs);
        } else {
            GCCallBody body;
            std::vector<std::byte> bytes(sizeof(GCCallBody));
            std::memcpy(bytes.data(), &body, sizeof(body));
            DraftNodeInit init = base;
            init.kind          = GCNodeKind::Call;
            init.dataIndex     = 0;
            init.dataType      = writingType(pattern.type, base.dataType);
            init.payload       = bytes;
            node = lookupOrAdd(init, inputs, std::span<const gc_node_ref_t>(&callee, 1));
        }
        if (staticCallExpander_ && pattern.staticCall) {
            const auto *header = draft_.header(node);
            const bool deferred =
                greedy_ && header != nullptr &&
                (header->kind == GCNodeKind::Func || header->kind == GCNodeKind::Call);
            if (deferred) {
                // A rewrite expands the call after the application has placed it at the call
                // site. Expanding here, while the right side is still being built, would splice
                // the callee's statements into a chain the call is not in yet; the chain around
                // the call is the one the replacement takes. The flag names the call as static
                // for that later step (the same flag the front end puts on a source `static`).
                draft_.setNodeRuntimeFlags(
                    node,
                    static_cast<uint8_t>(header->runtimeFlags | kGCNodeFlagStaticCall));
                staticCalls_.push_back(node);
            } else {
                // An operator has no statements to splice: it is folded now, by the expander, in
                // every mode. A call still defers while a rewrite applies it, so its expansion
                // lands at the call site.
                const StaticExpansion expanded = staticCallExpander_(node);
                if (expanded.node == kInvalidNodeRef) {
                    throw RuleSkipped(
                        expanded.reason.empty()
                            ? "a static step could not be done when the rule was applied"
                            : expanded.reason);
                }
                // An operator static call is built as the operator node first and folded by the
                // expander; the temporary node is not part of the replacement.
                const auto *folded = draft_.header(node);
                if (node >= nodeBefore && folded != nullptr && folded->kind == GCNodeKind::Oper) {
                    auto &ix = *index_;
                    if (node < ix.keyOf.size() && ix.keyOf[node].has_value()) {
                        auto found = ix.byKey.find(*ix.keyOf[node]);
                        if (found != ix.byKey.end() && found->second == node) {
                            ix.byKey.erase(found);
                        }
                        ix.keyOf[node].reset();
                    }
                    draft_.eraseNode(node);
                }
                return expanded.node;
            }
        }
        return node;
    }
    case Pattern::Kind::Compute: {
        std::vector<slot_t> values;
        for (const Pattern &arg : pattern.args) {
            const gc_node_ref_t node = build(arg, match, base);
            const auto value         = constantOf(node);
            if (!value) {
                throw std::logic_error(
                    "A computed term of a rule reads a value that is not a constant.");
            }
            values.push_back(value->first);
        }
        return constantNode(
            pattern.compute(values),
            writingType(pattern.type, base.dataType),
            base.permissions,
            base.region);
    }
    case Pattern::Kind::Op: {
        std::vector<gc_node_ref_t> inputs;
        for (const Pattern &arg : pattern.args) {
            inputs.push_back(build(arg, match, base));
        }
        GCOperBody body;
        body.oper = pattern.oper;
        std::vector<std::byte> bytes(sizeof(GCOperBody));
        std::memcpy(bytes.data(), &body, sizeof(body));
        DraftNodeInit init = base;
        init.kind          = GCNodeKind::Oper;
        init.dataIndex     = 0;
        init.dataType      = writingType(pattern.type, base.dataType);
        init.payload       = bytes;
        return lookupOrAdd(init, inputs);
    }
    case Pattern::Kind::Segment: {
        // A statement block (principle 11.2): the statements the right side keeps are the very
        // nodes the left side matched (its anchors); a statement only the right side writes is a
        // new node, made at the block's place. The value is built last, after the statements, so a
        // right-side value that reads an anchor or a new statement reads the nodes it names.
        std::vector<gc_node_ref_t> built;
        built.reserve(pattern.statements.size());
        for (size_t i = 0; i < pattern.statements.size(); ++i) {
            const int32_t anchor = i < pattern.anchorOf.size() ? pattern.anchorOf[i] : int32_t(-1);
            if (anchor >= 0) {
                if (static_cast<size_t>(anchor) >= match.segment.size()) {
                    throw RuleSkipped("a statement anchor is not bound by the match");
                }
                built.push_back(match.segment[static_cast<size_t>(anchor)]);
            } else {
                built.push_back(build(pattern.statements[i], match, base));
            }
        }
        if (statementOut != nullptr) {
            *statementOut = std::move(built);
        }
        return build(pattern.args[0], match, base);
    }
    }
    return kInvalidNodeRef;
}

} // namespace camel::runtime
