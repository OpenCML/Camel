// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program level of the fact store: a scope's fixed point, the snapshot a pinned scope reads,
 * and the public `ProgramScope` and `Store::beginProgramScope`.
 *
 * The solve is one fixed point per scope, with two lands. The value land says what function each
 * function-typed node may hold: a function constant, a closure or a gate over one is known to the
 * owner's resolver, a parameter is the join of the actuals of the call sites that pass it, and a
 * call's result is the join of the exits of the functions it may run, through a known function or
 * through the call operation. The call land says which call sites exist and which functions they
 * may run; it is read off the value land each round, and the two are iterated until nothing moves.
 * A value that escapes to code the call structure cannot name (or an unknown value) makes the call
 * land unknown for everyone; a function no call site names and no unknown caller reaches has its
 * parameters at the top, because this scope is not its only possible caller.
 *
 * Everything the solve reads it snapshots when the scope begins: the set of nodes each graph had,
 * so a node made after the solve is recognised, and the values it computed. A pinned read of a
 * program fact answers from the snapshot, never through the general store path -- which may
 * recompute, and so would answer a value the solve did not use. The same values are also stored
 * under `Dependence::CallStructure`, stamped with the call structure's hash and the summaries the
 * function's facts were derived from, so a read outside a scope can be answered and revalidated
 * from what the scope solved.
 */

#include "program_internal.h"

#include "camel/core/oper_shape.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/facts/core_kinds.h"
#include "camel/graph/graph_view.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::facts {

namespace {

/// The value solve a thread is running: the kinds it solves, the values it has reached so far,
/// and how it names the graphs. A kind's computation asks this while it runs; a solve of another
/// scope nested inside it replaces the view for its own lifetime.
struct ProgramValueView {
    const std::vector<KindId> *kinds = nullptr;
    const std::unordered_map<ProgramValueKey, std::shared_ptr<const void>, ProgramValueKeyHash>
        *values               = nullptr;
    const GraphAccess *graphs = nullptr;
};

thread_local const ProgramValueView *activeValueView = nullptr;

struct ValueViewGuard {
    const ProgramValueView *previous = activeValueView;
    explicit ValueViewGuard(const ProgramValueView *view) { activeValueView = view; }
    ~ValueViewGuard() { activeValueView = previous; }
};

} // namespace

ProgramValueState programValueOf(
    KindId kind, const graph::Graph &graph, NodeId node, std::shared_ptr<const void> &value) {
    value                        = nullptr;
    const ProgramValueView *view = activeValueView;
    if (view == nullptr) {
        return ProgramValueState::NotSolving;
    }
    if (std::find(view->kinds->begin(), view->kinds->end(), kind) == view->kinds->end()) {
        return ProgramValueState::NotInSolve;
    }
    if (view->graphs == nullptr || !view->graphs->identity) {
        return ProgramValueState::NotInSolve;
    }
    const std::uint64_t identity = view->graphs->identity(graph);
    const auto found =
        view->values->find(ProgramValueKey{kind, identity, static_cast<NodeId>(node)});
    if (found == view->values->end()) {
        return ProgramValueState::Unknown;
    }
    value = found->second;
    return value ? ProgramValueState::Value : ProgramValueState::Top;
}

bool programValueSolving() { return activeValueView != nullptr; }

// ---- the pinned scopes of a thread ------------------------------------------------------------

std::vector<ProgramPin> &programPins() {
    static thread_local std::vector<ProgramPin> pins;
    return pins;
}

std::shared_ptr<ProgramState> pinnedStateFor(const Store &store, std::uint64_t identity) {
    auto &pins = programPins();
    for (auto it = pins.rbegin(); it != pins.rend(); ++it) {
        if (it->store != &store || !it->state || it->state->dead) {
            continue;
        }
        if (it->state->covers(identity)) {
            return it->state;
        }
    }
    return nullptr;
}

// ---- ProgramScope ----------------------------------------------------------------------------

ProgramScope::ProgramScope(
    std::shared_ptr<ProgramState> state, Store *store,
    std::function<std::uint64_t(const graph::Graph &)> identity)
    : state_(std::move(state)), store_(store), identity_(std::move(identity)) {}

ProgramScope::ProgramScope(ProgramScope &&other) noexcept
    : state_(std::move(other.state_)), store_(other.store_), identity_(std::move(other.identity_)) {
    other.store_ = nullptr;
}

ProgramScope &ProgramScope::operator=(ProgramScope &&other) noexcept {
    if (this != &other) {
        if (store_ != nullptr && state_) {
            store_->endProgramScope(*this);
        }
        state_       = std::move(other.state_);
        store_       = other.store_;
        identity_    = std::move(other.identity_);
        other.store_ = nullptr;
    }
    return *this;
}

ProgramScope::~ProgramScope() {
    if (store_ != nullptr && state_) {
        store_->endProgramScope(*this);
    }
}

bool ProgramScope::covers(const graph::Graph &function) const {
    if (!state_ || !identity_) {
        return false;
    }
    const std::uint64_t identity = identity_(function);
    return identity != 0 && state_->covers(identity);
}

std::optional<Calls> ProgramScope::callsOf(const graph::Graph &function) const {
    if (!state_ || !identity_) {
        return std::nullopt;
    }
    const std::uint64_t identity = identity_(function);
    if (identity == 0) {
        return std::nullopt;
    }
    const auto it = state_->calls.find(identity);
    return it == state_->calls.end() ? std::nullopt : std::optional<Calls>(it->second);
}

std::optional<camel::core::SequenceUse>
ProgramScope::sequenceUseOf(const graph::Graph &function) const {
    if (!state_ || !identity_) {
        return std::nullopt;
    }
    const std::uint64_t identity = identity_(function);
    if (identity == 0) {
        return std::nullopt;
    }
    const auto it = state_->sequenceUses.find(identity);
    return it == state_->sequenceUses.end() ? std::nullopt
                                            : std::optional<camel::core::SequenceUse>(it->second);
}

std::vector<ProgramCallSite> ProgramScope::callSitesOf(const graph::Graph &function) const {
    std::vector<ProgramCallSite> out;
    if (!state_ || !identity_) {
        return out;
    }
    const std::uint64_t identity = identity_(function);
    if (identity == 0 || !state_->covers(identity)) {
        return out;
    }
    for (const ProgramCallSite &site : state_->sites) {
        if (site.unknown ||
            std::find(site.callees.begin(), site.callees.end(), identity) != site.callees.end()) {
            out.push_back(site);
        }
    }
    return out;
}

std::optional<Targets> ProgramScope::targetsOf(const graph::Graph &function, NodeId node) const {
    if (!state_ || !identity_) {
        return std::nullopt;
    }
    const std::uint64_t identity = identity_(function);
    if (identity == 0) {
        return std::nullopt;
    }
    const auto functions = state_->targets.find(identity);
    if (functions == state_->targets.end()) {
        return std::nullopt;
    }
    const auto value = functions->second.find(node);
    return value == functions->second.end() ? std::nullopt : std::optional<Targets>(value->second);
}

bool ProgramScope::unknownCallers(const graph::Graph &function) const {
    if (!state_ || !identity_) {
        return true;
    }
    const std::uint64_t identity = identity_(function);
    if (identity == 0) {
        return true;
    }
    return state_->globalUnknown || state_->unknownCallers.contains(identity);
}

// ---- the solver ------------------------------------------------------------------------------

namespace {

constexpr std::uint64_t kHashSeed = 1469598103934665603ULL;

struct Hasher {
    std::uint64_t state = kHashSeed;

    void byte(std::uint8_t value) {
        state ^= value;
        state *= 1099511628211ULL;
    }
    void add(std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            byte(static_cast<std::uint8_t>((value >> (i * 8)) & 0xffu));
        }
    }
    void add(bool value) { byte(value ? 1 : 0); }
    std::uint64_t finish() const { return state == 0 ? 1 : state; }
};

void hashTargets(Hasher &hasher, const Targets &targets) {
    hasher.add(targets.unknown);
    hasher.add(static_cast<std::uint64_t>(targets.functions.size()));
    for (const std::uint64_t function : targets.functions) {
        hasher.add(function);
    }
}

Targets bottomTargets() { return Targets{{}, false}; }
Targets topTargets() { return Targets{{}, true}; }

bool isFunctionValue(const graph::GraphView &view, graph::NodeRef ref) {
    const camel::core::type::Type *type = view.typeOf(ref);
    return type != nullptr && type->code() == camel::core::type::TypeCode::Function;
}

void normalize(Targets &targets) {
    std::sort(targets.functions.begin(), targets.functions.end());
    targets.functions.erase(
        std::unique(targets.functions.begin(), targets.functions.end()),
        targets.functions.end());
}

/// The join of two target sets: a choice among alternatives. Settled here, in the same shape as
/// the kind's own `join`, so a fact the solve stores and a fact the kind computes outside a scope
/// agree.
Targets joinTargets(const Targets &left, const Targets &right) {
    if (left.unknown || right.unknown) {
        return topTargets();
    }
    Targets out = left;
    out.functions.insert(out.functions.end(), right.functions.begin(), right.functions.end());
    normalize(out);
    return out;
}

struct Site {
    std::uint64_t caller = 0;
    graph::NodeRef node  = graph::kNoNode;
    std::vector<std::uint64_t> callees;
    bool unknown = false;

    bool operator==(const Site &) const = default;
};

/// The targets of the function values one value holds in its members, by member: a place that is
/// a function value carries its targets, a place that is a tuple its own members, and a place the
/// solve does not state has `known == false` and reads unknown. A function-typed node keeps its
/// targets in `Function::targets`; a tuple-typed node keeps this tree in `Function::members`.
struct MemberTargets {
    bool known = false;
    Targets function;
    std::vector<MemberTargets> members;

    bool operator==(const MemberTargets &) const = default;
};

/// The join of two member trees: a place both state is the join of their targets, a place either
/// does not state is unknown, and trees over different member counts are unknown.
MemberTargets joinMemberTargets(const MemberTargets &left, const MemberTargets &right) {
    if (!left.known || !right.known || left.members.size() != right.members.size()) {
        return MemberTargets{};
    }
    MemberTargets out;
    out.known    = true;
    out.function = joinTargets(left.function, right.function);
    out.members.reserve(left.members.size());
    for (std::size_t i = 0; i < left.members.size(); ++i) {
        out.members.push_back(joinMemberTargets(left.members[i], right.members[i]));
    }
    return out;
}

void hashMemberTargets(Hasher &hasher, const MemberTargets &members) {
    hasher.add(members.known);
    hashTargets(hasher, members.function);
    hasher.add(static_cast<std::uint64_t>(members.members.size()));
    for (const MemberTargets &member : members.members) {
        hashMemberTargets(hasher, member);
    }
}

bool isTupleValue(const graph::GraphView &view, graph::NodeRef ref) {
    const camel::core::type::Type *type = view.typeOf(ref);
    return type != nullptr && type->code() == camel::core::type::TypeCode::Tuple;
}

