// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator table (see operator_table.h).
 */

#include "camel/core/operator_table.h"
#include "camel/core/context/context.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_record.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/typevar.h"

#include "camel/utils/assert.h"

#include <format>
#include <mutex>
#include <stdexcept>
#include <tuple>

// OperatorGroup is declared at global scope (camel/core/operator.h). Defined here, where the table
// is, so that constructing a group does not need the table's definition to compile.
void OperatorGroup::publishResolvers() {
    opers_.clear();
    opers_.reserve(resolvers_.size());
    std::vector<std::string> uris;
    uris.reserve(resolvers_.size());
    for (size_t i = 0; i < resolvers_.size(); ++i) {
        const auto &[uri, resolver] = resolvers_[i];
        if (uri.empty() || !resolver) {
            opers_.push_back(camel::core::kNoOper);
            continue;
        }
        // The table keeps what an operator is and what implements it; the rule a call is typed
        // through belongs to the context that holds this group, and registerResolvers puts it
        // there. What this asks of the table is the operator's identity, and the agreement
        // between the rule and what the operator declares (checkResolver): what a call may write
        // is the table's business, and the rule written for it must say the same. A rule read
        // back from a record's facts was checked when the record was written (addCachedRule):
        // publishing beside the declared rules asks only for its operator's identity.
        if (i < cached_.size() && cached_[i]) {
            opers_.push_back(camel::core::OperatorTable::instance().intern(uri));
        } else {
            opers_.push_back(camel::core::OperatorTable::instance().checkResolver(uri, resolver));
        }
        uris.push_back(uri);
    }
    if (!uris.empty()) {
        camel::core::OperatorTable::instance().declareGroup(name_, uris);
    }
    registerResolvers();
}

void OperatorGroup::publishCachedResolvers() {
    opers_.clear();
    opers_.reserve(resolvers_.size());
    std::vector<std::string> uris;
    uris.reserve(resolvers_.size());
    for (const auto &[uri, resolver] : resolvers_) {
        if (uri.empty() || !resolver) {
            opers_.push_back(camel::core::kNoOper);
            continue;
        }
        // The rule was compared with the operator's statement when the declaration was written
        // (addCachedRule): the group asks only for the operator's identity here, and nothing of
        // the rule's signature.
        opers_.push_back(camel::core::OperatorTable::instance().intern(uri));
        uris.push_back(uri);
    }
    if (!uris.empty()) {
        camel::core::OperatorTable::instance().declareGroup(name_, uris);
    }
    registerResolvers();
}

void OperatorGroup::registerResolvers() {
    if (owner_ == nullptr) {
        return;
    }
    for (const auto &[uri, resolver] : resolvers_) {
        owner_->registerResolver(uri, resolver);
    }
}

namespace camel::core {

OperatorTable &OperatorTable::instance() {
    static OperatorTable table;
    return table;
}

const ConstructedOperators &constructedOperators() {
    // The one resolve. `intern` seats an entry when the URI is new, so these are ids whatever the
    // built-in group has declared so far, and they are asked of the table once for the life of the
    // process: a reader compares an id and never spells one of these URIs.
    static const ConstructedOperators ids = [] {
        OperatorTable &table = OperatorTable::instance();
        return ConstructedOperators{
            .copy               = table.intern(kCopyOperatorUri),
            .fill               = table.intern(kFillOperatorUri),
            .enter              = table.intern(kEnterOperatorUri),
            .cast               = table.intern(kCastOperatorUri),
            .fail               = table.intern(kFailOperatorUri),
            .refineExtent       = table.intern(kRefineExtentOperatorUri),
            .access             = table.intern(kAccessOperatorUri),
            .accessKey          = table.intern(kAccessKeyOperatorUri),
            .concatArr          = table.intern(kConcatArrOperatorUri),
            .graphOpen          = table.intern(kGraphOpenOperatorUri),
            .graphCommit        = table.intern(kGraphCommitOperatorUri),
            .graphOf            = table.intern(kGraphOfOperatorUri),
            .graphDraftExit     = table.intern(kGraphDraftExitUri),
            .graphDraftPorts    = table.intern(kGraphDraftPortsUri),
            .graphDraftSetExit  = table.intern(kGraphDraftSetExitUri),
            .graphDraftSetPorts = table.intern(kGraphDraftSetPortsUri),
            .graphDraftSetPort  = table.intern(kGraphDraftSetPortUri),
            .ruleMaker          = table.intern(kRuleOperatorUri),
            .ruleWhenMaker      = table.intern(kRuleWhenOperatorUri),
            .ruleGenericMaker   = table.intern(kRuleGenericOperatorUri),
            .factMaker          = table.intern(kFactOperatorUri),
        };
    }();
    return ids;
}

OperatorTable::OperatorTable() {
    // Index 0 is kNoOper: the empty URI, never declared.
    const OperId id = entries_.append([](Entry &entry) { entry.uri = kEmptySym; });
    ids_.emplace(kEmptySym, id);
    // The operators with compile-time ids come next, in the order of their ids.
    for (OperId known = 1; known < oper::kWellKnownCount; ++known) {
        const OperId interned = internLocked(kWellKnownOperatorUris[known]);
        ASSERT(interned == known, "The well-known operators must be interned first, in order.");
        (void)interned;
    }
}

OperatorTraits OperatorTable::traitsOf(const sem::OperatorSemantics &facts) {
    // The one mapping from facts to trait bits. Nothing else computes a trait: purity and the
    // state-only answer are read off the access list, and "may fault" off the fault table
    // (docs/design/operators/record.cn.md 1).
    return OperatorTraits{
        .pure        = facts.effect() == sem::Effect::Pure,
        .elementwise = facts.elementwise || (facts.binary && facts.binary->elementwise),
        .stateOnly   = facts.effect() == sem::Effect::StateOnly,
        // A declared empty table: it never faults. No table: undeclared, may fault.
        .mayFault = facts.mayFault(),
        // Calling the function values it receives (declared, or by calling elements) is what
        // makes the call depend on those functions.
        .callsGraphs       = facts.callsGraphs || facts.elementCalls.has_value(),
        .readsGraphs       = facts.readsGraphs,
        .macro             = facts.macro,
        .operandAsCompiled = facts.operandAsCompiled,
        .foldable          = facts.foldable,
        .mayNotTerminate   = facts.mayNotTerminate,
        .withAfterNorm     = facts.withAfterNorm,
        .freshResult       = facts.freshResult,
    };
}

OperId OperatorTable::internLocked(std::string_view uri) {
    const SymId symbol = internSymbol(uri);
    if (auto it = ids_.find(symbol); it != ids_.end()) {
        return it->second;
    }
    uint8_t family = 0;
    if (isCoreOperatorUri(uri)) {
        family |= kFamilyBuiltin;
    }
    if (isAssignmentUri(uri)) {
        family |= kFamilyAssignment;
    }
    // The record is seated before the entry, so an id this table answers always has one to ask: a
    // reader of a node holds the id and the record is keyed by its own (camel/ops).
    const std::uint32_t record = camel::ops::Registry::instance().intern(uri);
    const OperId id            = entries_.append([&](Entry &entry) {
        entry.uri    = symbol;
        entry.family = family;
        entry.record = record;
    });
    ids_.emplace(symbol, id);
    // A group may already have been declared for this URI before it was interned; the entry takes
    // the group it stands in, chosen as `groupOf` chooses.
    entries_[id].group.store(chosenGroupLocked(uri), std::memory_order_release);
    return id;
}

std::int32_t OperatorTable::chosenGroupLocked(std::string_view uri) const {
    // The group `groupOf` answers, by its index: a group with a symbol is the source spelling and
    // wins, and the first declared group otherwise.
    std::int32_t first = -1;
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        const auto &[name, declared] = groups_[i];
        bool holds                   = false;
        for (const std::string &member : declared) {
            if (member == uri) {
                holds = true;
                break;
            }
        }
        if (!holds) {
            continue;
        }
        if (operatorSymbolOf(name) != nullptr) {
            return static_cast<std::int32_t>(i);
        }
        if (first < 0) {
            first = static_cast<std::int32_t>(i);
        }
    }
    return first;
}

