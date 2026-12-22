// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The table of node kinds: what each kind is made of, written once, and the reader that hands a
 * node's inputs out by that declaration.
 *
 * A node's data inputs are two runs, the *normal* run and the *context* (`with`) run
 * (`PortGroup::Normal` and `PortGroup::Context` of the view). What a position in a run means
 * depends on the kind: the callee of a CALL is the first context input, the selector of a PICK is
 * the first normal input, the iterable of a LOOP is the first normal input when its form iterates.
 * Every reader used to know these positions for itself.
 *
 * This table declares them as *port groups*. A kind lists, per run and in order, the groups its
 * inputs fall into: a group has a name, a count (a fixed number, or the rest of the run) and
 * sometimes a condition for being there at all. A reader asks for a group by name and gets the
 * span; it does not count.
 *
 *     const auto callee = portsOf(view, call, PortGroupId::Callee);   // one input, or none
 *
 * The table is stated in the kinds of the view (`NodeKind`), which is the one reading of a graph
 * that frozen graphs and drafts share; a stored kind that is not a view kind reaches it through
 * the adapter only.
 *
 * Two rules keep a group's start a constant offset: inside a run the groups with a fixed count
 * come before the one group that takes "the rest", which is last; and a group that is only there
 * under a condition (the iterable of a loop that does not iterate is absent) is decided from one
 * `PortShape`, so no reader decides it twice. For a kind without conditional groups the start of
 * every group is a compile-time constant (`portRangeOf` is `constexpr`).
 */

#pragma once

#include "camel/graph/graph_view.h"
#include "camel/graph/stored_kinds.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

namespace camel::graph {

/// The names of port groups. A name is meaningful together with a kind: `Args` of an OPER is the
/// operands of the operator, of a CALL the arguments of the call.
enum class PortGroupId : uint8_t {
    /// The ordinary arguments of an OPER, FUNC or CALL.
    Args,
    /// The `with` arguments (for a FUNC also the captured values) of an OPER, FUNC or CALL.
    ContextArgs,
    /// The function value a CALL calls.
    Callee,
    /// What a PICK chooses by: a bool, or the value a `match` is matched against.
    Selector,
    /// The value each arm of a PICK hands it, in the arms' order: the branch's value is the one of
    /// the arm taken.
    ArmResults,
    /// The values the cases of a `match` compare with, in the order they are written.
    CaseValues,
    /// The collection a For or ForWhile loop walks.
    Iterable,
    /// The first values of a loop's state.
    InitialState,
    /// What the loop body hands on.
    BodyResult,
    /// What the loop condition gives (absent for a For loop).
    CondResult,
    /// The port the rounds of a loop are counted in.
    RoundPort,
    /// The collections an EACH walks.
    Spaces,
    /// What the regions of an EACH yield for a round.
    RoundResults,
    /// The value a GATE hands on.
    Value,
    /// The writes a region's exit GATE reads after its value.
    RegionWrites,
};

/// The facts of a node the presence of a group depends on. Read once per node.
struct PortShape {
    /// The node is a loop whose form walks a collection.
    bool iterable = false;
    /// The node is a loop whose form has a condition.
    bool condition = false;

    static constexpr PortShape ofLoop(camel::core::LoopKind kind) {
        return PortShape{camel::core::loopHasIterable(kind), camel::core::loopHasCondition(kind)};
    }
};

/// When a group is part of a node.
enum class PortPresence : uint8_t {
    Always,
    IfIterable,
    IfCondition,
};

/// "The rest of the run" as a count.
inline constexpr uint8_t kPortRest = 0xFF;

struct PortGroupDecl {
    PortGroupId id;
    /// The run the group lies in: `PortGroup::Normal` or `PortGroup::Context`.
    PortGroup run;
    /// How many inputs the group has, or `kPortRest`.
    uint8_t count;
    PortPresence presence = PortPresence::Always;
};

inline constexpr size_t kMaxPortGroups = 6;

/// A region a node of the kind owns, and whether it owns many of that kind, read in the order of
/// the region's own index: one per arm of a PICK, or one condition and one key region per source of
/// a keyed EACH. Every other region a structural node owns is at most one.
struct RegionOwned {
    RegionKind kind;
    bool perArm = false;
};

/// What the table says about one kind.
struct NodeKindInfo {
    /// A node of this kind owns regions (PICK, LOOP, EACH): it stands for them on the outside.
    bool ownsRegions   = false;
    /// The letter a reading prints for this kind on one line (`consistency.cpp`).
    char letter        = '?';
    uint8_t groupCount = 0;
    std::array<PortGroupDecl, kMaxPortGroups> groups{};
    uint8_t regionCount = 0;
    // A LOOP owns a condition, a filter and a body; an EACH a condition and a body; a PICK its
    // arms.
    std::array<RegionOwned, 3> regions{};