/// The member tree a value of `type` starts with: one place per member, a function place bottom,
/// a tuple place its own members, and a place of any other type holding no function.
MemberTargets membersOfType(const camel::core::type::Type *type) {
    MemberTargets out;
    if (type == nullptr) {
        return out;
    }
    out.known = true;
    if (type->code() == camel::core::type::TypeCode::Function) {
        out.function = bottomTargets();
        return out;
    }
    if (type->code() != camel::core::type::TypeCode::Tuple) {
        return out;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
    for (std::size_t i = 0; i < tuple->size(); ++i) {
        out.members.push_back(membersOfType(tuple->typeAt(i)));
    }
    return out;
}

struct Function {
    std::uint64_t identity       = 0;
    const graph::Graph *graph    = nullptr;
    const graph::GraphView *view = nullptr;
    std::vector<graph::NodeRef> nodes;
    /// The targets of each function-typed node, bottom when nothing reaches it yet.
    std::map<NodeId, Targets> targets;
    /// The member targets of each tuple-typed node, a tree of bottom targets until something
    /// reaches its places.
    std::map<NodeId, MemberTargets> members;
    /// The function is an entry of the scope: unknown code may call it with unknown arguments.
    bool external = false;
    /// A function value of this function escaped to code the call structure cannot see.
    bool unknownCalled = false;
    /// No call site names this function and no unknown caller reaches it: its parameters are top.
    bool forceTop = false;
};

struct Program {
    std::map<std::uint64_t, Function> functions;
    std::vector<Site> sites;
    std::unordered_map<std::uint64_t, const graph::Graph *> knownGraphs;
    bool globalUnknown = false;
};

std::uint64_t knowGraph(Program &program, const GraphAccess &graphs, const graph::Graph *graph) {
    if (graph == nullptr || !graphs.identity) {
        return 0;
    }
    const std::uint64_t identity = graphs.identity(*graph);
    if (identity != 0) {
        program.knownGraphs[identity] = graph;
    }
    return identity;
}

void addFunction(Program &program, const GraphAccess &graphs, std::uint64_t identity) {
    if (program.functions.contains(identity)) {
        return;
    }
    const auto known = program.knownGraphs.find(identity);
    if (known == program.knownGraphs.end() || known->second == nullptr || !graphs.view) {
        return;
    }
    const graph::GraphView *view = graphs.view(*known->second);
    if (view == nullptr) {
        return;
    }
    Function function;
    function.identity = identity;
    function.graph    = known->second;
    function.view     = view;
    for (const graph::NodeRef ref : view->nodes()) {
        function.nodes.push_back(ref);
    }
    for (const graph::NodeRef ref : function.nodes) {
        if (isFunctionValue(*view, ref)) {
            function.targets.emplace(ref, bottomTargets());
        } else if (isTupleValue(*view, ref)) {
            function.members.emplace(ref, membersOfType(view->typeOf(ref)));
        }
    }
    program.functions.emplace(identity, std::move(function));
}

/// The member tree a node's value holds: a function-typed node its targets, a tuple-typed node
/// its recorded members, and any other value holds no function.
MemberTargets heldBy(const Function &function, const graph::GraphView &view, graph::NodeRef node) {
    const camel::core::type::Type *type =
        node == graph::kNoNode || !view.contains(node) ? nullptr : view.typeOf(node);
    if (type == nullptr) {
        return MemberTargets{};
    }
    MemberTargets out;
    out.known = true;
    if (type->code() == camel::core::type::TypeCode::Function) {
        const auto it = function.targets.find(node);
        if (it == function.targets.end()) {
            return MemberTargets{};
        }
        out.function = it->second;
        return out;
    }
    if (type->code() == camel::core::type::TypeCode::Tuple) {
        const auto it = function.members.find(node);
        return it == function.members.end() ? MemberTargets{} : it->second;
    }
    return out;
}

/// The tuple member a member read reads: the aggregate it reads out of and the place it names,
/// or nothing for any other node and for a read that names its member by key. The access
/// operator declares the read's layout -- one ordinary operand, the place as the call's context
/// argument -- and the view answers the operator, the operands and the constant.
std::optional<std::pair<graph::NodeRef, std::uint32_t>>
tupleMemberReadOf(const graph::GraphView &view, graph::NodeRef ref) {
    if (!view.contains(ref) || view.kindOf(ref) != graph::NodeKind::Oper ||
        !view.isOperRecord(ref)) {
        return std::nullopt;
    }
    if (view.operatorOf(ref) != camel::core::constructedOperators().access) {
        return std::nullopt;
    }
    const std::span<const graph::NodeRef> norm   = view.inputs(ref, graph::PortGroup::Normal);
    const std::span<const graph::NodeRef> member = view.inputs(ref, graph::PortGroup::Context);
    if (norm.size() != 1 || member.size() != 1) {
        return std::nullopt;
    }
    const std::optional<::slot_t> constant = view.constantOf(member.front());
    if (!constant.has_value()) {
        return std::nullopt;
    }
    const std::int64_t place = camel::core::rtdata::fromSlot<std::int64_t>(*constant);
    if (place < 0) {
        return std::nullopt;
    }
    return std::pair<graph::NodeRef, std::uint32_t>{
        norm.front(),
        static_cast<std::uint32_t>(place)};
}

/// The targets of one node, from the current state of the fixed point. A node the round cannot
/// answer yet is bottom (nothing known) when a later round can still add to it.
Targets
candidateFor(Program &program, Function &function, graph::NodeRef ref, const GraphAccess &graphs) {
    const graph::GraphView &view = *function.view;
    const graph::NodeKind kind   = view.kindOf(ref);

    const auto targetsAt = [&](graph::NodeRef node) -> const Targets * {
        const auto it = function.targets.find(node);
        return it == function.targets.end() ? nullptr : &it->second;
    };

    // The actuals of the call sites that pass a parameter of this function.
    const auto parameter = [&](std::size_t index) -> Targets {
        if (function.external || function.forceTop || function.unknownCalled ||
            program.globalUnknown) {
            return topTargets();
        }
        Targets out = bottomTargets();
        bool any    = false;
        for (const Site &site : program.sites) {
            if (site.unknown) {
                return topTargets();
            }
            if (std::find(site.callees.begin(), site.callees.end(), function.identity) ==
                site.callees.end()) {
                continue;
            }
            any               = true;
            const auto caller = program.functions.find(site.caller);
            if (caller == program.functions.end()) {
                return topTargets();
            }
            const std::span<const graph::NodeRef> actuals =
                caller->second.view->inputs(site.node, graph::PortGroup::Normal);
            if (index >= actuals.size()) {
                return topTargets();
            }
            if (!isFunctionValue(*caller->second.view, actuals[index])) {
                return topTargets();
            }
            const Targets *actual = nullptr;
            const auto it         = caller->second.targets.find(actuals[index]);
            if (it != caller->second.targets.end()) {
                actual = &it->second;
            }
            out = actual == nullptr ? topTargets() : joinTargets(out, *actual);
        }
        return any ? out : bottomTargets();
    };

    const auto exitOf = [&](std::uint64_t calleeIdentity) -> std::optional<Targets> {
        const auto callee = program.functions.find(calleeIdentity);
        if (callee == program.functions.end() || callee->second.view == nullptr) {
            return std::nullopt;
        }
        // The exit node is the value node itself (the GIR EXIT is a drawing of it): a
        // function's own exit is the node whose type the caller receives.
        const graph::NodeRef exit = callee->second.view->exit();
        if (exit == graph::kNoNode || !isFunctionValue(*callee->second.view, exit)) {
            return Targets{{}, false};
        }
        const auto it = callee->second.targets.find(exit);
        if (it == callee->second.targets.end()) {
            return Targets{{}, false};
        }
        return it->second;
    };

    const auto joinSideEffectFree = [&](std::span<const graph::NodeRef> sources) -> Targets {
        Targets out = bottomTargets();
        bool any    = false;
        for (const graph::NodeRef source : sources) {
            if (!isFunctionValue(view, source)) {
                continue;
            }
            any                  = true;
            const Targets *value = targetsAt(source);
            if (value == nullptr) {
                return topTargets();
            }
            out = joinTargets(out, *value);
        }
        return any ? out : topTargets();
    };

    switch (kind) {
    case graph::NodeKind::Data:
    case graph::NodeKind::Bind: {
        if (graphs.functionTarget) {
            if (const graph::Graph *target = graphs.functionTarget(*function.graph, ref)) {
                if (const std::uint64_t identity = knowGraph(program, graphs, target);
                    identity != 0) {
                    return Targets{{identity}, false};
                }
            }
        }
        return topTargets();
    }
    case graph::NodeKind::Port: {
        const auto ports = view.ports(graph::PortGroup::Normal);
        for (std::size_t i = 0; i < ports.size(); ++i) {
            if (ports[i] == ref) {
                return parameter(i);
            }
        }
        // A context or capture parameter is not an actual of the call: what the runtime binds to
        // it is not in this scope's call structure.
        return topTargets();
    }
    case graph::NodeKind::Func: {
        if (!graphs.callee) {
            return topTargets();
        }
        const graph::Graph *calleeGraph = graphs.callee(*function.graph, ref);
        const std::uint64_t identity    = knowGraph(program, graphs, calleeGraph);
        if (identity == 0) {
            return topTargets();
        }
        if (!program.functions.contains(identity)) {
            return bottomTargets();
        }
        const std::optional<Targets> value = exitOf(identity);
        return value ? *value : bottomTargets();
    }
    case graph::NodeKind::Call: {
        const std::span<const graph::NodeRef> with = view.inputs(ref, graph::PortGroup::Context);
        if (with.empty() || !isFunctionValue(view, with[0])) {
            return topTargets();
        }
        const Targets *callees = targetsAt(with[0]);
        if (callees == nullptr || callees->unknown) {
            return topTargets();
        }
        Targets out = bottomTargets();
        for (const std::uint64_t callee : callees->functions) {
            if (!program.functions.contains(callee)) {
                continue;
            }
            const std::optional<Targets> value = exitOf(callee);
            if (value) {
                out = joinTargets(out, *value);
            }
        }
        return out;
    }
    case graph::NodeKind::Gate:
        return joinSideEffectFree(view.inputs(ref, graph::PortGroup::Normal));
    case graph::NodeKind::Pick:
        return joinSideEffectFree(view.armResultsOf(ref));
    case graph::NodeKind::Oper: {
        // A conversion, a clone, an entering or a refining carries a function value unchanged:
        // the same function becomes the value with the node's type. A member read takes the place
        // it reads out of the aggregate's member record: the function that place holds, or unknown
        // when the record does not state it. Every other operator makes a value the analysis
        // cannot name.
        const camel::ops::OperShape shape = view.shapeOf(ref);
        if (shape == camel::ops::OperShape::Conversion || shape == camel::ops::OperShape::Clone ||
            shape == camel::ops::OperShape::Entering || shape == camel::ops::OperShape::Refining) {
            return joinSideEffectFree(view.inputs(ref, graph::PortGroup::Normal));
        }
        if (shape == camel::ops::OperShape::Access) {
            const auto read = tupleMemberReadOf(view, ref);
            if (read.has_value()) {
                const MemberTargets held = heldBy(function, view, read->first);
                if (held.known && read->second < held.members.size() &&
                    held.members[read->second].known) {
                    return held.members[read->second].function;
                }
            }
        }
        return topTargets();
    }
    default:
        if (view.branchOf(ref) != graph::kNoNode) {
            return joinSideEffectFree(view.armResultsOf(ref));
        }
        return topTargets();
    }
}

/// The member targets of a tuple-typed node, from the current state of the fixed point: the
/// places a construction fills, the place a member read reads, the exit of the functions a call
/// may run, and the join of the alternatives a gate or a branch hands over. A place the round
/// cannot answer yet is unknown; so is every place the record does not state.
MemberTargets memberCandidateFor(
    Program &program, Function &function, graph::NodeRef ref, const GraphAccess &graphs) {
    const graph::GraphView &view = *function.view;
    const graph::NodeKind kind   = view.kindOf(ref);

    // The member tree of a choice among alternatives: the join of the alternatives' trees, and
    // unknown when one alternative's tree is unknown or when no alternative holds a tuple.
    const auto joinHeld = [&](std::span<const graph::NodeRef> sources) -> MemberTargets {
        MemberTargets out;
        bool any = false;
        for (const graph::NodeRef source : sources) {
            if (!isTupleValue(view, source)) {
                continue;
            }
            const MemberTargets held = heldBy(function, view, source);
            if (!held.known) {
                return MemberTargets{};
            }
            out = any ? joinMemberTargets(out, held) : held;
            any = true;
        }
        return any ? out : MemberTargets{};
    };

    // The member tree of the exit of one function the call structure names: `nullopt` when the
    // function is not one of the scope's functions yet (a later round adds it, so the caller
    // keeps its places at the bottom), and an unknown tree when its exit cannot be read.
    const auto exitMembers = [&](std::uint64_t calleeIdentity) -> std::optional<MemberTargets> {
        const auto callee = program.functions.find(calleeIdentity);
        if (callee == program.functions.end() || callee->second.view == nullptr) {
            return std::nullopt;
        }
        const graph::NodeRef exit = callee->second.view->exit();
        if (exit == graph::kNoNode) {
            return MemberTargets{};
        }
        const auto it = callee->second.members.find(exit);
        if (it == callee->second.members.end()) {
            return MemberTargets{};
        }
        return it->second;
    };

    switch (kind) {
    case graph::NodeKind::Oper: {
        const camel::ops::OperShape shape = view.shapeOf(ref);
        if (shape == camel::ops::OperShape::Construction) {
            // A construction fills each place it names with one of its values; a place it does not
            // fill is what the template holds, which this analysis does not read and answers
            // unknown.
            const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
            const std::span<const graph::NodeRef> with =
                view.inputs(ref, graph::PortGroup::Context);
            if (norm.size() < 2 || (!with.empty() && with.size() != norm.size() - 1) ||
                !isTupleValue(view, ref)) {
                return MemberTargets{};
            }
            const MemberTargets skeleton = membersOfType(view.typeOf(ref));
            MemberTargets out            = skeleton;
            std::vector<bool> filled(skeleton.members.size(), false);
            for (std::size_t k = 1; k < norm.size(); ++k) {
                std::size_t place = k - 1;
                if (!with.empty()) {
                    const std::optional<::slot_t> constant = view.constantOf(with[k - 1]);
                    if (!constant.has_value()) {
                        return MemberTargets{};
                    }
                    const int64_t index = camel::core::rtdata::fromSlot<int64_t>(*constant);
                    if (index < 0) {
                        return MemberTargets{};
                    }
                    place = static_cast<std::size_t>(index);
                }
                if (place >= out.members.size()) {
                    return MemberTargets{};
                }
                filled[place] = true;
                out.members[place] =
                    joinMemberTargets(out.members[place], heldBy(function, view, norm[k]));
            }
            for (std::size_t i = 0; i < out.members.size(); ++i) {
                if (!filled[i]) {
                    out.members[i] = MemberTargets{};
                }
            }
            return out;
        }
        if (shape == camel::ops::OperShape::Access) {
            const auto read = tupleMemberReadOf(view, ref);
            if (!read.has_value()) {
                return MemberTargets{};
            }
            const MemberTargets held = heldBy(function, view, read->first);
            if (!held.known || read->second >= held.members.size()) {
                return MemberTargets{};
            }
            return held.members[read->second];
        }
        if (shape == camel::ops::OperShape::Conversion || shape == camel::ops::OperShape::Clone ||
            shape == camel::ops::OperShape::Entering || shape == camel::ops::OperShape::Refining) {
            return joinHeld(view.inputs(ref, graph::PortGroup::Normal));
        }
        return MemberTargets{};
    }
    case graph::NodeKind::Port: {
        // A tuple parameter holds the join of the actuals the call sites pass it, the way a
        // function-typed parameter does; a function with no site reaches its places not at all.
        if (function.external || function.forceTop || function.unknownCalled ||
            program.globalUnknown) {
            return MemberTargets{};
        }
        const auto ports = view.ports(graph::PortGroup::Normal);
        for (std::size_t i = 0; i < ports.size(); ++i) {
            if (ports[i] != ref) {
                continue;
            }
            MemberTargets out;
            bool any = false;
            for (const Site &site : program.sites) {
                if (site.unknown) {
                    return MemberTargets{};
                }
                if (std::find(site.callees.begin(), site.callees.end(), function.identity) ==
                    site.callees.end()) {
                    continue;
                }
                const auto caller = program.functions.find(site.caller);
                if (caller == program.functions.end()) {
                    return MemberTargets{};
                }
                const std::span<const graph::NodeRef> actuals =
                    caller->second.view->inputs(site.node, graph::PortGroup::Normal);
                if (i >= actuals.size()) {
                    return MemberTargets{};
                }
                const MemberTargets held = heldBy(caller->second, *caller->second.view, actuals[i]);
                if (!held.known) {
                    return MemberTargets{};
                }
                out = any ? joinMemberTargets(out, held) : held;
                any = true;
            }
            return any ? out : membersOfType(view.typeOf(ref));
        }
        return MemberTargets{};
    }
    case graph::NodeKind::Func: {
        if (!graphs.callee) {
            return MemberTargets{};
        }
        const graph::Graph *calleeGraph = graphs.callee(*function.graph, ref);
        const std::uint64_t identity    = knowGraph(program, graphs, calleeGraph);
        if (identity == 0) {
            return MemberTargets{};
        }
        const std::optional<MemberTargets> value = exitMembers(identity);
        // A callee the scope does not hold yet has its places at the bottom: a later round adds
        // the callee and answers them.
        return value ? *value : membersOfType(view.typeOf(ref));
    }
    case graph::NodeKind::Call: {
        const std::span<const graph::NodeRef> with = view.inputs(ref, graph::PortGroup::Context);
        if (with.empty() || !isFunctionValue(view, with[0])) {
            return MemberTargets{};
        }
        const auto callees = function.targets.find(with[0]);
        if (callees == function.targets.end() || callees->second.unknown) {
            return MemberTargets{};
        }
        MemberTargets out;
        bool any = false;
        for (const std::uint64_t callee : callees->second.functions) {
            const std::optional<MemberTargets> value = exitMembers(callee);
            // A callee the scope does not hold yet is pending: a later round adds it and answers
            // its places.
            if (!value) {
                continue;
            }
            out = any ? joinMemberTargets(out, *value) : *value;
            any = true;
        }
        return any ? out : membersOfType(view.typeOf(ref));
    }
    case graph::NodeKind::Gate:
        return joinHeld(view.inputs(ref, graph::PortGroup::Normal));
    case graph::NodeKind::Pick:
        return joinHeld(view.armResultsOf(ref));
    default:
        if (view.branchOf(ref) != graph::kNoNode) {
            return joinHeld(view.armResultsOf(ref));
        }
        return MemberTargets{};
    }
}

/// A function-typed value that is not forwarded to a call's actuals, a call's callee operand, or a
/// pass-through node may be called by code this analysis does not see: it escapes.
bool valueEscapes(
    const graph::GraphView &view, graph::NodeRef node, graph::NodeRef exitNode, bool external) {
    const auto normalEscapes = [&]() {
        for (const graph::NodeRef user : view.users(node, graph::PortGroup::Normal)) {
            if (user == exitNode) {
                // A function's own return value is read by its callers, whose call results this
                // analysis follows; only an entry's return value leaves the program. The value a
                // caller receives is the call's result node, which is what escapes if it escapes.
                if (!external) {
                    continue;
                }
                return true;
            }
            const graph::NodeKind kind = view.kindOf(user);
            if (kind == graph::NodeKind::Call || kind == graph::NodeKind::Func) {
                continue;
            }
            if (kind == graph::NodeKind::Gate || kind == graph::NodeKind::Pick ||
                view.branchOf(user) != graph::kNoNode || view.branchOf(node) != graph::kNoNode) {
                continue;
            }
            if (kind == graph::NodeKind::Oper) {
                const camel::ops::OperShape shape = view.shapeOf(user);
                if (shape == camel::ops::OperShape::Conversion ||
                    shape == camel::ops::OperShape::Clone ||
                    shape == camel::ops::OperShape::Entering ||
                    shape == camel::ops::OperShape::Refining) {
                    continue;
                }
            }
            return true;
        }
        return false;
    };
    if (normalEscapes()) {
        return true;
    }
    for (const graph::NodeRef user : view.users(node, graph::PortGroup::Context)) {
        const graph::NodeKind kind = view.kindOf(user);
        if (kind == graph::NodeKind::Call) {
            const auto with = view.inputs(user, graph::PortGroup::Context);
            if (!with.empty() && with[0] == node) {
                continue; // the callee operand is the call site's own question
            }
        }
        // A captured value, a `with` argument, a bind target: it leaves the value path this
        // analysis follows.
        return true;
    }
    return false;
}

void findEscapes(Program &program, bool &changed) {
    const bool wasGlobal = program.globalUnknown;
    for (auto &[identity, function] : program.functions) {
        if (function.view == nullptr) {
            continue;
        }
        for (const auto &[node, targets] : function.targets) {
            const bool atExit = function.external && node == function.view->exit();
            if (!atExit &&
                !valueEscapes(*function.view, node, function.view->exit(), function.external)) {
                continue;
            }
            if (targets.unknown) {
                program.globalUnknown = true;
                continue;
            }
            for (const std::uint64_t callee : targets.functions) {
                const auto it = program.functions.find(callee);
                if (it != program.functions.end() && !it->second.unknownCalled) {
                    it->second.unknownCalled = true;
                    changed                  = true;
                }
            }
        }
    }
    if (program.globalUnknown != wasGlobal) {
        changed = true;
    }
}

std::vector<Site> computeSites(Program &program, const GraphAccess &graphs) {
    std::vector<Site> sites;
    for (auto &[identity, function] : program.functions) {
        if (function.view == nullptr) {
            continue;
        }
        for (const graph::NodeRef ref : function.nodes) {
            const graph::NodeKind kind = function.view->kindOf(ref);
            if (kind == graph::NodeKind::Func) {
                const graph::Graph *callee =
                    graphs.callee ? graphs.callee(*function.graph, ref) : nullptr;
                const std::uint64_t calleeIdentity = knowGraph(program, graphs, callee);
                if (calleeIdentity == 0) {
                    sites.push_back(Site{identity, ref, {}, true});
                } else {
                    sites.push_back(Site{identity, ref, {calleeIdentity}, false});
                }
                continue;
            }
            if (kind != graph::NodeKind::Call) {
                continue;
            }
            const std::span<const graph::NodeRef> with =
                function.view->inputs(ref, graph::PortGroup::Context);
            if (with.empty() || !isFunctionValue(*function.view, with[0])) {
                sites.push_back(Site{identity, ref, {}, true});
                continue;
            }
            const auto callees = function.targets.find(with[0]);
            if (callees == function.targets.end()) {
                // A function-typed callee always has a targets slot; a missing one can only be a
                // node this round has not reached, so leave the site out until it is seen.
                continue;
            }
            if (callees->second.unknown) {
                sites.push_back(Site{identity, ref, {}, true});
                continue;
            }
            if (callees->second.functions.empty()) {
                // A call through a value known to hold no function runs nothing.
                continue;
            }
            sites.push_back(Site{identity, ref, callees->second.functions, false});
        }
    }
    return sites;
}

/// The functions a member tree names that are graphs of this scope but not yet functions of the
/// solve; the round adds them the way it adds the targets of a function-typed node.
void collectMemberTargets(
    const MemberTargets &members, const Program &program, std::vector<std::uint64_t> &out) {
    for (const std::uint64_t target : members.function.functions) {
        if (!program.functions.contains(target) && program.knownGraphs.contains(target)) {
            out.push_back(target);
        }
    }
    for (const MemberTargets &member : members.members) {
        collectMemberTargets(member, program, out);
    }
}

void runFixedPoint(Program &program, const GraphAccess &graphs) {
    bool changed = true;
    for (int round = 0; changed && round < 100000; ++round) {
        changed = false;

        std::vector<Site> sites = computeSites(program, graphs);
        if (sites != program.sites) {
            program.sites = std::move(sites);
            changed       = true;
        }
        const bool wasGlobal = program.globalUnknown;
        for (const Site &site : program.sites) {
            if (site.unknown) {
                program.globalUnknown = true;
            }
        }
        if (program.globalUnknown != wasGlobal) {
            changed = true;
        }

        findEscapes(program, changed);

        std::vector<std::uint64_t> discovered;
        for (auto &[identity, function] : program.functions) {
            if (function.view == nullptr) {
                continue;
            }
            // The values of the nodes, propagated within the function until nothing moves: this is
            // what lets a gate, a pick, a conversion or a clone over a parameter see the
            // parameter's value, and what carries a call's result to the node that reads it.
            bool local = true;
            for (int pass = 0; local && pass < 10000; ++pass) {
                local = false;
                for (const graph::NodeRef ref : function.nodes) {
                    if (isFunctionValue(*function.view, ref)) {
                        const Targets candidate = candidateFor(program, function, ref, graphs);
                        const Targets joined    = joinTargets(function.targets[ref], candidate);
                        if (joined != function.targets[ref]) {
                            function.targets[ref] = joined;
                            local                 = true;
                            changed               = true;
                        }
                    } else if (isTupleValue(*function.view, ref)) {
                        const MemberTargets candidate =
                            memberCandidateFor(program, function, ref, graphs);
                        const MemberTargets joined =
                            joinMemberTargets(function.members[ref], candidate);
                        if (!(joined == function.members[ref])) {
                            function.members[ref] = joined;
                            local                 = true;
                            changed               = true;
                        }
                    }
                }
            }
            for (const auto &[node, targets] : function.targets) {
                (void)node;
                for (const std::uint64_t target : targets.functions) {
                    if (!program.functions.contains(target) &&
                        program.knownGraphs.contains(target)) {
                        discovered.push_back(target);
                    }
                }
            }
            for (const auto &[node, members] : function.members) {
                (void)node;
                collectMemberTargets(members, program, discovered);
            }
        }
        // A direct FUNC call reaches its callee even when its result is not a function value: the
        // callee is part of the scope's call structure either way.
        for (const Site &site : program.sites) {
            for (const std::uint64_t callee : site.callees) {
                if (!program.functions.contains(callee) && program.knownGraphs.contains(callee)) {
                    discovered.push_back(callee);
                }
            }
        }
        std::sort(discovered.begin(), discovered.end());
        discovered.erase(std::unique(discovered.begin(), discovered.end()), discovered.end());
        for (const std::uint64_t identity : discovered) {
            if (!program.functions.contains(identity)) {
                addFunction(program, graphs, identity);
                changed = true;
            }
        }
    }
}

std::size_t knownSiteCount(const Program &program, std::uint64_t function) {
    std::size_t count = 0;
    for (const Site &site : program.sites) {
        if (site.unknown) {
            continue;
        }
        if (std::find(site.callees.begin(), site.callees.end(), function) != site.callees.end()) {
            ++count;
        }
    }
    return count;
}

bool recursiveFunction(const Program &program, std::uint64_t start) {
    std::vector<std::uint64_t> work;
    std::unordered_set<std::uint64_t> seen;
    for (const Site &site : program.sites) {
        if (site.caller == start && !site.unknown) {
            work.insert(work.end(), site.callees.begin(), site.callees.end());
        }
    }
    while (!work.empty()) {
        const std::uint64_t current = work.back();
        work.pop_back();
        if (current == start) {
            return true;
        }
        if (!seen.insert(current).second) {
            continue;
        }
        for (const Site &site : program.sites) {
            if (site.caller == current && !site.unknown) {
                work.insert(work.end(), site.callees.begin(), site.callees.end());
            }
        }
    }
    return false;
}

struct Marks {
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> callers;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> callees;
};

Marks buildMarks(const Program &program) {
    Marks marks;
    for (const auto &[identity, function] : program.functions) {
        (void)function;
        marks.callers[identity];
        marks.callees[identity];
    }
    for (const Site &site : program.sites) {
        if (site.unknown) {
            continue;
        }
        auto &callees = marks.callees[site.caller];
        callees.insert(callees.end(), site.callees.begin(), site.callees.end());
        for (const std::uint64_t callee : site.callees) {
            marks.callers[callee].push_back(site.caller);
        }
    }
    for (auto &[identity, callers] : marks.callers) {
        (void)identity;
        std::sort(callers.begin(), callers.end());
        callers.erase(std::unique(callers.begin(), callers.end()), callers.end());
    }
    for (auto &[identity, callees] : marks.callees) {
        (void)identity;
        std::sort(callees.begin(), callees.end());
        callees.erase(std::unique(callees.begin(), callees.end()), callees.end());
    }
    return marks;
}

// ---- value facts across calls -----------------------------------------------------------------

/// The values of a kind that joins across calls (shape and constant): a parameter is the join of
/// the actuals its call sites pass, a call result is the join of the callees' exits, and a
/// constant also passes through the nodes that carry a value unchanged. Nothing that computes is
/// folded: an operator result is unknown.
struct ValueJoin {
    bool has = false;
    std::shared_ptr<const void> value;
};

std::shared_ptr<const void> valueTop(const KindInfo &info) {
    return info.top ? info.top() : std::shared_ptr<const void>();
}

void joinValue(const KindInfo &info, ValueJoin &into, const std::shared_ptr<const void> &value) {
    if (!into.has) {
        into.has   = true;
        into.value = value;
        return;
    }
    if (!into.value || !value) {
        into.value = valueTop(info);
        return;
    }
    into.value = info.join ? info.join(into.value.get(), value.get()) : valueTop(info);
}

/// The nodes a value passes through unchanged for the value kinds: a gate and a branch's arms
/// carry the value, and a clone or a region boundary re-types the same value. A conversion is not
/// here: it changes the value a constant spells or the dtype a shape names.
std::vector<graph::NodeRef> passThroughSources(const graph::GraphView &view, graph::NodeRef ref) {
    switch (view.kindOf(ref)) {
    case graph::NodeKind::Gate: {
        const std::span<const graph::NodeRef> inputs = view.inputs(ref, graph::PortGroup::Normal);
        return {inputs.begin(), inputs.end()};
    }
    case graph::NodeKind::Pick: {
        const std::span<const graph::NodeRef> arms = view.armResultsOf(ref);
        return {arms.begin(), arms.end()};
    }
    case graph::NodeKind::Oper: {
        const camel::ops::OperShape shape = view.shapeOf(ref);
        if (shape == camel::ops::OperShape::Clone || shape == camel::ops::OperShape::Entering ||
            shape == camel::ops::OperShape::Refining) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return {inputs.begin(), inputs.end()};
        }
        return {};
    }
    default: {
        if (view.branchOf(ref) != graph::kNoNode) {
            const std::span<const graph::NodeRef> arms = view.armResultsOf(ref);
            return {arms.begin(), arms.end()};
        }
        return {};
    }
    }
}