const camel::ops::Record *OperatorTable::recordOf(OperId id) const {
    const std::uint32_t record = entries_[id].record;
    return record == 0 ? nullptr : camel::ops::Registry::instance().find(record);
}

bool OperatorTable::mayBeWritten(const sem::Resource &resource) const {
    // One scan of the declarations, and the answer they give: a resource is written exactly when
    // some clause declares an access to it that writes. The judgement of "that access writes" is
    // `Record::declaresWrite`, asked here for one resource -- it is not spelled a second time.
    // Nothing about the resource's class is read: `Handle` covers a draft and a read-only handle
    // alike, so a resource nothing writes (the graph, the spelling) answers false however its
    // class is named.
    const std::uint32_t count = size();
    for (OperId id = 1; id < count; ++id) {
        const camel::ops::Record *record = recordOf(id);
        if (record != nullptr && record->declaresWrite(&resource)) {
            return true;
        }
    }
    return false;
}

OperId OperatorTable::intern(std::string_view uri) {
    if (const auto known = lookup(uri)) {
        return *known;
    }
    std::unique_lock lock(mutex_);
    return internLocked(uri);
}

std::optional<OperId> OperatorTable::lookup(std::string_view uri) const {
    // A URI that was never interned as a symbol cannot have an entry.
    const auto symbol = SymbolTable::instance().find(uri);
    if (!symbol) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    if (auto it = ids_.find(*symbol); it != ids_.end()) {
        return it->second;
    }
    return std::nullopt;
}

namespace {

/// The `uses` clause of the record `recordId` names, stated from the resource spec the table holds
/// for the operator. Every place the table states an effect calls this -- `set`, whose word `pure`
/// is the empty access list, and `declareSemantics`, which is where `declareResources` lands -- so
/// the record carries the statement from the moment it is made, at whichever of the table's
/// entrances it was made. The record is interned by `internLocked` before any declaration, so a
/// zero id is an operator the registry never saw: nothing to write there. A record that already
/// states a clause keeps it -- that statement came from the same declaration through the Camel
/// entrance, and two writers of one fact is the defect this removes.
void stateUsesInRecord(
    std::uint32_t recordId, std::string_view uri, const sem::ResourceSpec &spec) {
    if (recordId == 0) {
        return;
    }
    auto &registry = camel::ops::Registry::instance();
    // A record the registry has not materialized yet answers nothing: `find` returns null for it
    // and `declare` builds it from this statement. Skipping it because it is not there yet would
    // leave every operator declared before its module's records are made without the clause --
    // more than half the surface, measured (`camel inspect --ops`, `uses_stated`).
    if (const camel::ops::Record *record = registry.find(recordId);
        record != nullptr && record->uses.stated()) {
        return;
    }
    camel::ops::Record statement;
    statement.key        = sem::OperatorKey::of(uri);
    statement.uses.value = spec;
    statement.uses.byCpp = true;
    registry.declare(recordId, statement);
}

/// The fault fact of the record `recordId` names, stated as "no call of it fails" -- the other
/// entrance to the same record, called by `set` when the traits say `mayFault = false`.
///
/// The two absences are not one: a record whose `panic` nobody stated says **not known**, and a
/// record that states `panic = false` says **there are none**. The reader (`Record::mayFault`)
/// answers "may fail" for the first and "cannot fail" for the second, which is right -- but only if
/// a stated false is written where a declaration made one. Writing both as "no statement" would
/// read a declared certainty as ignorance, and writing both as "may fail" would read ignorance as a
/// fact.
void stateFaultsInRecord(std::uint32_t recordId, std::string_view uri) {
    if (recordId == 0) {
        return;
    }
    auto &registry = camel::ops::Registry::instance();
    if (const camel::ops::Record *record = registry.find(recordId);
        record != nullptr && record->panic.stated()) {
        return; // already stated by whoever owns the record: one writer of one fact
    }
    camel::ops::Record statement;
    statement.key         = sem::OperatorKey::of(uri);
    statement.panic.value = false;
    statement.panic.byCpp = true;
    registry.declare(recordId, statement);
}

} // namespace

void OperatorTable::set(std::string_view uri, OperatorTraits traits) {
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    // The traits are not a second declaration: they are the shorthand the record's facts are
    // written with, and a record may exist before any semantics (the effects of a built-in
    // operator are declared before its numeric semantics).
    sem::OperatorSemantics facts =
        old ? *old : sem::OperatorSemantics{.key = sem::OperatorKey::of(uri)};
    // The effect the traits state, in the record's own terms
    // (design principles 3.3; docs/design/operators/record.cn.md 1): pure is the empty access
    // list, so it is written as one and never as a word about the operator; state-only and
    // effectful are what a module says when it has not itemized its accesses. An access list
    // already declared is the truth about the operator and is not taken back by a later word.
    facts.declaredEffect = traits.stateOnly ? sem::Effect::StateOnly
                           : traits.pure    ? sem::Effect::Pure
                                            : sem::Effect::Effectful;
    if (traits.pure) {
        if (!facts.resources) {
            facts.resources = sem::ResourceSpec{};
        }
    } else if (facts.resources && facts.resources->none()) {
        // The word replaces an empty access list: the operator is state-only or effectful, and
        // what it touches is not itemized here (a later declareResources may). Keeping the empty
        // list would leave the record saying it touches nothing.
        facts.resources.reset();
    }
    facts.elementwise     = traits.elementwise;
    facts.callsGraphs     = traits.callsGraphs;
    facts.readsGraphs     = traits.readsGraphs;
    facts.macro           = traits.macro;
    facts.operandAsCompiled = traits.operandAsCompiled;
    facts.foldable        = traits.foldable;
    facts.mayNotTerminate = traits.mayNotTerminate;
    facts.withAfterNorm   = traits.withAfterNorm;
    facts.freshResult     = traits.freshResult;
    // "Never faults" is the empty fault table. Saying it may fault (the default) does not take
    // back a declared empty table; a declaration that does contradict it is refused when the
    // semantics are declared (checkSemantics).
    if (!traits.mayFault) {
        facts.faults = std::vector<sem::FaultSpec>{};
    }
    declarations_.push_back(std::make_unique<const sem::OperatorSemantics>(std::move(facts)));
    entry.facts.store(declarations_.back().get(), std::memory_order_release);
    if (entry.declared.load(std::memory_order_relaxed) != nullptr) {
        // Semantics already published: the traits belong to the same record, so publish the
        // updated one there too. No version bump: a trait is not a semantics fact.
        entry.declared.store(declarations_.back().get(), std::memory_order_release);
    }
    // The effect the word states, written into the operator record it belongs to. `pure` above made
    // it the empty access list, which is a clause; a word that says "state-only" or "effectful"
    // itemizes nothing, and the record's own reading of a clause nobody wrote is already that
    // answer (design principles 3.3: it reads and writes every resource), so nothing is invented
    // for it.
    // This is the entrance a module's `declare` uses, and most of the standard library says `pure`
    // and nothing else -- without this call those records would state no clause while the table
    // states one.
    if (declarations_.back()->resources) {
        stateUsesInRecord(entry.record, uri, *declarations_.back()->resources);
    }
    // And the fault fact, the same way: a trait that says "never faults" is a statement, so it is
    // written into the record as one. A trait that says it may fault writes nothing -- the record
    // then says "not known", and inventing a statement for it would turn an absence into a value.
    if (!traits.mayFault) {
        stateFaultsInRecord(entry.record, uri);
    }
}