    /// The declared groups, in run order.
    constexpr std::span<const PortGroupDecl> declared() const {
        return std::span<const PortGroupDecl>(groups.data(), groupCount);
    }

    /// The regions the kind owns, in the order a reader of them reads them: the condition of a loop
    /// or a repetition before its body, the arms of a branch by index.
    constexpr std::span<const RegionOwned> ownedRegions() const {
        return std::span<const RegionOwned>(regions.data(), regionCount);
    }
};

namespace detail {

constexpr NodeKindInfo makeInfo(
    bool ownsRegions, char letter, std::initializer_list<PortGroupDecl> groups,
    std::initializer_list<RegionOwned> regions = {}) {
    NodeKindInfo info;
    info.ownsRegions = ownsRegions;
    info.letter      = letter;
    for (const PortGroupDecl &decl : groups) {
        info.groups[info.groupCount++] = decl;
    }
    for (const RegionOwned &decl : regions) {
        info.regions[info.regionCount++] = decl;
    }
    return info;
}

constexpr bool groupIsThere(const PortGroupDecl &decl, PortShape shape) {
    return decl.presence == PortPresence::Always ||
           (decl.presence == PortPresence::IfIterable && shape.iterable) ||
           (decl.presence == PortPresence::IfCondition && shape.condition);
}

} // namespace detail

/// The declaration of `kind`. A kind with no inputs (DATA, PORT, BIND) has no groups.
constexpr NodeKindInfo kindInfo(NodeKind kind) {
    using detail::makeInfo;
    constexpr PortGroup N = PortGroup::Normal;
    constexpr PortGroup C = PortGroup::Context;
    switch (kind) {
    case NodeKind::Data:
        return makeInfo(false, 'D', {});
    case NodeKind::Port:
        return makeInfo(false, 'P', {});
    case NodeKind::Bind:
        return makeInfo(false, 'N', {});
    case NodeKind::Oper:
        return makeInfo(
            false,
            'O',
            {{PortGroupId::Args, N, kPortRest}, {PortGroupId::ContextArgs, C, kPortRest}});
    case NodeKind::Func:
        return makeInfo(
            false,
            'U',
            {{PortGroupId::Args, N, kPortRest}, {PortGroupId::ContextArgs, C, kPortRest}});
    case NodeKind::Call:
        return makeInfo(
            false,
            'L',
            {{PortGroupId::Args, N, kPortRest},
             {PortGroupId::Callee, C, 1},
             {PortGroupId::ContextArgs, C, kPortRest}});
    case NodeKind::Pick:
        return makeInfo(
            true,
            'B',
            {{PortGroupId::Selector, N, 1},
             {PortGroupId::ArmResults, N, kPortRest},
             {PortGroupId::CaseValues, C, kPortRest}},
            {{RegionKind::Arm, true}});
    case NodeKind::Loop:
        return makeInfo(
            true,
            'W',
            {{PortGroupId::Iterable, N, 1, PortPresence::IfIterable},
             {PortGroupId::InitialState, N, kPortRest},
             {PortGroupId::BodyResult, C, 1},
             {PortGroupId::CondResult, C, 1, PortPresence::IfCondition},
             {PortGroupId::RoundPort, C, 1}},
            {{RegionKind::LoopCond}, {RegionKind::LoopFilter}, {RegionKind::LoopBody}});
    case NodeKind::Each:
        return makeInfo(
            true,
            'E',
            {{PortGroupId::Spaces, N, kPortRest}, {PortGroupId::RoundResults, C, kPortRest}},
            // A keyed EACH owns one condition and one key region per source, in source order:
            // their region index is that order, so a reader sees them by index like a PICK's arms.
            {{RegionKind::EachCond, true}, {RegionKind::EachBody}, {RegionKind::EachKey, true}});
    case NodeKind::Join:
        // A join has no input of its own: every value its segments read is named by the segment
        // regions, and what they read from outside is what the recipe captures.
        return makeInfo(true, 'J', {}, {{RegionKind::JoinSegment, true}});
    case NodeKind::Gate:
        return makeInfo(
            false,
            'G',
            {{PortGroupId::Value, N, 1}, {PortGroupId::RegionWrites, N, kPortRest}});
    }
    return makeInfo(false, '?', {});
}

/// A kind a graph can hold, in one row: the number the payload stores
/// (`camel/graph/node_kind.h`), the kind the view gives it, the word a reading prints for it, and
/// the name the language's `NodeKind` gives it.
///
/// The rows are in the order the language lists `NodeKind`'s variants, so a row's position is the
/// number a program sees (`graph.kind`); a stored number is a byte of the graph's format and never
/// moves with it. This row is where a kind is described once: the words `stored_kind_name.h` hands
/// out and the variants `nodekind.cpp` builds both read it, so a new kind takes one row here, one
/// value of `GCNodeKind` and one of `NodeKind`.
struct StoredKindPair {
    camel::runtime::GCNodeKind stored;
    NodeKind view;
    /// The word a reading prints for the kind ("DATA").
    std::string_view word;
    /// The variant's name in the language ("Data"), as `camel.graph.NodeKind` shows it.
    std::string_view camelName;
};

inline constexpr StoredKindPair kStoredKinds[] = {
    {camel::runtime::GCNodeKind::Data, NodeKind::Data, "DATA", "Data"},
    {camel::runtime::GCNodeKind::Port, NodeKind::Port, "PORT", "Port"},
    {camel::runtime::GCNodeKind::Bind, NodeKind::Bind, "BIND", "Bind"},
    {camel::runtime::GCNodeKind::Pick, NodeKind::Pick, "PICK", "Pick"},
    {camel::runtime::GCNodeKind::Call, NodeKind::Call, "CALL", "Call"},
    {camel::runtime::GCNodeKind::Func, NodeKind::Func, "FUNC", "Func"},
    {camel::runtime::GCNodeKind::Oper, NodeKind::Oper, "OPER", "Oper"},
    {camel::runtime::GCNodeKind::Gate, NodeKind::Gate, "GATE", "Gate"},
    {camel::runtime::GCNodeKind::Loop, NodeKind::Loop, "LOOP", "Loop"},
    {camel::runtime::GCNodeKind::Each, NodeKind::Each, "EACH", "Each"},
    {camel::runtime::GCNodeKind::Join, NodeKind::Join, "JOIN", "Join"},
};

/// The view's kind of a stored one. A removed place (`Dead`) holds no kind and is asked about only
/// by a reader that has already decided it is not a node of the view; it answers `Data`, as the
/// adapters did before the table held this correspondence.
inline constexpr NodeKind viewKindOf(camel::runtime::GCNodeKind stored) {
    for (const StoredKindPair &pair : kStoredKinds) {
        if (pair.stored == stored) {
            return pair.view;
        }
    }
    return NodeKind::Data;
}

/// The stored kind of a view's kind. Every view kind has one row; a view kind no row names is not
/// a node of the view and answers `Dead`.
inline constexpr camel::runtime::GCNodeKind storedKindOf(NodeKind view) {
    for (const StoredKindPair &pair : kStoredKinds) {
        if (pair.view == view) {
            return pair.stored;
        }
    }
    return camel::runtime::GCNodeKind::Dead;
}

/// Where a group lies: in which run, the first input of the group counted from the start of that
/// run, and how many it has. `present` is false for a group the kind does not declare or that is
/// absent under the node's `PortShape`; the count is then 0.
struct PortRange {
    PortGroup run = PortGroup::Normal;
    size_t first  = 0;
    size_t count  = 0;
    bool present  = false;
};

/// The range of `group` in a node of `kind` whose two runs hold `normCount` and `withCount`
/// inputs. The rest group of a run takes what the fixed groups leave.
constexpr PortRange
portRangeOf(NodeKind kind, PortGroupId group, size_t normCount, size_t withCount, PortShape shape) {
    const NodeKindInfo info = kindInfo(kind);
    PortRange result;
    for (const PortGroup run : {PortGroup::Normal, PortGroup::Context}) {
        const size_t runLength = run == PortGroup::Normal ? normCount : withCount;
        size_t fixedTotal      = 0;
        for (const PortGroupDecl &decl : info.declared()) {
            if (decl.run == run && detail::groupIsThere(decl, shape) && decl.count != kPortRest) {
                fixedTotal += decl.count;
            }
        }
        size_t at = 0;
        for (const PortGroupDecl &decl : info.declared()) {
            if (decl.run != run || !detail::groupIsThere(decl, shape)) {
                continue;
            }
            const size_t count = decl.count != kPortRest
                                     ? decl.count
                                     : (runLength > fixedTotal ? runLength - fixedTotal : 0);
            if (decl.id == group) {
                result.run     = run;
                result.first   = at;
                result.count   = count;
                result.present = true;
                return result;
            }
            at += count;
        }
    }
    return result;
}

/// The group `group` of the two runs `norm` and `with` of a node of `kind`.
inline std::span<const NodeRef> portsIn(
    NodeKind kind, PortGroupId group, std::span<const NodeRef> norm, std::span<const NodeRef> with,
    PortShape shape = {}) {
    const PortRange range = portRangeOf(kind, group, norm.size(), with.size(), shape);
    if (!range.present) {
        return {};
    }
    const std::span<const NodeRef> run = range.run == PortGroup::Normal ? norm : with;
    return run.subspan(range.first, range.count);
}

/// The group `group` of node `ref` of `view`: a span of the node's stored run, in the run's order;
/// empty for a node the view does not have, a kind that does not declare the group, or a group
/// absent under the node's form.
inline std::span<const NodeRef> portsOf(const GraphView &view, NodeRef ref, PortGroupId group) {
    if (!view.contains(ref)) {
        return {};
    }
    const NodeKind kind = view.kindOf(ref);
    const PortShape shape =
        kind == NodeKind::Loop ? PortShape::ofLoop(view.loopFormOf(ref).kind) : PortShape{};
    return portsIn(
        kind,
        group,
        view.inputs(ref, PortGroup::Normal),
        view.inputs(ref, PortGroup::Context),
        shape);
}

/// The letter a reading prints for `kind` (`consistency.cpp`): one per kind, so a graph's kinds
/// print on one line without a table of words wherever the reading stands.
constexpr char kindLetter(NodeKind kind) { return kindInfo(kind).letter; }

/// The regions node `ref` of `view` owns, in the order a reader reads them: the arms of a branch by
/// their index, the condition of a loop or a repetition before its body. Stated once for both
/// representations: the view's region list answers who owns a region, and the table says which
/// kinds of region a node of each kind owns.
inline std::vector<RegionId> regionsOwnedBy(const GraphView &view, NodeRef ref) {
    std::vector<RegionId> owned;
    if (!view.contains(ref)) {
        return owned;
    }
    const NodeKindInfo info   = kindInfo(view.kindOf(ref));
    const std::uint32_t count = view.regionCount();
    for (const RegionOwned &decl : info.ownedRegions()) {
        if (decl.perArm) {
            std::vector<std::pair<std::uint32_t, RegionId>> arms;
            for (RegionId id = 1; id < count; ++id) {
                const RegionRecord record = view.region(id);
                if (record.owner == ref && record.kind == decl.kind) {
                    arms.emplace_back(record.index, id);
                }
            }
            std::sort(arms.begin(), arms.end());
            for (const auto &[index, id] : arms) {
                (void)index;
                owned.push_back(id);
            }
            continue;
        }
        for (RegionId id = 1; id < count; ++id) {
            const RegionRecord record = view.region(id);
            if (record.owner == ref && record.kind == decl.kind) {
                owned.push_back(id);
                break;
            }
        }
    }
    return owned;
}

} // namespace camel::graph