void solveValues(Program &program, const GraphAccess &graphs, ProgramState &state) {
    const KindId shape           = shapeKind();
    const KindId constant        = constantKind();
    const KindInfo &shapeInfo    = kindInfo(shape);
    const KindInfo &constantInfo = kindInfo(constant);

    // The value facts that propagate across calls besides shape and constant: the user facts,
    // which are ordinary node facts with the value laws. Their local computation is asked again
    // each round, because it reads the values of the nodes it depends on.
    std::vector<KindId> userKinds;
    for (const KindId kind : registeredKinds()) {
        if (kind == shape || kind == constant) {
            continue;
        }
        const KindInfo &info = kindInfo(kind);
        if (info.cls != Class::Derived || info.scope != Scope::Node ||
            info.dependence != Dependence::CallStructure || info.program || info.merge ||
            !info.compute || !info.join || !info.meet || !info.top) {
            continue;
        }
        userKinds.push_back(kind);
    }

    struct FunctionValues {
        std::unordered_map<NodeId, std::size_t> params;
        std::unordered_map<NodeId, const Site *> sites;
    };
    std::unordered_map<std::uint64_t, FunctionValues> functions;
    std::unordered_map<std::uint64_t, std::vector<const Site *>> sitesByCallee;
    for (const auto &[identity, function] : program.functions) {
        if (function.view == nullptr) {
            continue;
        }
        FunctionValues info;
        const auto ports = function.view->ports(graph::PortGroup::Normal);
        for (std::size_t i = 0; i < ports.size(); ++i) {
            info.params.emplace(static_cast<NodeId>(ports[i]), i);
        }
        functions.emplace(identity, std::move(info));
    }
    for (const Site &site : program.sites) {
        if (const auto it = functions.find(site.caller); it != functions.end()) {
            it->second.sites.emplace(static_cast<NodeId>(site.node), &site);
        }
        for (const std::uint64_t callee : site.callees) {
            if (program.functions.contains(callee)) {
                sitesByCallee[callee].push_back(&site);
            }
        }
    }

    std::unordered_map<ProgramValueKey, std::shared_ptr<const void>, ProgramValueKeyHash> values;
    std::unordered_map<ProgramValueKey, Reads, ProgramValueKeyHash> localReads;
    std::unordered_map<ProgramValueKey, std::shared_ptr<const void>, ProgramValueKeyHash>
        localShape;
    std::unordered_map<ProgramValueKey, std::shared_ptr<const void>, ProgramValueKeyHash>
        localConstant;

    const auto keyOf = [](KindId kind, std::uint64_t graph, graph::NodeRef ref) {
        return ProgramValueKey{kind, graph, static_cast<NodeId>(ref)};
    };

    // The local computation of every node: the type's shape and the DATA node's constant. A
    // parameter and a call result keep the local answer for the fallback of a cycle and as the
    // domain question (is this value of the kind at all), but they start at the bottom so the
    // cross-call join is what refines them.
    for (const auto &[identity, function] : program.functions) {
        if (function.view == nullptr) {
            continue;
        }
        for (const graph::NodeRef ref : function.nodes) {
            for (const KindId kind : {shape, constant}) {
                const KindInfo &info = kind == shape ? shapeInfo : constantInfo;
                ReadLog log;
                const Anchor anchor{function.graph, static_cast<NodeId>(ref)};
                std::shared_ptr<const void> value =
                    info.compute ? info.compute(std::span<const Anchor>(&anchor, 1), graphs, log)
                                 : nullptr;
                const ProgramValueKey key = keyOf(kind, identity, ref);
                if (value) {
                    if (kind == shape) {
                        localShape.emplace(key, value);
                    } else {
                        localConstant.emplace(key, value);
                    }
                    localReads.emplace(key, log.take());
                }
            }
        }
    }

    const auto isParameter = [&](std::uint64_t identity, NodeId node) {
        const auto fn = functions.find(identity);
        return fn != functions.end() && fn->second.params.contains(node);
    };
    const auto isCallResult = [&](const Function &function, NodeId node) {
        const graph::NodeKind kind = function.view->kindOf(static_cast<graph::NodeRef>(node));
        return kind == graph::NodeKind::Call || kind == graph::NodeKind::Func;
    };

    // Initial values. A non-constant node is at the top of the flat constant law (it is a value
    // whose constant is not known, not a value still waiting to be reached); a pass-through, a
    // parameter and a call result start at the bottom and are filled by the rounds. Shape facts
    // exist only where the node's type has a shape.
    for (const auto &[identity, function] : program.functions) {
        if (function.view == nullptr) {
            continue;
        }
        for (const graph::NodeRef ref : function.nodes) {
            const ProgramValueKey shapeKey = keyOf(shape, identity, ref);
            if (const auto local = localShape.find(shapeKey); local != localShape.end()) {
                if (!isParameter(identity, shapeKey.node) &&
                    !isCallResult(function, shapeKey.node)) {
                    values.emplace(shapeKey, local->second);
                }
                continue;
            }
            const ProgramValueKey constantKey = keyOf(constant, identity, ref);
            if (const auto local = localConstant.find(constantKey); local != localConstant.end()) {
                values.emplace(constantKey, local->second);
                continue;
            }
            if (isParameter(identity, constantKey.node) ||
                isCallResult(function, constantKey.node) ||
                !passThroughSources(*function.view, ref).empty()) {
                continue;
            }
            values.emplace(constantKey, nullptr);
        }
    }

    const auto apply = [&](const ProgramValueKey &key,
                           bool present,
                           const std::shared_ptr<const void> &candidate,
                           bool &changed) {
        if (!present) {
            return;
        }
        const KindInfo &info = kindInfo(key.kind);
        auto it              = values.find(key);
        if (it == values.end()) {
            values.emplace(key, candidate);
            changed = true;
            return;
        }
        if (!it->second) {
            return; // already at the top
        }
        if (!candidate) {
            it->second = nullptr;
            changed    = true;
            return;
        }
        if (!info.equal(it->second.get(), candidate.get())) {
            it->second = candidate;
            changed    = true;
        }
    };

    // Three changes of one value are still joined exactly; from the fourth on a kind that states a
    // widening law uses it, so a value that keeps moving around a cycle reaches a fixed point
    // instead of the round limit. A kind without a widening law keeps its plain join unchanged.
    // The ports of a loop body or condition are not widened: their value is the loop state
    // narrowed by the condition that selects the port, and widening it would lose that bound
    // before the loop node could keep it. The loop node itself still widens, and the ports follow
    // it on the next round.
    constexpr std::uint32_t kWidenAfter = 3;
    std::unordered_map<ProgramValueKey, std::uint32_t, ProgramValueKeyHash> changeCounts;

    const auto widensAtNode = [&](const ProgramValueKey &key) {
        const auto function = program.functions.find(key.graph);
        if (function == program.functions.end() || function->second.view == nullptr) {
            return true;
        }
        const graph::NodeRef ref = static_cast<graph::NodeRef>(key.node);
        if (function->second.view->kindOf(ref) != graph::NodeKind::Port) {
            return true;
        }
        const graph::RegionId region = function->second.view->regionOf(ref);
        if (region == graph::kNoRegion) {
            return true;
        }
        const graph::RegionKind kind = function->second.view->region(region).kind;
        return kind != graph::RegionKind::LoopBody && kind != graph::RegionKind::LoopCond;
    };
    // Set after the ascending rounds have reached a fixed point. A kind that states `narrow` then
    // takes the value its operands give at that fixed point, descending from the top a widening
    // left. A kind without `narrow` keeps its value.
    bool narrowingActive = false;

    const auto joinPrevious = [&](const ProgramValueKey &key,
                                  bool present,
                                  const std::shared_ptr<const void> &candidate) {
        if (!present) {
            return std::pair<bool, std::shared_ptr<const void>>{false, nullptr};
        }
        const KindInfo &info = kindInfo(key.kind);
        const auto it        = values.find(key);
        if (it == values.end()) {
            return std::pair<bool, std::shared_ptr<const void>>{true, candidate};
        }
        if (narrowingActive) {
            if (!info.narrow) {
                return std::pair<bool, std::shared_ptr<const void>>{true, it->second};
            }
            std::shared_ptr<const void> narrowed =
                info.narrow(it->second.get(), candidate ? candidate.get() : nullptr);
            if (!narrowed) {
                return std::pair<bool, std::shared_ptr<const void>>{true, it->second};
            }
            // A narrowing step may only descend: a candidate that is not below the old value is
            // not a post-fixed point of the round and leaves the old value alone.
            if (it->second && info.join && info.equal) {
                const std::shared_ptr<const void> hull =
                    info.join(it->second.get(), narrowed.get());
                if (!hull || !info.equal(it->second.get(), hull.get())) {
                    return std::pair<bool, std::shared_ptr<const void>>{true, it->second};
                }
            }
            return std::pair<bool, std::shared_ptr<const void>>{true, std::move(narrowed)};
        }
        if (!it->second) {
            return std::pair<bool, std::shared_ptr<const void>>{true, nullptr};
        }
        if (!candidate) {
            return std::pair<bool, std::shared_ptr<const void>>{true, nullptr};
        }
        std::shared_ptr<const void> joined =
            info.join ? info.join(it->second.get(), candidate.get()) : valueTop(info);
        if (joined && info.equal && !info.equal(it->second.get(), joined.get())) {
            const std::uint32_t changes = ++changeCounts[key];
            if (changes > kWidenAfter && info.widen && widensAtNode(key)) {
                // A null result is the top, as it is for `join`; `widen` is only filled for a kind
                // whose top is a value or whose null is the top the solver already uses.
                joined = info.widen(it->second.get(), joined.get());
            }
        }
        return std::pair<bool, std::shared_ptr<const void>>{true, std::move(joined)};
    };

    const auto runRounds = [&]() {
        for (int round = 0; round < 10000; ++round) {
            bool changed = false;
            for (const auto &[identity, function] : program.functions) {
                if (function.view == nullptr) {
                    continue;
                }
                const FunctionValues &fnInfo = functions.at(identity);
                for (const graph::NodeRef ref : function.nodes) {
                    const NodeId node                 = static_cast<NodeId>(ref);
                    const ProgramValueKey shapeKey    = keyOf(shape, identity, ref);
                    const ProgramValueKey constantKey = keyOf(constant, identity, ref);

                    // ---- shape: a parameter joins its actuals, a call result joins its exits ----
                    if (localShape.contains(shapeKey)) {
                        const bool parameter  = fnInfo.params.contains(node);
                        const bool callResult = isCallResult(function, node);
                        if (parameter) {
                            const std::size_t index = fnInfo.params.at(node);
                            bool present            = false;
                            std::shared_ptr<const void> candidate;
                            const bool unknown = function.external || function.forceTop ||
                                                 function.unknownCalled || program.globalUnknown;
                            const auto sites   = sitesByCallee.find(identity);
                            if (unknown || sites == sitesByCallee.end() || sites->second.empty()) {
                                present   = true;
                                candidate = valueTop(shapeInfo);
                            } else {
                                ValueJoin acc;
                                for (const Site *site : sites->second) {
                                    if (site->unknown) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    const auto caller = program.functions.find(site->caller);
                                    if (caller == program.functions.end() ||
                                        caller->second.view == nullptr) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    const auto actuals = caller->second.view->inputs(
                                        site->node,
                                        graph::PortGroup::Normal);
                                    if (index >= actuals.size()) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    const ProgramValueKey actualKey =
                                        keyOf(shape, site->caller, actuals[index]);
                                    if (!localShape.contains(actualKey)) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    if (const auto it = values.find(actualKey);
                                        it != values.end()) {
                                        joinValue(shapeInfo, acc, it->second);
                                    }
                                }
                                present   = acc.has;
                                candidate = acc.value;
                            }
                            if (present) {
                                const auto next = joinPrevious(shapeKey, true, candidate);
                                apply(shapeKey, next.first, next.second, changed);
                            }
                        } else if (callResult) {
                            bool present = false;
                            std::shared_ptr<const void> candidate;
                            const auto site = fnInfo.sites.find(node);
                            if (site == fnInfo.sites.end() || site->second == nullptr ||
                                site->second->unknown || site->second->callees.empty()) {
                                present   = true;
                                candidate = valueTop(shapeInfo);
                            } else {
                                ValueJoin acc;
                                for (const std::uint64_t callee : site->second->callees) {
                                    const auto calleeFn = program.functions.find(callee);
                                    if (calleeFn == program.functions.end() ||
                                        calleeFn->second.view == nullptr) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    const graph::GraphView &calleeView = *calleeFn->second.view;
                                    const graph::NodeRef exit          = calleeView.exit();
                                    if (exit == graph::kNoNode || !calleeView.contains(exit)) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                        continue;
                                    }
                                    const std::vector<graph::NodeRef> sources =
                                        passThroughSources(calleeView, exit);
                                    if (!sources.empty()) {
                                        ValueJoin gate;
                                        for (const graph::NodeRef source : sources) {
                                            const ProgramValueKey sourceKey =
                                                keyOf(shape, callee, source);
                                            if (!localShape.contains(sourceKey)) {
                                                joinValue(shapeInfo, gate, valueTop(shapeInfo));
                                            } else if (
                                                const auto it = values.find(sourceKey);
                                                it != values.end()) {
                                                joinValue(shapeInfo, gate, it->second);
                                            }
                                        }
                                        if (gate.has) {
                                            joinValue(shapeInfo, acc, gate.value);
                                        }
                                        continue;
                                    }
                                    const ProgramValueKey exitKey = keyOf(shape, callee, exit);
                                    if (!localShape.contains(exitKey)) {
                                        joinValue(shapeInfo, acc, valueTop(shapeInfo));
                                    } else if (
                                        const auto it = values.find(exitKey); it != values.end()) {
                                        joinValue(shapeInfo, acc, it->second);
                                    }
                                }
                                present   = acc.has;
                                candidate = acc.value;
                            }
                            if (present) {
                                const auto next = joinPrevious(shapeKey, true, candidate);
                                apply(shapeKey, next.first, next.second, changed);
                            }
                        }
                        continue;
                    }

                    // ---- constant: the same boundaries, plus the pass-through nodes ----
                    const bool parameter  = fnInfo.params.contains(node);
                    const bool callResult = isCallResult(function, node);
                    if (parameter) {
                        const std::size_t index = fnInfo.params.at(node);
                        bool present            = false;
                        std::shared_ptr<const void> candidate;
                        const bool unknown = function.external || function.forceTop ||
                                             function.unknownCalled || program.globalUnknown;
                        const auto sites   = sitesByCallee.find(identity);
                        if (unknown || sites == sitesByCallee.end() || sites->second.empty()) {
                            present   = true;
                            candidate = valueTop(constantInfo);
                        } else {
                            ValueJoin acc;
                            for (const Site *site : sites->second) {
                                if (site->unknown) {
                                    joinValue(constantInfo, acc, valueTop(constantInfo));
                                    continue;
                                }
                                const auto caller = program.functions.find(site->caller);
                                if (caller == program.functions.end() ||
                                    caller->second.view == nullptr) {
                                    joinValue(constantInfo, acc, valueTop(constantInfo));
                                    continue;
                                }
                                const auto actuals = caller->second.view->inputs(
                                    site->node,
                                    graph::PortGroup::Normal);
                                if (index >= actuals.size()) {
                                    joinValue(constantInfo, acc, valueTop(constantInfo));
                                    continue;
                                }
                                const ProgramValueKey actualKey =
                                    keyOf(constant, site->caller, actuals[index]);
                                if (const auto it = values.find(actualKey); it != values.end()) {
                                    joinValue(constantInfo, acc, it->second);
                                }
                            }
                            present   = acc.has;
                            candidate = acc.value;
                        }
                        if (present) {
                            const auto next = joinPrevious(constantKey, true, candidate);
                            apply(constantKey, next.first, next.second, changed);
                        }
                    } else if (callResult) {
                        bool present = false;
                        std::shared_ptr<const void> candidate;
                        const auto site = fnInfo.sites.find(node);
                        if (site == fnInfo.sites.end() || site->second == nullptr ||
                            site->second->unknown || site->second->callees.empty()) {
                            present   = true;
                            candidate = valueTop(constantInfo);
                        } else {
                            ValueJoin acc;
                            for (const std::uint64_t callee : site->second->callees) {
                                const auto calleeFn = program.functions.find(callee);
                                if (calleeFn == program.functions.end() ||
                                    calleeFn->second.view == nullptr) {
                                    joinValue(constantInfo, acc, valueTop(constantInfo));
                                    continue;
                                }
                                const graph::NodeRef exit = calleeFn->second.view->exit();
                                if (exit == graph::kNoNode ||
                                    !calleeFn->second.view->contains(exit)) {
                                    joinValue(constantInfo, acc, valueTop(constantInfo));
                                    continue;
                                }
                                const ProgramValueKey exitKey = keyOf(constant, callee, exit);
                                if (const auto it = values.find(exitKey); it != values.end()) {
                                    joinValue(constantInfo, acc, it->second);
                                }
                            }
                            present   = acc.has;
                            candidate = acc.value;
                        }
                        if (present) {
                            const auto next = joinPrevious(constantKey, true, candidate);
                            apply(constantKey, next.first, next.second, changed);
                        }
                    } else {
                        const std::vector<graph::NodeRef> sources =
                            passThroughSources(*function.view, ref);
                        if (!sources.empty()) {
                            ValueJoin acc;
                            for (const graph::NodeRef source : sources) {
                                const ProgramValueKey sourceKey = keyOf(constant, identity, source);
                                if (const auto it = values.find(sourceKey); it != values.end()) {
                                    joinValue(constantInfo, acc, it->second);
                                }
                            }
                            if (acc.has) {
                                const auto next = joinPrevious(constantKey, true, acc.value);
                                apply(constantKey, next.first, next.second, changed);
                            }
                        }
                    }
                }
            }
            if (!changed) {
                return;
            }
        }
    };

    runRounds();

    // A parameter or a call result whose sources all stayed at the bottom is still a value of the
    // kind: the shape falls back to its own type, so a cycle with no entry keeps the answer its
    // type gives instead of losing the fact. The fallback can reach the other values of the
    // cycle, so the rounds run again until they settle.
    bool added = false;
    for (const auto &[key, local] : localShape) {
        const auto function = program.functions.find(key.graph);
        if (function == program.functions.end() || function->second.view == nullptr) {
            continue;
        }
        if (!isParameter(key.graph, key.node) && !isCallResult(function->second, key.node)) {
            continue;
        }
        if (!values.contains(key)) {
            values.emplace(key, local);
            added = true;
        }
    }
    if (added) {
        runRounds();
    }

    // ---- the other value facts: a parameter joins its actuals, a call result joins its exits,
    // a pass-through node joins its sources, and every other node is the local computation of
    // its fact, asked again each round because that computation reads the values of the nodes it
    // depends on. The three states are the lattice's bottom (no entry yet), top (a null entry) and
    // a known value; a computation that waits for a bottom value defers its own node.
    if (!userKinds.empty()) {
        const auto runUserRound = [&]() {
            bool changed = false;
            for (const auto &[identity, function] : program.functions) {
                if (function.view == nullptr) {
                    continue;
                }
                const FunctionValues &fnInfo = functions.at(identity);
                for (const graph::NodeRef ref : function.nodes) {
                    const NodeId node = static_cast<NodeId>(ref);
                    for (const KindId kind : userKinds) {
                        const KindInfo &info      = kindInfo(kind);
                        const ProgramValueKey key = keyOf(kind, identity, ref);
                        if (isParameter(identity, node)) {
                            const std::size_t index = fnInfo.params.at(node);
                            bool present            = false;
                            bool pending            = false;
                            std::shared_ptr<const void> candidate;
                            const bool unknown = function.external || function.forceTop ||
                                                 function.unknownCalled || program.globalUnknown;
                            const auto sites   = sitesByCallee.find(identity);
                            if (unknown || sites == sitesByCallee.end() || sites->second.empty()) {
                                present   = true;
                                candidate = valueTop(info);
                            } else {
                                ValueJoin acc;
                                for (const Site *site : sites->second) {
                                    if (site->unknown) {
                                        joinValue(info, acc, valueTop(info));
                                        continue;
                                    }
                                    const auto caller = program.functions.find(site->caller);
                                    if (caller == program.functions.end() ||
                                        caller->second.view == nullptr) {
                                        joinValue(info, acc, valueTop(info));
                                        continue;
                                    }
                                    const auto actuals = caller->second.view->inputs(
                                        site->node,
                                        graph::PortGroup::Normal);
                                    if (index >= actuals.size()) {
                                        joinValue(info, acc, valueTop(info));
                                        continue;
                                    }
                                    const ProgramValueKey actualKey =
                                        keyOf(kind, site->caller, actuals[index]);
                                    const auto actual = values.find(actualKey);
                                    if (actual == values.end()) {
                                        pending = true;
                                        break;
                                    }
                                    joinValue(info, acc, actual->second);
                                }
                                if (!pending) {
                                    present   = acc.has;
                                    candidate = acc.value;
                                }
                            }
                            if (present) {
                                const auto next = joinPrevious(key, true, candidate);
                                apply(key, next.first, next.second, changed);
                            }
                            continue;
                        }

                        if (isCallResult(function, node)) {
                            bool present = false;
                            bool pending = false;
                            std::shared_ptr<const void> candidate;
                            const auto site = fnInfo.sites.find(node);
                            if (site == fnInfo.sites.end() || site->second == nullptr ||
                                site->second->unknown || site->second->callees.empty()) {
                                present   = true;
                                candidate = valueTop(info);
                            } else {
                                ValueJoin acc;
                                for (const std::uint64_t callee : site->second->callees) {
                                    const auto calleeFn = program.functions.find(callee);
                                    if (calleeFn == program.functions.end() ||
                                        calleeFn->second.view == nullptr) {
                                        joinValue(info, acc, valueTop(info));
                                        continue;
                                    }
                                    const graph::NodeRef exit = calleeFn->second.view->exit();
                                    if (exit == graph::kNoNode ||
                                        !calleeFn->second.view->contains(exit)) {
                                        joinValue(info, acc, valueTop(info));
                                        continue;
                                    }
                                    const ProgramValueKey exitKey = keyOf(kind, callee, exit);
                                    const auto exitValue          = values.find(exitKey);
                                    if (exitValue == values.end()) {
                                        pending = true;
                                        break;
                                    }
                                    joinValue(info, acc, exitValue->second);
                                }
                                if (!pending) {
                                    present   = acc.has;
                                    candidate = acc.value;
                                }
                            }
                            if (present) {
                                const auto next = joinPrevious(key, true, candidate);
                                apply(key, next.first, next.second, changed);
                            }
                            continue;
                        }

                        const std::vector<graph::NodeRef> sources =
                            passThroughSources(*function.view, ref);
                        if (!sources.empty()) {
                            ValueJoin acc;
                            bool pending = false;
                            for (const graph::NodeRef source : sources) {
                                const ProgramValueKey sourceKey = keyOf(kind, identity, source);
                                const auto sourceValue          = values.find(sourceKey);
                                if (sourceValue == values.end()) {
                                    pending = true;
                                    break;
                                }
                                joinValue(info, acc, sourceValue->second);
                            }
                            if (!pending && acc.has) {
                                // A kind that narrows may know more about a pass-through node than
                                // the join of its sources: a branch value can be read under the
                                // condition that selects each arm. The computed value can only
                                // tighten the join, so the two meet.
                                if (info.narrow && info.meet && info.compute) {
                                    ReadLog log;
                                    const Anchor anchor{function.graph, node};
                                    std::shared_ptr<const void> computed = info.compute(
                                        std::span<const Anchor>(&anchor, 1),
                                        graphs,
                                        log);
                                    // A join of values that are all the top is the solver's
                                    // null top, which the meet wrapper does not read; there is
                                    // nothing to tighten, so leave that top as it is.
                                    if (!log.deferred() && computed && acc.value) {
                                        const std::shared_ptr<const void> met =
                                            info.meet(acc.value.get(), computed.get());
                                        if (met) {
                                            acc.value       = met;
                                            localReads[key] = log.take();
                                        }
                                    }
                                }
                                const auto next = joinPrevious(key, true, acc.value);
                                apply(key, next.first, next.second, changed);
                            }
                            continue;
                        }

                        ReadLog log;
                        const Anchor anchor{function.graph, node};
                        std::shared_ptr<const void> candidate =
                            info.compute
                                ? info.compute(std::span<const Anchor>(&anchor, 1), graphs, log)
                                : nullptr;
                        if (log.deferred()) {
                            continue;
                        }
                        if (candidate) {
                            localReads[key] = log.take();
                        }
                        const auto next = joinPrevious(key, true, candidate);
                        apply(key, next.first, next.second, changed);
                    }
                }
            }
            return changed;
        };

        // A value the rounds leave at the bottom is a cycle with no known entry: it is top, and
        // the nodes that read it become top in their turn. Set those tops only after a round that
        // moved nothing; an entry still waiting for a value another function computes is reached in
        // the rounds before that.
        const auto fillUserTops = [&]() {
            bool added = false;
            for (const auto &[identity, function] : program.functions) {
                if (function.view == nullptr) {
                    continue;
                }
                for (const graph::NodeRef ref : function.nodes) {
                    for (const KindId kind : userKinds) {
                        const ProgramValueKey key = keyOf(kind, identity, ref);
                        if (!values.contains(key)) {
                            values.emplace(key, nullptr);
                            added = true;
                        }
                    }
                }
            }
            return added;
        };

        ProgramValueView view;
        view.kinds  = &userKinds;
        view.values = &values;
        view.graphs = &graphs;
        ValueViewGuard guard(&view);
        for (int round = 0; round < 10000; ++round) {
            if (runUserRound()) {
                continue;
            }
            if (!fillUserTops()) {
                break;
            }
        }

        // Descending phase: at the fixed point the ascending rounds reached, a kind that states
        // `narrow` takes the value its operands give there, so a value a widening had lifted to
        // the top can come back down. Rounds stop when nothing moves; a kind without a narrowing
        // law is left as the ascending rounds left it.
        narrowingActive             = true;
        constexpr int kNarrowRounds = 64;
        for (int round = 0; round < kNarrowRounds; ++round) {
            if (!runUserRound()) {
                break;
            }
        }
        narrowingActive = false;
    }

    // A shape at the top is a shape the bound never made: it stays stored, as it was before user
    // values joined the solve. A constant at the top and a user value at the top mean no value; the
    // query has no answer rather than a stored top.
    for (const auto &[key, value] : values) {
        const bool userTop =
            !value && std::find(userKinds.begin(), userKinds.end(), key.kind) != userKinds.end();
        if (!value && (key.kind == constant || userTop)) {
            continue;
        }
        state.values[key] = value;
        Reads reads       = state.functionReads.at(key.graph);
        if (const auto local = localReads.find(key); local != localReads.end()) {
            reads.nodes.insert(
                reads.nodes.end(),
                local->second.nodes.begin(),
                local->second.nodes.end());
            reads.regions.insert(
                reads.regions.end(),
                local->second.regions.begin(),
                local->second.regions.end());
            reads.names.insert(
                reads.names.end(),
                local->second.names.begin(),
                local->second.names.end());
            reads.records.insert(
                reads.records.end(),
                local->second.records.begin(),
                local->second.records.end());
            reads.uncovered = reads.uncovered || local->second.uncovered;
        }
        if (key.node != kWholeGraph) {
            reads.nodes.push_back(key.node);
        }
        std::sort(reads.nodes.begin(), reads.nodes.end());
        reads.nodes.erase(std::unique(reads.nodes.begin(), reads.nodes.end()), reads.nodes.end());
        std::sort(reads.regions.begin(), reads.regions.end());
        reads.regions.erase(
            std::unique(reads.regions.begin(), reads.regions.end()),
            reads.regions.end());
        state.valueReads[key] = std::move(reads);
    }
}