void OperatorTable::declare(
    std::string_view protocol, std::initializer_list<std::pair<std::string_view, bool>> operators) {
    for (const auto &[name, pure] : operators) {
        set(std::string(protocol) + ":" + std::string(name), {.pure = pure});
    }
}

void OperatorTable::declareUnfoldable(
    std::string_view protocol, std::initializer_list<std::string_view> operators) {
    for (std::string_view name : operators) {
        set(std::string(protocol) + ":" + std::string(name), {.pure = true, .foldable = false});
    }
}

std::optional<OperatorTraits> OperatorTable::find(OperId id) const {
    const sem::OperatorSemantics *facts = record(id);
    // Effect::Undeclared is the record of an operator whose semantics were declared without
    // anybody saying what it does to the world: find says nobody declared its traits.
    if (facts == nullptr || facts->declaredEffect == sem::Effect::Undeclared) {
        return std::nullopt;
    }
    return traitsOf(*facts);
}

std::optional<OperatorTraits> OperatorTable::find(std::string_view uri) const {
    const auto id = lookup(uri);
    return id ? find(*id) : std::nullopt;
}

sem::Effect OperatorTable::effectOf(OperId id) const {
    // One statement, one reading: the access list (sem::OperatorSemantics::effect). An operator
    // nobody recorded at all is `Undeclared`; a record that states no effect is read as effectful,
    // which is what running it may do (design principles 3.3) and what `find` already reported as
    // a trait pair with neither bit set.
    const sem::OperatorSemantics *facts = record(id);
    if (facts == nullptr) {
        return sem::Effect::Undeclared;
    }
    const sem::Effect stated = facts->effect();
    if (stated == sem::Effect::Undeclared) {
        return sem::Effect::Effectful;
    }
    return stated;
}

sem::Effect OperatorTable::effectOf(std::string_view uri) const {
    const auto id = lookup(uri);
    return id ? effectOf(*id) : sem::Effect::Undeclared;
}

bool OperatorTable::withAfterNorm(std::string_view uri) const {
    const auto id                       = lookup(uri);
    const sem::OperatorSemantics *facts = id ? record(*id) : nullptr;
    return facts != nullptr && facts->withAfterNorm;
}

bool OperatorTable::mayBeRecomputed(OperId id) const {
    const sem::OperatorSemantics *facts = record(id);
    // A macro operator is not one whose call the compiler may compute ahead of time: its
    // expansion is a graph rewrite, and `std::macro` is the pass that performs it. Asking only
    // "pure && foldable" let a pipeline that named `std::opt` and not `std::macro` fold
    // `with_grad(loss)<m>` into the derived function value at compile time, so the macro operator
    // was gone before `onnx::export_model` could say its `run std::macro` refusal
    // (`modules/onnx/passes/export.cpp#refuseUnexpandedMacros`). A macro operator stays outside
    // the foldable set even when it is declared pure, which is the answer `mayBeRecomputed` gives
    // for it, for the reason the table already states on `isMacro` (a call of it is what
    // `std::macro` evaluates, operator_table.h).
    return facts != nullptr && facts->declaredEffect != sem::Effect::Undeclared &&
           facts->effect() == sem::Effect::Pure && facts->foldable && !facts->macro &&
           // A call that may not end is not one a pass may run again: moving or copying it changes
           // when the program ends, and evaluating it early could end nothing at all. The fact has
           // a field of its own (`OperatorTraits::mayNotTerminate`), so `foldable` stays what it
           // says.
           !facts->mayNotTerminate &&
           // A passive observation produces debug output, not a value a pass may compute in its
           // place: running it again would repeat the observation, and folding it would remove the
           // output. It is pure at the semantic layer, so this is the separate fact that keeps it
           // out of substitution and CSE.
           !facts->passiveObservation();
}

bool OperatorTable::mayBeRecomputed(std::string_view uri) const {
    const auto id = lookup(uri);
    return id && mayBeRecomputed(*id);
}

bool OperatorTable::isPassiveObservation(std::string_view uri) const {
    const auto id = lookup(uri);
    return id && isPassiveObservation(*id);
}

bool OperatorTable::freshResult(std::string_view uri) const {
    const auto id = lookup(uri);
    return id && freshResult(*id);
}

bool OperatorTable::valueIdentity(OperId id) const {
    const sem::OperatorSemantics *facts = record(id);
    if (facts == nullptr || !facts->resources) {
        return false;
    }
    const sem::ResourceSpec &spec = *facts->resources;
    return facts->effect() == sem::Effect::Pure && spec.none() &&
           spec.result.kind == sem::ResultAlias::Kind::Same && spec.result.operand == 0;
}

bool OperatorTable::writesForTheRegion(OperId id) const {
    const sem::OperatorSemantics *facts = record(id);
    // An operator nobody declared reads and writes the global resource (design principles 3.3),
    // which is the same reading `accessList` publishes.
    return facts == nullptr || facts->writesForTheRegion();
}

bool OperatorTable::writesForTheRegion(std::string_view uri) const {
    const auto id = lookup(uri);
    return !id || writesForTheRegion(*id);
}

bool OperatorTable::arrivesLater(std::string_view uri) const {
    const auto id = lookup(uri);
    return id && arrivesLater(*id);
}

namespace {

/// The resource declaration against the `var` parameters of the signature (design principles
/// 3.3); an empty string when they agree or the signature does not say.
std::string checkVarAgainstResources(
    std::string_view uri, const sem::ResourceSpec &resources,
    const type::FuncTypeResolver *resolver) {
    if (resolver == nullptr) {
        return {};
    }
    std::vector<bool> with, norm;
    if (!resolver->varParameters(with, norm)) {
        return {};
    }
    if (auto problem = sem::checkVarParameters(resources, with, norm)) {
        return std::format(
            "The resources declared for the operator '{}' disagree with its signature {}: {}.",
            uri,
            resolver->signature(),
            *problem);
    }
    return {};
}

} // namespace