/// Which question a function's result asks of its first ordinary sequence parameter, derived from
/// the function's graph (camel/core/sequence_use.h). A body-less native reader states it in the
/// operator table. A function over one passes the answer on through an operator that takes its
/// operand as its own type (a conversion, an entering or a refinement) or through a call; an `if`
/// whose condition is a count and whose one arm does not read the sequence is the default-carrying
/// form (`last_or`, `first`). Nothing is read from the function's name.
struct SequenceUseAnalysis {
    const Program &program;
    const GraphAccess &graphs;
    std::unordered_map<const graph::Graph *, std::uint64_t> identities;
    std::unordered_map<std::uint64_t, camel::core::SequenceUse> uses;
    std::unordered_set<std::uint64_t> visiting;

    SequenceUseAnalysis(const Program &program, const GraphAccess &graphs)
        : program(program), graphs(graphs) {
        for (const auto &[identity, function] : program.functions) {
            if (function.graph != nullptr) {
                identities.emplace(function.graph, identity);
            }
        }
    }

    camel::core::SequenceUse of(std::uint64_t identity) {
        if (const auto known = uses.find(identity); known != uses.end()) {
            return known->second;
        }
        if (!visiting.insert(identity).second) {
            return camel::core::SequenceUse::None;
        }
        camel::core::SequenceUse use = camel::core::SequenceUse::None;
        if (const auto found = program.functions.find(identity);
            found != program.functions.end() && found->second.view != nullptr) {
            use = analyze(found->second);
        }
        visiting.erase(identity);
        uses.emplace(identity, use);
        return use;
    }

    camel::core::SequenceUse analyze(const Function &function) {
        const graph::GraphView &view            = *function.view;
        const std::vector<graph::NodeRef> ports = view.ports(graph::PortGroup::Normal);
        if (ports.empty()) {
            return camel::core::SequenceUse::None;
        }
        const graph::NodeRef parameter = ports.front();
        if (!isSequence(view.typeOf(parameter))) {
            return camel::core::SequenceUse::None;
        }
        const graph::NodeRef exit = view.exit();
        if (exit == graph::kNoNode) {
            return camel::core::SequenceUse::None;
        }
        return answerOf(function, view, exit, parameter, 0);
    }

    static bool isSequence(const camel::core::type::Type *type) {
        return type != nullptr && (type->code() == camel::core::type::TypeCode::Array ||
                                   type->code() == camel::core::type::TypeCode::Stream);
    }

    /// The value is the parameter itself, seen through gates, casts, calls that only pass the
    /// sequence on, and a collecting loop that keeps the rounds unchanged. Every view preserves the
    /// elements and their order.
    bool fromParameter(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter, int depth) {
        if (ref == parameter) {
            return true;
        }
        if (depth > 32 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() &&
                   fromParameter(function, view, inputs.front(), parameter, depth + 1);
        }
        if (kind == graph::NodeKind::Oper) {
            const camel::core::OperId oper = view.operatorOf(ref);
            if (oper == camel::core::constructedOperators().cast) {
                const std::span<const graph::NodeRef> inputs =
                    view.inputs(ref, graph::PortGroup::Normal);
                return !inputs.empty() &&
                       fromParameter(function, view, inputs.front(), parameter, depth + 1);
            }
            if (view.shapeOf(ref) == camel::ops::OperShape::Access) {
                const std::span<const graph::NodeRef> norm =
                    view.inputs(ref, graph::PortGroup::Normal);
                const std::span<const graph::NodeRef> member =
                    view.inputs(ref, graph::PortGroup::Context);
                return norm.size() == 1 && member.size() == 1 &&
                       view.kindOf(norm.front()) == graph::NodeKind::Loop &&
                       isZeroIndex(view, member.front()) && isSequence(view.typeOf(ref)) &&
                       identityCollection(function, view, norm.front(), parameter, depth + 1);
            }
        }
        if (kind == graph::NodeKind::Each) {
            // A stream read as an array (`s as T[]`, and the prelude reader wrappers written with
            // it) is an identity EACH over the stream, not a cast operator. It hands the same
            // elements on in the order the sequence delivered them, so a question asked after it
            // is still asked of the parameter. A user EACH with a body that computes something is
            // not such a view and is not followed.
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            if (inputs.empty() ||
                !fromParameter(function, view, inputs.front(), parameter, depth + 1)) {
                return false;
            }
            const std::vector<graph::RegionId> regions = view.regionsOwnedBy(ref);
            if (regions.size() != 1) {
                return false;
            }
            const graph::RegionRecord body              = view.region(regions.front());
            const std::span<const graph::NodeRef> ports = view.regionParameters(regions.front());
            if (body.kind != graph::RegionKind::EachBody || body.exit != graph::RegionExit::Value ||
                body.result == graph::kNoNode || ports.size() != 1 ||
                body.result != ports.front() || view.regionNodes(regions.front()).size() != 1) {
                return false;
            }
            const camel::core::type::Type *source = view.typeOf(inputs.front());
            const camel::core::type::Type *result = view.typeOf(ref);
            return source != nullptr && result != nullptr &&
                   source->code() == camel::core::type::TypeCode::Stream &&
                   result->code() == camel::core::type::TypeCode::Array;
        }
        if (kind == graph::NodeKind::Func) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            if (inputs.empty() ||
                !fromParameter(function, view, inputs.front(), parameter, depth + 1)) {
                return false;
            }
            const std::optional<std::uint64_t> callee = calleeIdentity(function, view, ref);
            if (!callee) {
                return false;
            }
            const auto found = program.functions.find(*callee);
            if (found == program.functions.end() || found->second.view == nullptr) {
                return false;
            }
            const Function &called                  = found->second;
            const graph::GraphView &calledView      = *called.view;
            const std::vector<graph::NodeRef> ports = calledView.ports(graph::PortGroup::Normal);
            if (ports.size() != 1 || !calledView.ports(graph::PortGroup::Context).empty()) {
                return false;
            }
            const graph::NodeRef exit = calledView.exit();
            return exit != graph::kNoNode && isSequence(calledView.typeOf(exit)) &&
                   fromParameter(called, calledView, exit, ports.front(), depth + 1);
        }
        return false;
    }

    /// A collecting loop over the sequence parameter is that same sequence read as an array when
    /// each round appends the element it was given unchanged to the empty array the loop starts
    /// from, and the body hands that array out. A loop that changes the round, appends something
    /// else, or starts from other elements is not this view.
    bool identityCollection(
        const Function &function, const graph::GraphView &view, graph::NodeRef loop,
        graph::NodeRef parameter, int depth) {
        if (depth > 32 || loop == graph::kNoNode || view.kindOf(loop) != graph::NodeKind::Loop) {
            return false;
        }
        const graph::LoopForm form = view.loopFormOf(loop);
        if (form.kind != camel::core::LoopKind::For ||
            form.iterableForm != camel::core::LoopIterableForm::Array) {
            return false;
        }
        const std::span<const graph::NodeRef> inputs = view.inputs(loop, graph::PortGroup::Normal);
        if (inputs.size() != 2 ||
            !fromParameter(function, view, inputs.front(), parameter, depth + 1)) {
            return false;
        }
        const camel::core::type::Type *initialType = view.typeOf(inputs[1]);
        const std::optional<slot_t> initial        = view.constantOf(inputs[1]);
        const Array *initialArray =
            initial ? camel::core::rtdata::fromSlot<::Array *>(*initial) : nullptr;
        if (initialType == nullptr || initialType->code() != camel::core::type::TypeCode::Array ||
            initialArray == nullptr || initialArray->size() != 0) {
            return false;
        }
        const std::vector<graph::RegionId> regions = view.regionsOwnedBy(loop);
        if (regions.size() != 1) {
            return false;
        }
        const graph::RegionId bodyId                = regions.front();
        const graph::RegionRecord body              = view.region(bodyId);
        const std::span<const graph::NodeRef> ports = view.regionParameters(bodyId);
        if (body.kind != graph::RegionKind::LoopBody || body.result == graph::kNoNode ||
            ports.size() != 2) {
            return false;
        }
        graph::NodeRef appended = graph::kNoNode;
        for (const graph::NodeRef node : view.regionNodes(bodyId)) {
            if (view.kindOf(node) != graph::NodeKind::Oper ||
                view.operatorOf(node) != camel::core::oper::Append) {
                continue;
            }
            if (appended != graph::kNoNode) {
                return false;
            }
            appended = node;
        }
        if (appended == graph::kNoNode) {
            return false;
        }
        const std::span<const graph::NodeRef> state =
            view.inputs(appended, graph::PortGroup::Normal);
        const std::span<const graph::NodeRef> round =
            view.inputs(appended, graph::PortGroup::Context);
        if (state.size() != 1 || round.size() != 1 ||
            !fromParameter(function, view, state.front(), ports[1], depth + 1) ||
            !fromParameter(function, view, round.front(), ports[0], depth + 1)) {
            return false;
        }
        return dependsOn(view, body.result, appended, 0);
    }

    /// Whether the value's inputs include the sequence parameter. A port other than the parameter
    /// and a constant depend on nothing; any other node is conservatively taken to depend when one
    /// of its inputs does.
    static bool dependsOn(
        const graph::GraphView &view, graph::NodeRef ref, graph::NodeRef parameter, int depth) {
        if (ref == parameter) {
            return true;
        }
        if (depth > 64 || ref == graph::kNoNode) {
            return true;
        }
        const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
        for (const graph::NodeRef input : norm) {
            if (dependsOn(view, input, parameter, depth + 1)) {
                return true;
            }
        }
        const std::span<const graph::NodeRef> with = view.inputs(ref, graph::PortGroup::Context);
        for (const graph::NodeRef input : with) {
            if (dependsOn(view, input, parameter, depth + 1)) {
                return true;
            }
        }
        return false;
    }

    static bool isZeroIndex(const graph::GraphView &view, graph::NodeRef ref) {
        const std::optional<slot_t> constant = view.constantOf(ref);
        const camel::core::type::Type *type  = view.typeOf(ref);
        if (!constant || type == nullptr) {
            return false;
        }
        if (type->code() == camel::core::type::TypeCode::Int32) {
            return camel::core::rtdata::fromSlot<std::int32_t>(*constant) == 0;
        }
        if (type->code() == camel::core::type::TypeCode::Int64) {
            return camel::core::rtdata::fromSlot<std::int64_t>(*constant) == 0;
        }
        return false;
    }

    std::optional<std::uint64_t> calleeIdentity(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref) const {
        const graph::Graph *calleeGraph = nullptr;
        if (graphs.callee && function.graph != nullptr) {
            calleeGraph = graphs.callee(*function.graph, static_cast<NodeId>(ref));
        }
        // The owner's answer names a callee by identity; a store without that hook falls back to
        // the view, whose adapter refuses a callee when it was built without a resolver.
        if (calleeGraph == nullptr && view.kindOf(ref) == graph::NodeKind::Call) {
            // A call through a function value keeps its callee in `with` 0; the owner names the
            // graph a function value denotes when the program names it statically.
            const std::span<const graph::NodeRef> with =
                view.inputs(ref, graph::PortGroup::Context);
            if (!with.empty() && graphs.functionTarget != nullptr && function.graph != nullptr) {
                calleeGraph =
                    graphs.functionTarget(*function.graph, static_cast<NodeId>(with.front()));
            }
        }
        if (calleeGraph == nullptr && !graphs.callee) {
            const graph::CalleeRef callee = view.calleeOf(ref);
            if (callee.kind == graph::CalleeRef::Kind::Value) {
                calleeGraph = callee.graph;
            }
        }
        if (calleeGraph == nullptr) {
            return std::nullopt;
        }
        const auto found = identities.find(calleeGraph);
        return found == identities.end() ? std::nullopt
                                         : std::optional<std::uint64_t>(found->second);
    }

    /// The value is the element itself, or a wrapper that carries its operand unchanged: a gate,
    /// a cast, an entering or a refinement.
    static bool sameElement(
        const graph::GraphView &view, graph::NodeRef ref, graph::NodeRef element, int depth) {
        if (ref == element) {
            return true;
        }
        if (depth > 16 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             camel::ops::takesItsOperandAsItsType(view.shapeOf(ref)))) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() && sameElement(view, inputs.front(), element, depth + 1);
        }
        return false;
    }

    /// Whether the loop hands the sequence's elements on unchanged as the state of one carried
    /// variable: a `for` loop over the parameter with one state, whose next value is the round's
    /// element. The state after the last round is the last element the loop delivered, and the
    /// state it starts from when it made no round.
    bool identityLastLoop(
        const Function &function, const graph::GraphView &view, graph::NodeRef loop,
        graph::NodeRef parameter, int depth) {
        if (depth > 32 || loop == graph::kNoNode || view.kindOf(loop) != graph::NodeKind::Loop) {
            return false;
        }
        const graph::LoopForm form = view.loopFormOf(loop);
        if (form.kind != camel::core::LoopKind::For ||
            form.iterableForm != camel::core::LoopIterableForm::Array) {
            return false;
        }
        const std::span<const graph::NodeRef> inputs = view.inputs(loop, graph::PortGroup::Normal);
        if (inputs.size() != 2 ||
            !fromParameter(function, view, inputs.front(), parameter, depth + 1)) {
            return false;
        }
        const std::vector<graph::RegionId> regions = view.regionsOwnedBy(loop);
        if (regions.size() != 1) {
            return false;
        }
        const graph::RegionRecord body              = view.region(regions.front());
        const std::span<const graph::NodeRef> ports = view.regionParameters(regions.front());
        if (body.kind != graph::RegionKind::LoopBody || body.exit != graph::RegionExit::Value ||
            body.result == graph::kNoNode || ports.size() != 2) {
            return false;
        }
        return sameElement(view, body.result, ports.front(), 0);
    }

    /// Whether the value is an array construction that holds only the element: one written place,
    /// that place is the element itself, and the array is a value of the graph (not an empty
    /// literal whose elements are all the template's).
    static bool elementOnlyArray(
        const graph::GraphView &view, graph::NodeRef ref, graph::NodeRef element, int depth) {
        if (depth > 16 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             camel::ops::takesItsOperandAsItsType(view.shapeOf(ref)))) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() && elementOnlyArray(view, inputs.front(), element, depth + 1);
        }
        if (kind != graph::NodeKind::Oper ||
            view.shapeOf(ref) != camel::ops::OperShape::Construction) {
            return false;
        }
        const camel::core::type::Type *type = view.typeOf(ref);
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
            return false;
        }
        const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
        const std::span<const graph::NodeRef> with = view.inputs(ref, graph::PortGroup::Context);
        if (norm.size() != 2 || with.size() > 1) {
            return false;
        }
        if (with.size() == 1 && !isZeroIndex(view, with.front())) {
            return false;
        }
        return sameElement(view, norm.back(), element, 0);
    }

    /// Whether the loop keeps the sequence's last element in a one-element array carried as its
    /// one state: a `for` loop over the parameter whose next value is an array construction holding
    /// only the round's element and that starts from the empty array the function writes. The state
    /// after the last round holds the last element the loop delivered in its only place, and the
    /// state it starts from when it made no round is the empty array, whose last place faults as
    /// the last of the delivered empty sequence does.
    bool elementArrayLastLoop(
        const Function &function, const graph::GraphView &view, graph::NodeRef loop,
        graph::NodeRef parameter, int depth) {
        if (depth > 32 || loop == graph::kNoNode || view.kindOf(loop) != graph::NodeKind::Loop) {
            return false;
        }
        const graph::LoopForm form = view.loopFormOf(loop);
        if (form.kind != camel::core::LoopKind::For ||
            form.iterableForm != camel::core::LoopIterableForm::Array) {
            return false;
        }
        const std::span<const graph::NodeRef> inputs = view.inputs(loop, graph::PortGroup::Normal);
        if (inputs.size() != 2 ||
            !fromParameter(function, view, inputs.front(), parameter, depth + 1) ||
            !isEmptySequence(function, view, inputs[1], 0)) {
            return false;
        }
        const std::vector<graph::RegionId> regions = view.regionsOwnedBy(loop);
        if (regions.size() != 1) {
            return false;
        }
        const graph::RegionRecord body              = view.region(regions.front());
        const std::span<const graph::NodeRef> ports = view.regionParameters(regions.front());
        if (body.kind != graph::RegionKind::LoopBody || body.exit != graph::RegionExit::Value ||
            body.result == graph::kNoNode || ports.size() != 2) {
            return false;
        }
        return elementOnlyArray(view, body.result, ports.front(), 0);
    }

    /// The loop whose terminal state this value reads, or kNoNode: `access(ending(loop), 0)` where
    /// the loop is an identity last loop over the parameter, or with `elementArray` a loop that
    /// keeps the element in a one-element array as its state. The compiler writes that pair for
    /// the state a carried variable has after the loop that delivered it as a stream.
    graph::NodeRef lastStateLoop(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter, int depth, bool elementArray = false) {
        if (depth > 32 || ref == graph::kNoNode) {
            return graph::kNoNode;
        }
        const auto accepts = [&](graph::NodeRef loop) {
            return elementArray ? elementArrayLastLoop(function, view, loop, parameter, depth + 1)
                                : identityLastLoop(function, view, loop, parameter, depth + 1);
        };
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             view.operatorOf(ref) == camel::core::constructedOperators().cast)) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return inputs.empty() ? graph::kNoNode
                                  : lastStateLoop(
                                        function,
                                        view,
                                        inputs.front(),
                                        parameter,
                                        depth + 1,
                                        elementArray);
        }
        // A loop the compiler hands a state out of as its own value -- the value the carried name
        // reads after the loop when the loop delivers no stream: the loop's value is the state the
        // last round left (the terminal), and its type is that state's.
        if (kind == graph::NodeKind::Loop) {
            return accepts(ref) ? ref : graph::kNoNode;
        }
        if (kind != graph::NodeKind::Oper || view.shapeOf(ref) != camel::ops::OperShape::Access) {
            return graph::kNoNode;
        }
        const std::span<const graph::NodeRef> norm   = view.inputs(ref, graph::PortGroup::Normal);
        const std::span<const graph::NodeRef> member = view.inputs(ref, graph::PortGroup::Context);
        if (norm.size() != 1 || member.size() != 1 || !isZeroIndex(view, member.front()) ||
            view.kindOf(norm.front()) != graph::NodeKind::Oper) {
            return graph::kNoNode;
        }
        camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
        const std::optional<camel::core::OperId> ending =
            table.lookup(camel::core::kEndingOperatorUri);
        if (!ending.has_value() || view.operatorOf(norm.front()) != *ending) {
            return graph::kNoNode;
        }
        const std::span<const graph::NodeRef> ended =
            view.inputs(norm.front(), graph::PortGroup::Normal);
        if (ended.size() != 1) {
            return graph::kNoNode;
        }
        return accepts(ended.front()) ? ended.front() : graph::kNoNode;
    }

    bool lastStateRead(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter) {
        return lastStateLoop(function, view, ref, parameter, 0) != graph::kNoNode;
    }

    /// The answer of `last` of the terminal state of a loop that kept the element in a one-element
    /// array: the last element the loop delivered. A state read that is not the terminal state of
    /// such a loop answers nothing.
    camel::core::SequenceUse elementArrayAnswerUse(
        const Function &function, const graph::GraphView &view, graph::NodeRef stateRead,
        graph::NodeRef parameter) {
        return lastStateLoop(function, view, stateRead, parameter, 0, true) != graph::kNoNode
                   ? camel::core::SequenceUse::Last
                   : camel::core::SequenceUse::None;
    }

    /// The value the graph itself writes for an empty sequence: the empty array constant, or a
    /// call of a function with no parameter whose answer is that constant.
    bool isEmptySequence(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref, int depth) {
        if (depth > 16 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             view.operatorOf(ref) == camel::core::constructedOperators().cast)) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() && isEmptySequence(function, view, inputs.front(), depth + 1);
        }
        const camel::core::type::Type *type  = view.typeOf(ref);
        const std::optional<slot_t> constant = view.constantOf(ref);
        if (type != nullptr && type->code() == camel::core::type::TypeCode::Array && constant) {
            const ::Array *array = camel::core::rtdata::fromSlot<::Array *>(*constant);
            if (array != nullptr && array->size() == 0) {
                return true;
            }
        }
        if (kind != graph::NodeKind::Func && kind != graph::NodeKind::Call) {
            return false;
        }
        const std::optional<std::uint64_t> callee = calleeIdentity(function, view, ref);
        if (!callee) {
            return false;
        }
        const auto found = program.functions.find(*callee);
        if (found == program.functions.end() || found->second.view == nullptr) {
            return false;
        }
        const Function &called             = found->second;
        const graph::GraphView &calledView = *called.view;
        if (!calledView.ports(graph::PortGroup::Normal).empty() ||
            !calledView.ports(graph::PortGroup::Context).empty() ||
            !calledView.ports(graph::PortGroup::Capture).empty()) {
            return false;
        }
        const graph::NodeRef exit = calledView.exit();
        return exit != graph::kNoNode && isEmptySequence(called, calledView, exit, depth + 1);
    }

    /// Whether the value asks the last element of a sequence the graph itself writes as empty: a
    /// last reader with no default applied to it. That read has no answer, so a reader that takes
    /// this arm when the state is absent is `last`: an empty stream is the fault `last` gives.
    bool asksLastOfAnEmptySequence(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref, int depth) {
        if (depth > 16 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             view.operatorOf(ref) == camel::core::constructedOperators().cast)) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() &&
                   asksLastOfAnEmptySequence(function, view, inputs.front(), depth + 1);
        }
        if (kind != graph::NodeKind::Oper && kind != graph::NodeKind::Func) {
            return false;
        }
        if (!view.inputs(ref, graph::PortGroup::Context).empty()) {
            return false;
        }
        camel::core::SequenceUse use = camel::core::SequenceUse::None;
        if (kind == graph::NodeKind::Oper) {
            use = camel::core::OperatorTable::instance().sequenceUseOf(view.operatorOf(ref));
        } else {
            const std::optional<std::uint64_t> callee = calleeIdentity(function, view, ref);
            if (!callee) {
                return false;
            }
            use = of(*callee);
        }
        if (use != camel::core::SequenceUse::Last) {
            return false;
        }
        const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
        return !norm.empty() && isEmptySequence(function, view, norm.front(), depth + 1);
    }

    /// Whether the value is the test of a last state being absent: `tag_is_null(state)`.
    bool isLastAbsentTest(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter, int depth) {
        if (depth > 32 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             view.operatorOf(ref) == camel::core::constructedOperators().cast)) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() &&
                   isLastAbsentTest(function, view, inputs.front(), parameter, depth + 1);
        }
        if (kind != graph::NodeKind::Oper) {
            return false;
        }
        camel::core::OperatorTable &table             = camel::core::OperatorTable::instance();
        const std::optional<camel::core::OperId> test = table.lookup(camel::core::uri::TagIsNull);
        const std::span<const graph::NodeRef> norm    = view.inputs(ref, graph::PortGroup::Normal);
        if (!test.has_value() || view.operatorOf(ref) != *test || norm.size() != 1) {
            return false;
        }
        return lastStateRead(function, view, norm.front(), parameter);
    }

    /// Whether the value reads the payload of a last state known to be present:
    /// `tag_null_value(state)`.
    bool isLastStatePayload(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter, int depth) {
        if (depth > 32 || ref == graph::kNoNode) {
            return false;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate ||
            (kind == graph::NodeKind::Oper &&
             view.operatorOf(ref) == camel::core::constructedOperators().cast)) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return !inputs.empty() &&
                   isLastStatePayload(function, view, inputs.front(), parameter, depth + 1);
        }
        if (kind != graph::NodeKind::Oper) {
            return false;
        }
        const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
        if (view.operatorOf(ref) != camel::core::oper::TagNullValue || norm.size() != 1) {
            return false;
        }
        return lastStateRead(function, view, norm.front(), parameter);
    }

    camel::core::SequenceUse answerOf(
        const Function &function, const graph::GraphView &view, graph::NodeRef ref,
        graph::NodeRef parameter, int depth) {
        if (depth > 64 || ref == graph::kNoNode) {
            return camel::core::SequenceUse::None;
        }
        const graph::NodeKind kind = view.kindOf(ref);
        if (kind == graph::NodeKind::Gate) {
            const std::span<const graph::NodeRef> inputs =
                view.inputs(ref, graph::PortGroup::Normal);
            return inputs.empty() ? camel::core::SequenceUse::None
                                  : answerOf(function, view, inputs.front(), parameter, depth + 1);
        }
        if (kind == graph::NodeKind::Oper) {
            const camel::core::OperId oper = view.operatorOf(ref);
            if (oper == camel::core::kNoOper) {
                return camel::core::SequenceUse::None;
            }
            camel::core::OperatorTable &table          = camel::core::OperatorTable::instance();
            const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
            const camel::core::SequenceUse use         = table.sequenceUseOf(oper);
            if (use != camel::core::SequenceUse::None && !norm.empty() &&
                fromParameter(function, view, norm.front(), parameter, 0)) {
                return use;
            }
            // The last element of a state a loop kept in a one-element array (`last` of the state
            // read): the last element the loop delivered. Only a last reader answers this way.
            if (use == camel::core::SequenceUse::Last && !norm.empty()) {
                const camel::core::SequenceUse answer =
                    elementArrayAnswerUse(function, view, norm.front(), parameter);
                if (answer != camel::core::SequenceUse::None) {
                    return answer;
                }
            }
            const std::optional<camel::core::OperId> indexArr =
                table.lookup(camel::core::uri::IndexArr);
            if (indexArr.has_value() && oper == *indexArr && norm.size() >= 2 &&
                fromParameter(function, view, norm[0], parameter, 0) &&
                isZeroIndex(view, norm[1])) {
                return camel::core::SequenceUse::First;
            }
            // The state a loop carried out of the sequence's elements, read as the compiler's
            // terminal: `access(ending(loop), 0)`, the loop an identity last loop over the
            // parameter. With the loop starting from the function's default (`with` parameter) the
            // answer is the last element or that default, the default-carrying `last_or`.
            if (view.shapeOf(ref) == camel::ops::OperShape::Access) {
                const graph::NodeRef lastLoop = lastStateLoop(function, view, ref, parameter, 0);
                if (lastLoop != graph::kNoNode) {
                    const std::vector<graph::NodeRef> withs = view.ports(graph::PortGroup::Context);
                    const std::span<const graph::NodeRef> loopIn =
                        view.inputs(lastLoop, graph::PortGroup::Normal);
                    if (withs.size() == 1 && loopIn.size() == 2 &&
                        fromParameter(function, view, loopIn[1], withs.front(), 0)) {
                        return camel::core::SequenceUse::LastOr;
                    }
                }
            }
            if (!norm.empty() && camel::ops::takesItsOperandAsItsType(view.shapeOf(ref))) {
                return answerOf(function, view, norm.front(), parameter, depth + 1);
            }
            return camel::core::SequenceUse::None;
        }
        if (kind == graph::NodeKind::Func) {
            const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
            if (norm.empty()) {
                return camel::core::SequenceUse::None;
            }
            const std::optional<std::uint64_t> callee = calleeIdentity(function, view, ref);
            const camel::core::SequenceUse use =
                callee ? of(*callee) : camel::core::SequenceUse::None;
            if (fromParameter(function, view, norm.front(), parameter, 0)) {
                return use;
            }
            // A last reader of the state a loop kept in a one-element array: the last element the
            // loop delivered (see elementArrayAnswerUse).
            if (use == camel::core::SequenceUse::Last) {
                return elementArrayAnswerUse(function, view, norm.front(), parameter);
            }
            return camel::core::SequenceUse::None;
        }
        if (kind == graph::NodeKind::Loop) {
            // The value a loop hands out is the state it carried: an identity last loop's value is
            // the last element read, or the function's default when the loop started from the
            // `with` parameter (`last_or`).
            if (!lastStateRead(function, view, ref, parameter)) {
                return camel::core::SequenceUse::None;
            }
            const std::vector<graph::NodeRef> withs = view.ports(graph::PortGroup::Context);
            const std::span<const graph::NodeRef> loopIn =
                view.inputs(ref, graph::PortGroup::Normal);
            if (withs.size() == 1 && loopIn.size() == 2 &&
                fromParameter(function, view, loopIn[1], withs.front(), 0)) {
                return camel::core::SequenceUse::LastOr;
            }
            return camel::core::SequenceUse::None;
        }
        if (kind == graph::NodeKind::Pick) {
            const std::span<const graph::NodeRef> norm = view.inputs(ref, graph::PortGroup::Normal);
            const std::span<const graph::NodeRef> arms = view.armResultsOf(ref);
            if (norm.size() < 2 || arms.size() != 2) {
                return camel::core::SequenceUse::None;
            }
            // The end of a carried state that may be absent: the condition tests the last state
            // the identity loop left, one arm reads that state's value, and the other arm answers
            // when the loop made no round. An absent arm that is a last read of an empty sequence
            // is the fault `last` gives; an absent arm that is the function's default is `last_or`.
            if (isLastAbsentTest(function, view, norm.front(), parameter, depth + 1)) {
                const bool firstPayload =
                    isLastStatePayload(function, view, arms[0], parameter, depth + 1);
                const bool secondPayload =
                    isLastStatePayload(function, view, arms[1], parameter, depth + 1);
                if (firstPayload != secondPayload) {
                    const graph::NodeRef absent = firstPayload ? arms[1] : arms[0];
                    if (!dependsOn(view, absent, parameter, 0)) {
                        if (asksLastOfAnEmptySequence(function, view, absent, 0)) {
                            return camel::core::SequenceUse::Last;
                        }
                        const std::vector<graph::NodeRef> withs =
                            view.ports(graph::PortGroup::Context);
                        if (withs.size() == 1 &&
                            fromParameter(function, view, absent, withs.front(), 0)) {
                            return camel::core::SequenceUse::LastOr;
                        }
                    }
                }
            }
            if (answerOf(function, view, norm.front(), parameter, depth + 1) !=
                camel::core::SequenceUse::Count) {
                return camel::core::SequenceUse::None;
            }
            const camel::core::SequenceUse first =
                answerOf(function, view, arms[0], parameter, depth + 1);
            const camel::core::SequenceUse second =
                answerOf(function, view, arms[1], parameter, depth + 1);
            const bool firstIndependent  = !dependsOn(view, arms[0], parameter, 0);
            const bool secondIndependent = !dependsOn(view, arms[1], parameter, 0);
            if (first == camel::core::SequenceUse::Last && secondIndependent) {
                return camel::core::SequenceUse::LastOr;
            }
            if (second == camel::core::SequenceUse::Last && firstIndependent) {
                return camel::core::SequenceUse::LastOr;
            }
            if (first == camel::core::SequenceUse::Count && secondIndependent) {
                return camel::core::SequenceUse::Count;
            }
            if (second == camel::core::SequenceUse::Count && firstIndependent) {
                return camel::core::SequenceUse::Count;
            }
            if (first == camel::core::SequenceUse::First && secondIndependent) {
                return camel::core::SequenceUse::First;
            }
            if (second == camel::core::SequenceUse::First && firstIndependent) {
                return camel::core::SequenceUse::First;
            }
            if (first != camel::core::SequenceUse::None && first == second) {
                return first;
            }
            return camel::core::SequenceUse::None;
        }
        return camel::core::SequenceUse::None;
    }
};