bool OperatorTable::writesOperand(OperId id, bool isWith, size_t index) const {
    if (const sem::OperatorSemantics *facts = record(id); facts && facts->resources) {
        return sem::writesOperand(*facts->resources, isWith, index);
    }
    const auto traits = find(id);
    if (!traits) {
        return true;
    }
    // Not pure and undeclared: it may write every operand, except that the operands of one that
    // runs or reads the graphs of function values (a higher-order operator, a macro operator, an
    // exporter) are those functions, which are no resource; what a callee does is the callee's.
    return !traits->pure && !traits->callsGraphs && !traits->readsGraphs;
}

bool OperatorTable::touchesClass(OperId id, sem::ResourceClass cls, bool writesOnly) const {
    const sem::OperatorSemantics *declared = semantics(id);
    return declared && declared->resources &&
           sem::touchesClass(*declared->resources, cls, writesOnly);
}

std::vector<sem::ResourceAccess> OperatorTable::accessList(OperId id) const {
    if (const sem::OperatorSemantics *facts = record(id); facts != nullptr) {
        return facts->accessList();
    }
    // An operator nobody registered: nothing is declared about it, so the conservative reading
    // of design principles 3.3 -- it reads and writes the global resource, `[*, var *]` -- is the
    // whole answer.
    return {sem::globalAccess(sem::AccessMode::ReadModifyWrite)};
}

OperId OperatorTable::checkResolver(std::string_view uri, const type::resolver_ptr_t &resolver) {
    std::unique_lock lock(mutex_);
    const OperId id = internLocked(uri);
    Entry &entry    = entries_[id];
    if (const sem::OperatorSemantics *declared = entry.declared.load(std::memory_order_relaxed);
        declared != nullptr && declared->resources) {
        const std::string problem =
            checkVarAgainstResources(uri, *declared->resources, resolver.get());
        if (!problem.empty()) {
            throw std::invalid_argument(problem);
        }
    }
    // The rule is remembered without being kept alive, so that the same agreement is checked when
    // the resources are declared after it: a semantics declared for an operator whose rule came
    // first is still held to the signature that answers for it, for as long as the context that
    // owns the rule does. Nothing of the rule is read until then.
    entry.rule = resolver;
    return id;
}

void OperatorTable::declareGroup(std::string_view group, const std::vector<std::string> &uris) {
    std::unique_lock lock(mutex_);
    std::size_t index = groups_.size();
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (groups_[i].first != group) {
            continue;
        }
        auto &declared = groups_[i].second;
        for (const std::string &uri : uris) {
            if (std::ranges::find(declared, uri) == declared.end()) {
                declared.push_back(uri);
            }
        }
        index = i;
        break;
    }
    if (index == groups_.size()) {
        groups_.emplace_back(std::string(group), uris);
    }
    // The entry keeps the group it stands in, so a reader comparing two operators by family reads
    // two numbers instead of taking the lock and scanning the groups: `groupOf` prefers a group
    // with a symbol, so a group declared after another may take an operator from it.
    for (const std::string &uri : uris) {
        const auto symbol = SymbolTable::instance().find(uri);
        if (!symbol) {
            continue;
        }
        const auto entry = ids_.find(*symbol);
        if (entry == ids_.end()) {
            continue;
        }
        entries_[entry->second].group.store(chosenGroupLocked(uri), std::memory_order_release);
    }
}

std::vector<std::string> OperatorTable::groups() const {
    std::shared_lock lock(mutex_);
    std::vector<std::string> names;
    names.reserve(groups_.size());
    for (const auto &[name, uris] : groups_) {
        names.push_back(name);
    }
    return names;
}

void OperatorTable::declareCallForm(std::string_view uri, const CallForm &form) {
    std::unique_lock lock(mutex_);
    // The name this declaration gave the operator, kept beside the merged shape: a second
    // declaration of the same operator under another name does not replace the first one's name in
    // `callForms_` (a printer writes one), but both names do name that operator, and a reader
    // holding a name asks this list (`uriOfCallForm`). Appended once per name, count and operator.
    const bool named =
        std::any_of(nameForms_.begin(), nameForms_.end(), [&](const NameForm &known) {
            return known.name == form.name && known.minArgs == form.minArgs && known.uri == uri;
        });
    if (!named) {
        nameForms_.push_back(NameForm{std::string(form.name), form.minArgs, std::string(uri)});
    }
    for (auto &[declared, existing] : callForms_) {
        if (declared != uri) {
            continue;
        }
        // The name of the first declaration stands. One operator may be declared under two
        // spellings (`std:op/itol` is both `int` and `i64`); a reader of the graph has one text to
        // write and either is the operator, and the first declaration is the one the language
        // documents it under.
        existing.minArgs   = std::min(existing.minArgs, form.minArgs);
        existing.withCount = std::min(existing.withCount, form.withCount);
        // A module that states the shape itself keeps saying so, whichever declaration came first.
        existing.declaredByModule = existing.declaredByModule || form.declaredByModule;
        existing.exported         = existing.exported || form.exported;
        return;
    }
    callForms_.emplace_back(std::string(uri), form);
}

void OperatorTable::declareNameForm(
    std::string_view uri, std::string_view name, size_t operandCount) {
    std::unique_lock lock(mutex_);
    const bool named =
        std::any_of(nameForms_.begin(), nameForms_.end(), [&](const NameForm &known) {
            return known.name == name && known.minArgs == operandCount && known.uri == uri;
        });
    if (!named) {
        nameForms_.push_back(NameForm{std::string(name), operandCount, std::string(uri)});
    }
}
std::optional<std::string>
OperatorTable::uriOfCallForm(std::string_view name, size_t operandCount) const {
    std::shared_lock lock(mutex_);
    std::optional<std::string> found;
    for (const NameForm &form : nameForms_) {
        // Equal as the declaration wrote them: the same name text and the same count of ordinary
        // parameters. Not a suffix, not a prefix, not a pattern: a name is the whole text.
        if (form.name != name || form.minArgs != operandCount) {
            continue;
        }
        if (found.has_value() && *found != form.uri) {
            // Two operators answer to one call: the name is not one key, and a reader that had only
            // the name would be choosing. Answer nothing; the caller keeps its own reading.
            return std::nullopt;
        }
        found = form.uri;
    }
    return found;
}
void OperatorTable::markExported(std::string_view uri) {
    std::unique_lock lock(mutex_);
    for (auto &[declared, form] : callForms_) {
        // A declaration may cover a family of operators with one `*` (`:op/*tos`), and the export
        // names one operator of that family: the family's shape is the one a program writes.
        const size_t star = declared.find('*');
        const bool family =
            star != std::string::npos && uri.size() + 1 >= declared.size() &&
            uri.starts_with(std::string_view(declared.data(), star)) &&
            uri.ends_with(std::string_view(declared.data() + star + 1, declared.size() - star - 1));
        if (declared == uri || family) {
            form.exported = true;
            return;
        }
    }
}