std::shared_ptr<ProgramState> buildState(
    Program &program, const GraphAccess &graphs, std::uint64_t root, KindId targetsKindId,
    KindId callsKindId, KindId sequenceUseKindId) {
    auto state           = std::make_shared<ProgramState>();
    state->root          = root;
    state->globalUnknown = program.globalUnknown;

    const Marks marks = buildMarks(program);

    std::unordered_map<std::uint64_t, Calls> calls;
    for (const auto &[identity, function] : program.functions) {
        Calls callFacts;
        callFacts.sites = knownSiteCount(program, identity);
        // A function no site names was settled as a possible unknown caller's callee (`forceTop`):
        // its parameters are at the top, and its callers are not all known either.
        callFacts.exact = !program.globalUnknown && !function.external && !function.unknownCalled &&
                          !function.forceTop;
        callFacts.recursive = recursiveFunction(program, identity);
        calls[identity]     = callFacts;
    }

    // Which question each function's answer asks of its first sequence parameter, from its graph.
    // A wrapper's answer is its callee's, so this is derived after the functions are known and
    // before the summaries that make a caller stale when a callee's answer moves.
    SequenceUseAnalysis sequenceUseAnalysis(program, graphs);
    for (const auto &[identity, function] : program.functions) {
        (void)function;
        state->sequenceUses[identity] = sequenceUseAnalysis.of(identity);
    }

    // The summary of a function: what its body holds as function values, and the calls it makes
    // and receives. A caller that read this function's answer is stale when this hash moves.
    for (const auto &[identity, function] : program.functions) {
        Hasher hasher;
        for (const auto &[node, targets] : function.targets) {
            hasher.add(static_cast<std::uint64_t>(node));
            hashTargets(hasher, targets);
        }
        for (const auto &[node, members] : function.members) {
            hasher.add(static_cast<std::uint64_t>(node));
            hashMemberTargets(hasher, members);
        }
        const Calls &callFacts = calls.at(identity);
        hasher.add(callFacts.sites);
        hasher.add(callFacts.exact);
        hasher.add(callFacts.recursive);
        hasher.add(function.external);
        hasher.add(function.unknownCalled);
        hasher.add(program.globalUnknown);
        hasher.add(static_cast<std::uint64_t>(state->sequenceUses.at(identity)));
        state->summaries[identity] = hasher.finish();
    }

    // The call structure: every call site and every function value it may run.
    {
        std::vector<Site> ordered = program.sites;
        std::sort(ordered.begin(), ordered.end(), [](const Site &left, const Site &right) {
            if (left.caller != right.caller) {
                return left.caller < right.caller;
            }
            if (left.node != right.node) {
                return left.node < right.node;
            }
            if (left.unknown != right.unknown) {
                return left.unknown < right.unknown;
            }
            return left.callees < right.callees;
        });
        Hasher hasher;
        for (const Site &site : ordered) {
            hasher.add(site.caller);
            hasher.add(static_cast<std::uint64_t>(site.node));
            hasher.add(site.unknown);
            hasher.add(static_cast<std::uint64_t>(site.callees.size()));
            for (const std::uint64_t callee : site.callees) {
                hasher.add(callee);
            }
        }
        for (const auto &[identity, function] : program.functions) {
            for (const auto &[node, targets] : function.targets) {
                hasher.add(identity);
                hasher.add(static_cast<std::uint64_t>(node));
                hashTargets(hasher, targets);
            }
            for (const auto &[node, members] : function.members) {
                hasher.add(identity);
                hasher.add(static_cast<std::uint64_t>(node));
                hashMemberTargets(hasher, members);
            }
        }
        hasher.add(program.globalUnknown);
        state->callStructure = hasher.finish();
    }

    for (const auto &[identity, function] : program.functions) {
        state->graphObjects[identity] = function.graph;
        state->versions[identity] =
            graphs.version && function.graph != nullptr ? graphs.version(*function.graph) : 0;
        std::unordered_set<NodeId> nodes;
        for (const graph::NodeRef ref : function.nodes) {
            nodes.insert(static_cast<NodeId>(ref));
        }
        state->nodes[identity] = std::move(nodes);
        state->calls[identity] = calls.at(identity);
        state->targets[identity] =
            std::unordered_map<NodeId, Targets>(function.targets.begin(), function.targets.end());
        if (function.external || function.unknownCalled) {
            state->unknownCallers.insert(identity);
        }
        if (program.globalUnknown) {
            state->unknownCallers.insert(identity);
        }

        // The stamp of every fact anchored on this function: the call structure and the summaries
        // of this function, its callers and its callees. A caller of this function read the value
        // this function hands back; a callee's summary is read through its exit.
        std::vector<std::uint64_t> functions;
        functions.push_back(identity);
        functions.insert(
            functions.end(),
            marks.callers.at(identity).begin(),
            marks.callers.at(identity).end());
        functions.insert(
            functions.end(),
            marks.callees.at(identity).begin(),
            marks.callees.at(identity).end());
        std::sort(functions.begin(), functions.end());
        functions.erase(std::unique(functions.begin(), functions.end()), functions.end());
        Reads reads;
        reads.callDependent = true;
        reads.callStructure = state->callStructure;
        for (const std::uint64_t named : functions) {
            reads.summaries.push_back(SummaryRead{named, state->summaries.at(named)});
        }
        reads.summaries.erase(
            std::unique(
                reads.summaries.begin(),
                reads.summaries.end(),
                [](const SummaryRead &left, const SummaryRead &right) {
                    return left.graph == right.graph;
                }),
            reads.summaries.end());
        state->functionReads[identity] = std::move(reads);
        const ProgramValueKey sequenceKey{sequenceUseKindId, identity, kWholeGraph};
        state->values[sequenceKey] =
            std::make_shared<const camel::core::SequenceUse>(state->sequenceUses.at(identity));
        state->valueReads[sequenceKey] = state->functionReads.at(identity);

        for (const auto &[node, targets] : function.targets) {
            const ProgramValueKey key{targetsKindId, identity, node};
            state->values[key] = std::make_shared<const Targets>(targets);
        }
        const ProgramValueKey key{callsKindId, identity, kWholeGraph};
        state->values[key] = std::make_shared<const Calls>(calls.at(identity));
    }

    for (const Site &site : program.sites) {
        state->sites.push_back(
            ProgramCallSite{
                site.caller,
                static_cast<NodeId>(site.node),
                site.callees,
                site.unknown});
    }

    // The value facts of the scope (shape and constant) are solved once the call structure stands:
    // their joins read the sites and function values the rounds above settled.
    solveValues(program, graphs, *state);
    return state;
}

std::shared_ptr<ProgramState> solveProgram(
    const GraphAccess &graphs, const graph::Graph &root,
    std::span<const graph::Graph *> externalEntries) {
    Program program;
    const std::uint64_t rootIdentity = knowGraph(program, graphs, &root);
    if (rootIdentity == 0) {
        return nullptr;
    }
    addFunction(program, graphs, rootIdentity);
    if (program.functions.contains(rootIdentity)) {
        program.functions.at(rootIdentity).external = true;
    }
    for (const graph::Graph *entry : externalEntries) {
        if (entry == nullptr || entry == &root) {
            continue;
        }
        const std::uint64_t identity = knowGraph(program, graphs, entry);
        if (identity == 0) {
            continue;
        }
        addFunction(program, graphs, identity);
        if (program.functions.contains(identity)) {
            program.functions.at(identity).external = true;
        }
    }

    runFixedPoint(program, graphs);

    // A function no call site names and no unknown caller reaches: this scope is not its only
    // caller, so its parameters are unknown. Settling that can make more values unknown, so the
    // fixed point runs again until no function is left without a caller.
    for (int round = 0; round < 100000; ++round) {
        bool settled = false;
        for (auto &[identity, function] : program.functions) {
            if (function.forceTop || function.external || function.unknownCalled ||
                program.globalUnknown) {
                continue;
            }
            if (knownSiteCount(program, identity) == 0) {
                function.forceTop = true;
                settled           = true;
            }
        }
        if (!settled) {
            break;
        }
        runFixedPoint(program, graphs);
    }

    return buildState(program, graphs, rootIdentity, targetsKind(), callsKind(), sequenceUseKind());
}

} // namespace