std::optional<OperatorTable::CallForm> OperatorTable::callFormOf(std::string_view uri) const {
    std::shared_lock lock(mutex_);
    for (const auto &[declared, form] : callForms_) {
        if (declared == uri) {
            return form;
        }
    }
    // A declaration may cover a family of operators with one `*` (`:op/*tos`: one conversion per
    // source type). Its call shape is the family's, so a URI of the family takes it.
    for (const auto &[declared, form] : callForms_) {
        const size_t star = declared.find('*');
        if (star == std::string::npos || uri.size() + 1 < declared.size()) {
            continue;
        }
        const std::string_view prefix(declared.data(), star);
        const std::string_view suffix(declared.data() + star + 1, declared.size() - star - 1);
        if (uri.starts_with(prefix) && uri.ends_with(suffix)) {
            return form;
        }
    }
    return std::nullopt;
}

std::vector<std::string> OperatorTable::groupOperators(std::string_view group) const {
    std::shared_lock lock(mutex_);
    std::vector<std::string> uris;
    for (const auto &[name, declared] : groups_) {
        if (name == group) {
            uris.insert(uris.end(), declared.begin(), declared.end());
        }
    }
    return uris;
}

std::string OperatorTable::groupOf(std::string_view uri) const {
    std::shared_lock lock(mutex_);
    // One operator may belong to more than one group: `tensor:matmul` is registered in `__mat__`
    // (the language's `@`) and in `matmul` (the name the module exports), because the same
    // `OpDef` names it both ways. Both answers are true, and the question "which group is this
    // operator's" has two answers that matter differently: a program writes the sign of the
    // language group, and the module's own name is what an import gives it.
    //
    // The first group that holds the URI is not the right answer to "how does a program write
    // this": it depends on registration order, and a module that registers the exported name
    // first hid the language's symbol from the printer, which then refused every `@` node. A
    // group with a symbol is the source spelling, so it is preferred; the first group otherwise.
    // The same choice is kept on each entry when the group is declared (`chosenGroupLocked`).
    const std::int32_t index = chosenGroupLocked(uri);
    return index < 0 ? std::string() : groups_[static_cast<std::size_t>(index)].first;
}

std::vector<type::Type *> OperatorTable::registeredTypes(
    camel::core::context::Context &context, std::string_view group) const {
    std::vector<std::string> uris;
    {
        std::shared_lock lock(mutex_);
        for (const auto &[name, declared] : groups_) {
            if (name == group) {
                uris.insert(uris.end(), declared.begin(), declared.end());
            }
        }
    }
    std::vector<type::Type *> types;
    const auto add = [&types](type::Type *type) {
        if (type == nullptr || type == type::Type::Never()) {
            // `never` is the result of an operator that does not return (`fail`): no value has it,
            // so no rule is instantiated at it.
            return;
        }
        // A signature that still writes a type variable belongs to a *generic* resolver (a group
        // declares `map::<T, U>` as well as `map` on one type): it names no concrete type, and a
        // rule cannot be instantiated at it. The types a group registered are the concrete ones.
        if (type::containsTypeVar(type)) {
            return;
        }
        for (type::Type *known : types) {
            if (known == type || known->equals(type)) {
                return;
            }
        }
        types.push_back(type);
    };
    // The lock is taken once per overload, after the group's list has been read: a group may be
    // declared again while modules load, and an overload's resolver may be replaced then.
    // The rules are the context's (Context::resolverOf): the types a group registered are the ones
    // its own context's declarations wrote, and another context's answer would be another type.
    for (const std::string &uri : uris) {
        const type::resolver_ptr_t resolver = context.resolverOf(uri);
        type::FunctionType *const signature =
            resolver != nullptr ? resolver->fixedSignature() : nullptr;
        if (signature == nullptr) {
            continue;
        }
        for (size_t i = 0; i < signature->withTypesCount(); ++i) {
            add(signature->withTypeAt(i));
        }
        for (size_t i = 0; i < signature->normTypesCount(); ++i) {
            add(signature->normTypeAt(i));
        }
        if (signature->hasExitType()) {
            add(signature->exitType());
        }
    }
    return types;
}

std::vector<type::Type *>
OperatorTable::allRegisteredTypes(camel::core::context::Context &context) const {
    std::vector<type::Type *> types;
    for (const std::string &group : groups()) {
        for (type::Type *type : registeredTypes(context, group)) {
            bool known = false;
            for (type::Type *have : types) {
                if (have == type || have->equals(type)) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                types.push_back(type);
            }
        }
    }
    return types;
}

void OperatorTable::setInPlaceForm(std::string_view uri, std::string_view inPlaceUri) {
    std::unique_lock lock(mutex_);
    const OperId plain      = internLocked(uri);
    const OperId form       = internLocked(inPlaceUri);
    entries_[plain].inPlace = entries_[form].uri;
    entries_[form].plain    = entries_[plain].uri;
}

std::optional<std::string> OperatorTable::inPlaceForm(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const SymId form = entries_[*id].inPlace;
    if (form == kEmptySym) {
        return std::nullopt;
    }
    return std::string(symbolText(form));
}

std::optional<std::string_view> OperatorTable::plainForm(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    const SymId plain = entries_[*id].plain;
    if (plain == kEmptySym) {
        return std::nullopt;
    }
    return symbolText(plain);
}

std::string OperatorTable::writtenName(std::string_view uri) const {
    const auto written = [this](std::string_view at) -> std::optional<std::string> {
        const std::optional<CallForm> form = callFormOf(at);
        if (form.has_value() && !form->name.empty()) {
            return form->name;
        }
        return std::nullopt;
    };
    if (std::optional<std::string> name = written(uri); name.has_value()) {
        return *name;
    }
    if (const std::optional<std::string_view> plain = plainForm(uri); plain.has_value()) {
        if (std::optional<std::string> name = written(*plain); name.has_value()) {
            return *name;
        }
    }
    // Nothing a program can write: the operator's own tail is all there is to name it by. That is
    // a fallback for an operator no reading should reach, and not a rule about how names are made.
    const size_t separator = uri.find_last_of("/:");
    return std::string(uri.substr(separator == std::string_view::npos ? 0 : separator + 1));
}

void OperatorTable::declareReusesOperand(std::string_view uri, bool reuses) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].reusesOperand = reuses;
}

bool OperatorTable::reusesOperand(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return false;
    }
    std::shared_lock lock(mutex_);
    return entries_[*id].reusesOperand;
}

void OperatorTable::declareReadsTags(std::string_view uri, bool reads) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].readsTags = reads;
}

void OperatorTable::declareHandlesFaults(std::string_view uri, bool handles) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].handlesFaults = handles;
}

bool OperatorTable::handlesFaults(OperId id) const {
    if (id == camel::core::kNoOper || id >= entries_.size()) {
        return false;
    }
    std::shared_lock lock(mutex_);
    return entries_[id].handlesFaults;
}

void OperatorTable::declareSequenceUse(std::string_view uri, SequenceUse use) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].sequenceUse = use;
}

SequenceUse OperatorTable::sequenceUseOf(OperId id) const {
    if (id == camel::core::kNoOper || id >= entries_.size()) {
        return SequenceUse::None;
    }
    std::shared_lock lock(mutex_);
    return entries_[id].sequenceUse;
}

void OperatorTable::declareNoTangentInputs(std::string_view uri, bool noTangent) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].noTangentInputs = noTangent;
}

bool OperatorTable::noTangentInputs(OperId id) const {
    if (id == camel::core::kNoOper || id >= entries_.size()) {
        return false;
    }
    std::shared_lock lock(mutex_);
    return entries_[id].noTangentInputs;
}

bool OperatorTable::readsTags(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return false;
    }
    std::shared_lock lock(mutex_);
    return entries_[*id].readsTags;
}

std::vector<std::string_view> OperatorTable::tagReadingOperators() const {
    std::shared_lock lock(mutex_);
    std::vector<std::string_view> readers;
    for (uint32_t id = 1; id < entries_.size(); ++id) {
        if (entries_[id].readsTags) {
            readers.push_back(symbolText(entries_[id].uri));
        }
    }
    return readers;
}

void OperatorTable::declareAnswersOwned(std::string_view uri, bool owned) {
    // One field on the operator's entry: the fact is about the operator's operands and result,
    // not a release of its semantics, and it is read by the plan from here.
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].answersOwned = owned;
}

bool OperatorTable::answersOwned(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return false;
    }
    std::shared_lock lock(mutex_);
    return entries_[*id].answersOwned;
}

void OperatorTable::declareConversion(std::string_view uri, ConversionTypes types) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].conversion = types;
}

std::optional<ConversionTypes> OperatorTable::conversionTypesOf(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return std::nullopt;
    }
    std::shared_lock lock(mutex_);
    return entries_[*id].conversion;
}

void OperatorTable::declareShape(std::string_view uri, camel::ops::OperShape shape) {
    // The shape is a record item and not a field of the entry: unlike `conversion` it is asked of a
    // node's operator while graphs are analysed, and the record is where a fact a graph reader and
    // a back end both need lives. This entry is what joins the id a node holds to the record's own
    // id
    // (`recordOf`), so the statement goes through that join and nowhere else.
    const OperId id              = intern(uri);
    const std::uint32_t recordId = entries_[id].record;
    if (recordId == 0) {
        throw std::logic_error(
            std::format("{}: no operator record was seated for it at intern", uri));
    }
    camel::ops::Registry::instance().stateShape(recordId, shape);
}

void OperatorTable::declareSubscriptForm(std::string_view uri, camel::ops::SubscriptForm form) {
    // A record item for the reason `declareShape` is one: a reader asks it of the operator a node
    // names while it analyses a graph, and the record is where a fact that a graph reader and a
    // back end both need lives. The statement goes through the join `recordOf` reads, and nowhere
    // else.
    const OperId id              = intern(uri);
    const std::uint32_t recordId = entries_[id].record;
    if (recordId == 0) {
        throw std::logic_error(
            std::format("{}: no operator record was seated for it at intern", uri));
    }
    camel::ops::Registry::instance().stateSubscriptForm(recordId, form);
}

camel::ops::SubscriptForm OperatorTable::subscriptFormOf(OperId id) const {
    const camel::ops::Record *facts = recordOf(id);
    return facts == nullptr ? camel::ops::SubscriptForm::None : facts->subscript;
}

void OperatorTable::declareCallSpec(std::string_view uri, CallSpec spec) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].callSpec = std::make_unique<CallSpec>(std::move(spec));
}

const CallSpec *OperatorTable::callSpec(std::string_view uri) const {
    const auto id = lookup(uri);
    if (!id) {
        return nullptr;
    }
    std::shared_lock lock(mutex_);
    return entries_[*id].callSpec.get();
}

void OperatorTable::setTypeFolder(std::string_view uri, TypeFolder folder) {
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].folder = std::make_unique<TypeFolder>(std::move(folder));
}

const TypeFolder *OperatorTable::typeFolder(OperId id) const {
    std::shared_lock lock(mutex_);
    return entries_[id].folder.get();
}

const TypeFolder *OperatorTable::typeFolder(std::string_view uri) const {
    const auto id = lookup(uri);
    return id ? typeFolder(*id) : nullptr;
}

// ---- Semantics -----------------------------------------------------------------------------

namespace {

/// Why `record`, declared for `uri` with the declared traits `traits` (nullopt when the traits
/// are not declared), cannot be published; empty when it can. The checks of
/// docs/design/operators/record.cn.md 2 that apply to the parts declared so far (operator_table.h,
/// declareSemantics).
std::string checkSemantics(
    std::string_view uri, const sem::OperatorSemantics &record,
    const std::optional<OperatorTraits> &traits) {
    using sem::NumericClass;
    // 1. The key names this operator.
    if (record.key.uri() != uri) {
        return std::format("its key {} names another operator", record.key.toString());
    }
    // 2. Not contradicting the traits.
    if (traits && !traits->mayFault && record.faults && !record.faults->empty()) {
        return "it declares faults, but its traits say it never faults";
    }
    // 3. The numeric part.
    const sem::NumericSemantics &n = record.numeric;
    const bool floatCompute =
        n.compute == type::TypeCode::Float32 || n.compute == type::TypeCode::Float64;
    switch (n.cls) {
    case NumericClass::Opaque:
        if (n.sensitiveTo != sem::kAllPermissions) {
            return "an opaque operator is sensitive to every permission";
        }
        break;
    case NumericClass::Exact:
        if (n.ulpBound != 0) {
            return "an exact operator has no ulp bound";
        }
        if ((n.sensitiveTo & ~sem::kFiniteMath) != 0) {
            return std::format(
                "an exact operator has no rounding for {} to change",
                sem::permissionsText(n.sensitiveTo & ~sem::kFiniteMath));
        }
        break;
    case NumericClass::CorrectlyRounded:
        if (n.ulpBound != 0) {
            return "a correctly rounded operator has no ulp bound";
        }
        if (!floatCompute) {
            return "a correctly rounded operator names the type its steps are rounded in";
        }
        break;
    case NumericClass::Bounded:
        if (!(n.ulpBound > 0)) {
            return "a bounded operator declares a positive ulp bound";
        }
        if ((n.sensitiveTo & sem::kApproxMath) == 0) {
            return "a bounded operator is sensitive to approx_math";
        }
        if (!floatCompute) {
            return "a bounded operator names the type it computes in";
        }
        break;
    }
    // 4. The reduction laws: each consistent in itself, and at most kNoLaw of them (an
    //    instance names one by a byte).
    if (record.laws.size() >= sem::kNoLaw) {
        return "it declares more reduction laws than an instance can name";
    }
    for (const sem::ReductionLaw &law : record.laws) {
        if (auto problem = sem::checkLaw(law)) {
            return *problem;
        }
    }
    // 5. The resources: consistent in themselves, and with the traits (design 4.4, check 2): a
    //    pure operator writes no resource; any other writes, allocates or has an external effect;
    //    an external effect only where the traits allow one (not pure, not state-only). "Writes"
    //    and not "touches": a read is a dependency rather than an effect (design principles 3.3,
    //    效应就是写; 750, 读图是对只读资源的一次访问，不影响 pure), so an operator that declares
    //    where it reads and writes nothing is still pure -- which is how a query of a draft states
    //    the read that keeps it before the `commit` that writes the draft. The converse is a
    //    refinement (design 8.3): the traits of an assignment count it as external (no trait says
    //    "writes a variable"), its resources say it writes the program's own cell and nothing
    //    outside. The effect summaries stay computed from the traits.
    if (record.resources) {
        const sem::ResourceSpec &r = *record.resources;
        if (auto problem = sem::checkResources(r)) {
            return "resources: " + *problem;
        }
        if (traits) {
            // A function operand is a touch as far as this rule is concerned: the operator says
            // what it touches by naming where the accesses come from (design principles 3.3), and
            // a static reader takes that as "an effect it does not itemize". A read, on the other
            // hand, is a dependency and not a touch: `pure` promises no write (`covers` already
            // reads a pure target that way, "a pure target promises no write, not an empty set"),
            // and 750 says a read of a read-only resource does not take purity away.
            if (traits->pure && (sem::writesSomething(sem::signatureOf(r, 0)) || r.allocates ||
                                 r.externalEffect || !r.functionSlots.empty())) {
                return "resources: a pure operator writes a resource";
            }
            if (!traits->pure && r.accesses.empty() && !r.allocates && !r.externalEffect &&
                r.functionSlots.empty()) {
                return "resources: an operator that is not pure touches, allocates or affects "
                       "something (declare it pure instead)";
            }
            if (r.externalEffect && (traits->pure || traits->stateOnly)) {
                return "resources: its traits give it no external effect";
            }
        }
    }
    // 6. The definition names a function of a library module and binds each parameter to an
    //    operand. That the function's signature agrees with the operator's, that its effects
    //    are within the operator's and that no definition reaches its own operator is checked
    //    when the library is compiled (camel/runtime/definitions.h): it is code in a file.
    if (record.definition) {
        const sem::Definition &d = *record.definition;
        if (d.module.empty() || d.function.empty()) {
            return "definition: it names a library module and a function";
        }
        if (d.params.size() >= 0xFF) {
            return "definition: too many parameters";
        }
        for (const sem::DefinitionParam &param : d.params) {
            if (param.operand == 0xFF) {
                return "definition: every parameter is bound to an operand";
            }
        }
    }
    return {};
}

} // namespace