// ---- the store's program scope ---------------------------------------------------------------

ProgramScope Store::beginProgramScope(
    const graph::Graph &root, std::span<const graph::Graph *> externalEntries) {
    std::lock_guard<std::mutex> solveLock(programMutex_);
    if (!graphs_.view || graphs_.view(root) == nullptr) {
        return {};
    }
    const std::uint64_t rootIdentity = graphs_.identity ? graphs_.identity(root) : 0;
    if (rootIdentity == 0) {
        return {};
    }
    std::shared_ptr<ProgramState> state;
    if (externalEntries.empty()) {
        // The default scope is solved once per graph: a read outside a scope, or a second scope
        // over the same root, uses the solve that is still fresh.
        std::lock_guard<std::mutex> lock(mutex_);
        const auto solved = programs_.find(rootIdentity);
        if (solved != programs_.end() && solved->second && solved->second->root == rootIdentity &&
            solved->second->fresh(graphs_)) {
            state = solved->second;
        }
    }
    if (!state) {
        state = solveProgram(graphs_, root, externalEntries);
    }
    if (!state) {
        return {};
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        // The scope that was solved before for this root is replaced whole: what the new solve
        // does not hold (a node that ceased to be a function value, a function that is no longer
        // reached) must not be answered from the old scope. The rows that scope installed are the
        // ones kept for the root in `installedKeys_`, so those -- and only those -- are the rows
        // replaced here; reading every row of the store for each call made a call pay for the
        // size of the store.
        std::unordered_set<Key, KeyHash> installed;
        if (const auto old = installedKeys_.find(state->root); old != installedKeys_.end()) {
            for (const Key &rowKey : old->second) {
                const auto row = entries_.find(rowKey);
                if (row == entries_.end() || row->second.empty() ||
                    row->second[0].programRoot != state->root) {
                    continue;
                }
                for (const Entry &entry : row->second) {
                    clearSlotsOfLocked(rowKey.kind, entry);
                }
                entries_.erase(row);
            }
        }

        for (const auto &[key, value] : state->values) {
            const auto graph = state->graphObjects.find(key.graph);
            if (graph == state->graphObjects.end() || graph->second == nullptr) {
                continue;
            }
            const Anchor anchor{graph->second, key.node};
            const std::span<const Anchor> anchors(&anchor, 1);

            const std::uint64_t revision = graphs_.version ? graphs_.version(*graph->second) : 0;

            Entry entry;
            entry.anchors         = {anchor};
            entry.value           = value;
            entry.versions        = {VersionMark{key.graph, revision}};
            const auto valueReads = state->valueReads.find(key);
            entry.reads           = valueReads != state->valueReads.end()
                                        ? valueReads->second
                                        : state->functionReads.at(key.graph);
            entry.epoch           = 0;
            entry.target          = 0;
            entry.programRoot     = state->root;
            entry.readsCovered    = true;

            const Key rowKey{key.kind, key.graph, anchor.node};
            Entry *slot  = nullptr;
            auto &bucket = entries_[rowKey];
            for (auto &existing : bucket) {
                if (existing.anchors.size() == 1 && existing.anchors[0].node == anchor.node &&
                    existing.anchors[0].graph == anchor.graph) {
                    slot = &existing;
                    break;
                }
            }
            if (slot != nullptr) {
                *slot = std::move(entry);
                publishProgramSlot(key.kind, slot->anchors, slot->value.get());
            } else {
                bucket.push_back(std::move(entry));
                publishProgramSlot(key.kind, bucket.back().anchors, bucket.back().value.get());
            }
            named_[anchor.graph].insert(rowKey);
            installed.insert(rowKey);
            counts_.puts++;
        }
        programs_[state->root]      = state;
        installedKeys_[state->root] = std::move(installed);
        // Rows kept for roots that are never solved again are dropped once the table has grown
        // well past the live scopes. A root is kept only while some row still holds one of its
        // entries (the install above is the only place those entries are made, and a row taken by
        // another root's entry is not this root's). The threshold doubles after each sweep, so a
        // sweep is paid for by the growth that triggered it.
        if (installedKeys_.size() >= installedKeysSweepAt_) {
            for (auto it = installedKeys_.begin(); it != installedKeys_.end();) {
                bool holdsEntry = false;
                for (const Key &rowKey : it->second) {
                    const auto row = entries_.find(rowKey);
                    if (row != entries_.end() && !row->second.empty() &&
                        row->second[0].programRoot == it->first) {
                        holdsEntry = true;
                        break;
                    }
                }
                it = holdsEntry ? std::next(it) : installedKeys_.erase(it);
            }
            installedKeysSweepAt_ =
                installedKeys_.size() * 2 > 1024 ? installedKeys_.size() * 2 : 1024;
        }
    }

    programPins().push_back(ProgramPin{this, state});
    return ProgramScope(std::move(state), this, graphs_.identity);
}

void Store::endProgramScope(ProgramScope &scope) {
    auto &pins = programPins();
    for (auto it = pins.rbegin(); it != pins.rend(); ++it) {
        if (it->store == this && it->state == scope.state_) {
            pins.erase(std::next(it).base());
            return;
        }
    }
}

void Store::invalidateProgramsLocked() {
    for (auto &[root, state] : programs_) {
        (void)root;
        if (state) {
            state->dead = true;
        }
    }
    programs_.clear();
}

void Store::invalidateProgramsOfLocked(std::uint64_t identity) {
    for (auto it = programs_.begin(); it != programs_.end();) {
        if (it->second && it->second->covers(identity)) {
            it->second->dead = true;
            it               = programs_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace camel::facts