void OperatorTable::declareSemantics(std::string_view uri, sem::OperatorSemantics semantics) {
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    // The traits declared so far are the old record's: the checks compare the new semantics
    // with the facts already declared, and the derivation is the same one find() uses.
    const std::optional<OperatorTraits> traits =
        old != nullptr && old->declaredEffect != sem::Effect::Undeclared
            ? std::optional<OperatorTraits>(traitsOf(*old))
            : std::nullopt;
    std::string problem = checkSemantics(uri, semantics, traits);
    // The other half of the same agreement, whichever of the two came first: what this declaration
    // says the operands are held to has to agree with the rule that answers for the operator. The
    // rule itself is the context's; the entry keeps only which of its parameters are `var` and its
    // signature as text, which is what the check reads (checkResolver records them).
    if (problem.empty() && semantics.resources) {
        const std::string disagreement =
            checkVarAgainstResources(uri, *semantics.resources, entry.rule.lock().get());
        if (!disagreement.empty()) {
            throw std::invalid_argument(disagreement);
        }
    }
    if (problem.empty() && old != nullptr &&
        std::tie(semantics.key.major, semantics.key.minor) <
            std::tie(old->key.major, old->key.minor)) {
        problem = std::format(
            "it would replace {} by the lower version {}",
            old->key.toString(),
            semantics.key.toString());
    }
    if (!problem.empty()) {
        throw std::invalid_argument(
            std::format(
                "The semantics declared for the operator '{}' are rejected: {}.",
                uri,
                problem));
    }
    // The record is one: the semantics declared here do not erase the facts declared before
    // (an effect, an elementwise law, an access list, a fault table). They are the same record's
    // fields.
    if (old != nullptr) {
        if (semantics.declaredEffect == sem::Effect::Undeclared) {
            semantics.declaredEffect = old->declaredEffect;
        }
        if (!semantics.resources) {
            semantics.resources = old->resources;
        }
        semantics.elementwise   = semantics.elementwise || old->elementwise;
        semantics.callsGraphs   = semantics.callsGraphs || old->callsGraphs;
        semantics.readsGraphs   = semantics.readsGraphs || old->readsGraphs;
        semantics.macro         = semantics.macro || old->macro;
        semantics.operandAsCompiled = semantics.operandAsCompiled || old->operandAsCompiled;
        semantics.withAfterNorm = semantics.withAfterNorm || old->withAfterNorm;
        if (!semantics.faults && old->faults) {
            semantics.faults = old->faults;
        }
        if (semantics.range == sem::RangeTransfer::None) {
            semantics.range = old->range;
        }
        if (semantics.comparison == sem::RangeComparison::None) {
            semantics.comparison = old->comparison;
        }
        if (semantics.rangeElements == sem::RangeElements::None) {
            semantics.rangeElements = old->rangeElements;
        }
    }
    declarations_.push_back(std::make_unique<const sem::OperatorSemantics>(std::move(semantics)));
    const sem::OperatorSemantics *published = declarations_.back().get();
    // The effect this declaration states, written into the operator record it belongs to
    // (`stateUsesInRecord`): `declareResources` and `declareDefinition` arrive here, so a spec a
    // module itemizes reaches the record by the same door as the trait word `set` writes.
    if (published->resources) {
        stateUsesInRecord(entry.record, uri, *published->resources);
    }
    entry.facts.store(published, std::memory_order_release);
    entry.declared.store(published, std::memory_order_release);
    epoch_.fetch_add(1, std::memory_order_acq_rel);
}

void OperatorTable::declareResources(std::string_view uri, sem::ResourceSpec resources) {
    // A record of its own when the operator has no semantics; otherwise the same record with
    // the resources added, one minor version up (facts added, design 4.1). A record that only
    // carries traits keeps them: the resources join the same facts. Load time only: the read
    // of the old record and the declaration are not one step, as for every declaration.
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    sem::OperatorSemantics record;
    if (old != nullptr && entry.declared.load(std::memory_order_relaxed) != nullptr) {
        record = *old;
        if (record.resources != resources) {
            ++record.key.minor;
        }
    } else {
        record     = old != nullptr ? *old : sem::OperatorSemantics{};
        record.key = sem::OperatorKey::of(uri);
    }
    record.resources = std::move(resources);
    lock.unlock();
    declareSemantics(uri, std::move(record));
}

void OperatorTable::declareOutsideRegionKernel(std::string_view uri, bool outside) {
    // A fact added to the operator's record, as declareResources adds one: a record of its own
    // when the operator has none, otherwise the same record one minor version up. Only a
    // declaration that says something new moves the version, so declaring the fact twice is one
    // fact. Load time only: the read of the old record and the declaration are not one step, as
    // for every declaration.
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    sem::OperatorSemantics record;
    if (old != nullptr && entry.declared.load(std::memory_order_relaxed) != nullptr) {
        record = *old;
        if (record.outsideRegionKernel != outside) {
            ++record.key.minor;
        }
    } else {
        record     = old != nullptr ? *old : sem::OperatorSemantics{};
        record.key = sem::OperatorKey::of(uri);
    }
    record.outsideRegionKernel = outside;
    lock.unlock();
    declareSemantics(uri, std::move(record));
}

void OperatorTable::declareOutsideRegionKernel(
    std::string_view protocol, std::initializer_list<std::string_view> operators) {
    for (const std::string_view name : operators) {
        declareOutsideRegionKernel(std::string(protocol) + ":" + std::string(name));
    }
}

void OperatorTable::declareArrivesLater(std::string_view uri, bool arrives) {
    // A fact added to the operator's record, as declareResources adds one: a record of its own
    // when the operator has none, otherwise the same record one minor version up. Only a
    // declaration that says something new moves the version, so declaring the fact twice is one
    // fact. Load time only: the read of the old record and the declaration are not one step, as
    // for every declaration.
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    sem::OperatorSemantics record;
    if (old != nullptr && entry.declared.load(std::memory_order_relaxed) != nullptr) {
        record = *old;
        if (record.arrivesLater != arrives) {
            ++record.key.minor;
        }
    } else {
        record     = old != nullptr ? *old : sem::OperatorSemantics{};
        record.key = sem::OperatorKey::of(uri);
    }
    record.arrivesLater = arrives;
    lock.unlock();
    declareSemantics(uri, std::move(record));
}

void OperatorTable::declareArrivesLater(
    std::string_view protocol, std::initializer_list<std::string_view> operators) {
    for (const std::string_view name : operators) {
        declareArrivesLater(std::string(protocol) + ":" + std::string(name));
    }
}

void OperatorTable::declareArrivalHook(std::string_view uri, sem::ArrivalHook hook) {
    // The hook is a declaration like traits, not a fact in the semantics record: it rewrites
    // nothing the graph reads and no version moves. Load time only, under the same lock as every
    // other declaration; reclaim is a store so a reader never sees a partially published hook.
    std::unique_lock lock(mutex_);
    entries_[internLocked(uri)].arrivalHook.store(hook, std::memory_order_release);
}

void OperatorTable::declareArrivalHook(
    std::string_view protocol,
    std::initializer_list<std::pair<std::string_view, sem::ArrivalHook>> operators) {
    for (const auto &[name, hook] : operators) {
        declareArrivalHook(std::string(protocol) + ":" + std::string(name), hook);
    }
}

void OperatorTable::declareFaults(std::string_view uri, std::vector<sem::FaultSpec> faults) {
    // The table joins the operator's facts the way a trait does: one record, one step further, and
    // no version of its own (a fault table is what the operator can raise, not a new release of
    // it). A record nobody declared semantics for stays that way: the effect facts of an operator
    // are declared before its semantics and are not semantics by themselves. Load time only.
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    if (old != nullptr && !faults.empty() && old->declaredEffect != sem::Effect::Undeclared &&
        !traitsOf(*old).mayFault) {
        throw std::invalid_argument(
            std::format(
                "The faults declared for the operator '{}' are rejected: it is declared never to "
                "fault.",
                uri));
    }
    sem::OperatorSemantics facts =
        old != nullptr ? *old : sem::OperatorSemantics{.key = sem::OperatorKey::of(uri)};
    facts.faults = std::move(faults);
    declarations_.push_back(std::make_unique<const sem::OperatorSemantics>(std::move(facts)));
    const sem::OperatorSemantics *published = declarations_.back().get();
    entry.facts.store(published, std::memory_order_release);
    if (entry.declared.load(std::memory_order_relaxed) != nullptr) {
        entry.declared.store(published, std::memory_order_release);
    }
    epoch_.fetch_add(1, std::memory_order_acq_rel);
}

void OperatorTable::declareDefinition(std::string_view uri, sem::Definition definition) {
    // As declareResources: a record of its own, or the existing one a minor version up.
    std::unique_lock lock(mutex_);
    const OperId id                   = internLocked(uri);
    Entry &entry                      = entries_[id];
    const sem::OperatorSemantics *old = entry.facts.load(std::memory_order_relaxed);
    sem::OperatorSemantics record;
    if (old != nullptr && entry.declared.load(std::memory_order_relaxed) != nullptr) {
        record = *old;
        if (record.definition != definition) {
            ++record.key.minor;
        }
    } else {
        record     = old != nullptr ? *old : sem::OperatorSemantics{};
        record.key = sem::OperatorKey::of(uri);
    }
    record.definition = std::move(definition);
    lock.unlock();
    declareSemantics(uri, std::move(record));
}

void OperatorTable::declareResources(
    std::string_view protocol,
    std::initializer_list<std::pair<std::string_view, sem::ResourceSpec>> operators) {
    for (const auto &[name, resources] : operators) {
        declareResources(std::string(protocol) + ":" + std::string(name), resources);
    }
}

std::optional<sem::OperatorKey> OperatorTable::key(OperId id) const {
    const sem::OperatorSemantics *declared = semantics(id);
    return declared ? std::optional(declared->key) : std::nullopt;
}

std::optional<OperId> OperatorTable::bind(const sem::OperatorKey &key) const {
    const auto id = lookup(key.uri());
    if (!id) {
        return std::nullopt;
    }
    const sem::OperatorSemantics *declared = semantics(*id);
    // A result recorded against key.minor may use facts added in that minor version.
    if (declared == nullptr || declared->key.major != key.major ||
        declared->key.minor < key.minor) {
        return std::nullopt;
    }
    return id;
}

std::optional<sem::ResourceSignature> functionValueClause(const type::FunctionType *value) {
    if (value == nullptr || value->resources().mode != sem::ResourceSignature::Mode::Concrete) {
        return std::nullopt;
    }
    return value->resources();
}

size_t functionValueWithBase(sem::ResourceBinding::Kind kind, size_t index) {
    return kind == sem::ResourceBinding::Kind::With ? index + 1 : 0;
}

FunctionValueClause functionValueClauseAt(
    const type::FunctionType *value, sem::ResourceBinding::Kind kind, size_t index) {
    FunctionValueClause out;
    out.clause      = functionValueClause(value);
    out.withArgBase = functionValueWithBase(kind, index);
    out.withCount   = value != nullptr ? value->withTypesCount() : 0;
    return out;
}

} // namespace camel::core

namespace camel::ops {

// ---- The footprint's two readings --------------------------------------------------------
//
// Both are declared on the record and implemented here, beside the table they ask: which
// resources an operator's clause declares is the record's own statement, and whether one of them
// is written is the table's -- `OperatorTable::mayBeWritten`. `pure` (the promise) is not read
// here: an operator that reads a resource nothing writes keeps it.

bool Record::declaresWrite(const camel::core::sem::Resource *of) const {
    if (!uses.stated()) {
        return false;
    }
    for (const camel::core::sem::ResourceAccess &access : uses.value.accesses) {
        if ((of == nullptr || access.resource == *of) && camel::core::sem::writes(access.mode)) {
            return true;
        }
    }
    return false;
}

bool Record::accessesWritableResource() const {
    if (!uses.stated()) {
        return false;
    }
    // Only a read is a dependency that this bit is about (design principles: a read is a
    // dependency, a write is an effect, and a write is ordered by the region's order edges). A
    // clause that writes a resource some declaration writes does not read state that a write
    // reaches, so its own write is not what this answers.
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    for (const camel::core::sem::ResourceAccess &access : uses.value.accesses) {
        if (!camel::core::sem::writes(access.mode) && table.mayBeWritten(access.resource)) {
            return true;
        }
    }
    return false;
}

} // namespace camel::ops
