// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime graph draft model.
 *
 * `GCGraph` is the immutable execution layout. `GraphDraft` is the editable
 * decode form used by
 * runtime rewrites. The draft intentionally keeps node-
 * centric adjacency and stable node
 * ids so passes can mutate the graph
 * without invalidating external node pointers.
 * The draft
 * node header stays structurally close to `GCNode`, but the storage model is different:
 * - one draft node owns its payload bytes and all six adjacency lists
 * - the node header address
 * is stable for the lifetime of the draft
 * - payload bytes and adjacency arrays live in a tail
 * block that may be
 *   replaced internally without moving the node header
 * - both node headers
 * and tail blocks come from slab-backed arenas with
 *   oversize fallback blocks
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/oper_shape.h"
#include "camel/core/operator.h"
#include "camel/core/resource_types.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_flags.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/node_ref.h"
#include "camel/runtime/program_fwd.h"
#include "camel/utils/assert.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

class GraphTransaction;

/// The kinds of edge a node can have (docs/design/evaluation/evaluation.cn.md section 2):
/// **Data** -- the value of the node comes from the port (one kind: the ports of a node are one
/// ordered list and each carries a role, `PortRole`, declared with the frozen graph, so that a
/// pass that does not care about the role sees one input list and a pass that does sees which port
/// is the context one); **Sync** -- the statement written before it in the same `sync` block, which
/// is thereby *used* (liveness follows a sync edge as it follows a data port); **Order** -- only
/// orders: when both run the predecessor runs first, and nothing travels along it (the
/// same-resource order between two effects and the order between two writes of one `var`).
///
enum class DraftEdgeKind : uint8_t {
    Data,
    Sync,
    Order,
};

/// Where an edge is stored in a node's tail, in the order the tail holds them:
/// `[payload][normal ports][context ports][order inputs][sync inputs]`. The data
/// ports are one list, stored as its two role runs, which is also how the frozen graph stores
/// them (GCNode::inBegin .. GCNode::withBegin .. the end of the data inputs); the sync run comes
/// last so that adding it moved no run that was there before.
enum class DraftEdgeSlot : uint8_t {
    NormalPorts,
    ContextPorts,
    Order,
    Sync,
};
/// How many storage slots a node has: the lists of users and the saved copies of them have one
/// entry per slot, and a loop over them runs to this.
inline constexpr size_t kDraftEdgeSlotCount = 4;

/// The storage slot of a `(kind, role)` pair; Data is the only kind with two slots.
inline DraftEdgeSlot edgeSlotOf(DraftEdgeKind kind, PortRole role = PortRole::Normal) {
    switch (kind) {
    case DraftEdgeKind::Data:
        return role == PortRole::Context ? DraftEdgeSlot::ContextPorts : DraftEdgeSlot::NormalPorts;
    case DraftEdgeKind::Sync:
        return DraftEdgeSlot::Sync;
    case DraftEdgeKind::Order:
        return DraftEdgeSlot::Order;
    }
    return DraftEdgeSlot::NormalPorts;
}


enum class DraftNodeStorageClass : uint8_t {
    Slab64,
    Slab96,
    Slab128,
    Oversize,
};

struct DraftNodeHeader {
    class GraphDraft *owner           = nullptr;
    gc_node_ref_t selfId              = kInvalidNodeRef;
    gc_slot_idx_t dataIndex           = 0;
    uint32_t payloadBytes             = 0;
    uint32_t capacityBytes            = 0;
    camel::core::type::Type *dataType = nullptr;

    gc_cnt_t normInputCount = 0;
    gc_cnt_t withInputCount = 0;
    /// Order inputs (DraftEdgeKind::Order): predecessors that only order. Stored after the data
    /// ports in the tail.
    gc_cnt_t orderInputCount = 0;
    /// Sync inputs (DraftEdgeKind::Sync): the statement written before this one in the same
    /// `sync` block, whose "used" reaches this node. Stored last in the tail, after the order
    /// run, so that adding them moved no existing offset either.
    gc_cnt_t syncInputCount = 0;

    GCNodeKind kind      = GCNodeKind::Data;
    uint8_t runtimeFlags = 0;
    DraftNodeStorageClass storageCls = DraftNodeStorageClass::Slab64;
    // The numeric permissions the program granted to the node with the standard permission
    // tags (camel/core/operator_semantics.h, PermissionMask; design principles 8.5), 0 when none.
    // Graph content, not a derived fact: rewrites keep it as they keep the origin (a node that
    // replaces another inherits it, inlined and cloned nodes keep their own), and the encoder
    // writes it to the frozen graph's permission column (GCGraph::nodePermissions).
    camel::core::sem::PermissionMask permissions = 0;
    // The node's attributes (camel/core/node_attrs.h, AttrSetId), 0 when none. Graph content,
    // kept by rewrites like the permissions above; the encoder writes it to the frozen graph's
    // attribute column (GCGraph::nodeAttrs).
    uint32_t attrs = 0;
    // The source name of the value the node holds (`let x`, `var x`; camel::core::SymId), 0 when
    // the value has none. This is debug metadata, not graph content: it stays out of the frozen
    // graph's columns and out of the canonical document, and the encoder keeps it in the graph's
    // cold debug record (GCGraph::nodeName). A rewrite keeps it like the origin unless the init
    // gives the node another name.
    uint32_t name = 0;
    // Source origin (camel::source::origin_id_t) of the node, 0 when unknown. Rewrites keep it:
    // a node that replaces another inherits its origin, inlined nodes keep the callee's.
    uint64_t origin = 0;
    // The region the node is in (GCRegion; 0 for the body of the function). Moved with the node
    // by rewrites that keep it in place; a node a rewrite adds is in the region it names.
    uint32_t region = 0;
    constexpr size_t usedBytes() const {
        return static_cast<size_t>(payloadBytes) +
               (static_cast<size_t>(normInputCount) + static_cast<size_t>(withInputCount) +
                static_cast<size_t>(orderInputCount) + static_cast<size_t>(syncInputCount)) *
                   sizeof(gc_node_ref_t);
    }
};

struct DraftNode {
    DraftNodeHeader header;
    std::byte *tail = nullptr;
};

struct DraftNodeInit {
    gc_slot_idx_t dataIndex                      = 0;
    camel::core::type::Type *dataType            = nullptr;
    GCNodeKind kind                              = GCNodeKind::Data;
    uint8_t runtimeFlags                         = 0;
    uint64_t origin                              = 0;
    camel::core::sem::PermissionMask permissions = 0; // see DraftNodeHeader::permissions
    uint32_t attrs                               = 0; // see DraftNodeHeader::attrs
    uint32_t region = 0; // see DraftNodeHeader::region; 0 on a rewrite: kept
    uint32_t name   = 0; // see DraftNodeHeader::name; 0 on a rewrite: kept
    std::span<const std::byte> payload{};
    /// The ports of the one data edge kind, by role (the normal ports, then the context ports).
    std::span<const gc_node_ref_t> normInputs{};
    std::span<const gc_node_ref_t> withInputs{};
    std::span<const gc_node_ref_t> orderInputs{};
    /// The statement written before this node in the same `sync` block (DraftEdgeKind::Sync).
    std::span<const gc_node_ref_t> syncInputs{};
};

class DraftNodeView {
  public:
    static std::span<std::byte> payload(DraftNode *node);
    static std::span<const std::byte> payload(const DraftNode *node);

    static std::span<gc_node_ref_t> normInputs(DraftNode *node);
    static std::span<const gc_node_ref_t> normInputs(const DraftNode *node);
    static std::span<gc_node_ref_t> withInputs(DraftNode *node);
    static std::span<const gc_node_ref_t> withInputs(const DraftNode *node);
    static std::span<gc_node_ref_t> orderInputs(DraftNode *node);
    static std::span<const gc_node_ref_t> orderInputs(const DraftNode *node);
    static std::span<gc_node_ref_t> syncInputs(DraftNode *node);
    static std::span<const gc_node_ref_t> syncInputs(const DraftNode *node);

    template <typename Body> static Body *payloadAs(DraftNode *node) {
        auto bytes = payload(node);
        ASSERT(bytes.size() >= sizeof(Body), "Draft payload is smaller than requested body.");
        return reinterpret_cast<Body *>(bytes.data());
    }

    template <typename Body> static const Body *payloadAs(const DraftNode *node) {
        auto bytes = payload(node);
        ASSERT(bytes.size() >= sizeof(Body), "Draft payload is smaller than requested body.");
        return reinterpret_cast<const Body *>(bytes.data());
    }
};

class DraftNodePool {
  public:
    DraftNodePool() = default;
    ~DraftNodePool();

    DraftNodePool(const DraftNodePool &)            = delete;
    DraftNodePool &operator=(const DraftNodePool &) = delete;

    DraftNode *allocNode();
    std::byte *allocTail(size_t tailBytes, DraftNodeStorageClass *storageClass = nullptr);
    void clear();

  private:
    struct SlabArena {
        size_t blockBytes = 0;
        size_t cursor     = 0;
        std::vector<std::unique_ptr<std::byte[]>> pages;
    };

    static constexpr size_t kPageBytes = 4096;

    static size_t capacityForStorageClass(DraftNodeStorageClass storageClass);
    static DraftNodeStorageClass classify(size_t tailBytes);
    std::byte *allocFromArena(SlabArena &arena);

    SlabArena nodeArena_{sizeof(DraftNode), 0, {}};
    SlabArena slab64_{64, 0, {}};
    SlabArena slab96_{96, 0, {}};
    SlabArena slab128_{128, 0, {}};
    std::vector<void *> oversizeBlocks_;
};

/// The nodes that read a node, by edge group. A user appears once per group however often it
/// reads the node. Kept apart from the node's storage so that adding a user costs the user alone.
///
/// Order: users are listed in the order they were linked. A list that has grown past
/// kIndexedUsers also has an index from user to place, so that a user is found, added and
/// removed at constant cost; there, removing a user moves the last one into its place. The
/// order is a function of the sequence of edits alone, so equal edits give equal lists.
struct DraftUserLists {
    static constexpr size_t kIndexedUsers = 32;

    std::vector<gc_node_ref_t> norm;
    std::vector<gc_node_ref_t> with;
    std::vector<gc_node_ref_t> order;
    std::vector<gc_node_ref_t> sync;
    std::unique_ptr<std::unordered_map<gc_node_ref_t, uint32_t>> places[4];

    std::vector<gc_node_ref_t> &of(DraftEdgeSlot slot) {
        switch (slot) {
        case DraftEdgeSlot::NormalPorts:
            return norm;
        case DraftEdgeSlot::ContextPorts:
            return with;
        case DraftEdgeSlot::Order:
            return order;
        case DraftEdgeSlot::Sync:
            return sync;
        }
        return norm;
    }
    const std::vector<gc_node_ref_t> &of(DraftEdgeSlot slot) const {
        return const_cast<DraftUserLists *>(this)->of(slot);
    }
    /// The index of the `slot` list, built when the list is long enough to want one.
    std::unordered_map<gc_node_ref_t, uint32_t> *index(DraftEdgeSlot slot) {
        auto &items = of(slot);
        auto &place = places[static_cast<size_t>(slot)];
        if (!place && items.size() >= kIndexedUsers) {
            place = std::make_unique<std::unordered_map<gc_node_ref_t, uint32_t>>();
            place->reserve(items.size() * 2);
            for (uint32_t i = 0; i < items.size(); ++i) {
                place->emplace(items[i], i);
            }
        }
        return place.get();
    }
};

/// The epoch of a draft: a number no other draft in this process has had. A draft takes one when it
/// is made and never changes it, so (address, epoch) names one draft for as long as the process
/// runs. A DraftNodeRef carries it because the address alone stops being an identity the moment the
/// draft is destroyed and the allocator hands the memory to the next one. Defined in the core: a
/// draft is made through GraphTransaction, whose constructors live there, so no module instantiates
/// the constructor out of line.
uint64_t nextDraftEpoch();

/// Whether the region a chain place is handed to survives the rewrite that hands it over -- the one
/// fact `handChainPlaceTo` cannot read off the draft, because it is about the graph the rewrite is
/// making rather than the graph it is holding. It is a parameter type and not a member of
/// `GraphDraft` so that a caller stating it does not name the type.
///
/// The judgement is not read off the graph, it is declared by the caller: the graph has no quantity
/// that separates the two cases. The draft does hold the region and its owner, so the tempting
/// predicate is "the tail stands in an arm whose owner is still alive -- refuse". Measured, that is
/// the wrong question: `src/stdlib/std/cxx/opt/generic/generic.cpp#pruneBranch` hands the place
/// over while the branch it is pruning is still alive and its arm is still an arm (the probe reads
/// `tkind=1 owner=15 ownerAlive=1 same=0`), and a predicate read that way refuses the handover that
/// rewrite must make. Only the caller knows whether the region outlives the rewrite, so it says.
///
/// The default is the conservative side: a call site that does not say gets `KeepsItsBlock`, so a
/// new caller that forgets is stricter than it needs to be, never looser. A guard whose default was
/// the permissive side would be worse than no guard, because it would look like one.
enum class PlaceHandover {
    /// The code the place is handed to keeps a block of its own (the body an inline splice moved
    /// in).
    /// A statement of another block does not run whenever a statement of that block runs, so it
    /// heads
    /// its own block's chain instead of following that block's tail.
    KeepsItsBlock,
    /// The block the place is handed to is dissolved into `id`'s block by the same rewrite (a
    /// pruned
    /// branch, whose arm's code becomes the block's code when `eraseNode` re-parents its regions),
    /// so
    /// by the time the graph is committed the two ends are statements of one block.
    DissolvedIntoIdsBlock,
};

/// The kinds of edit a draft records: one name per row of the table in
/// `docs/design/evaluation/effect-facts.cn.md` 4, and `LowLevel` for its last row -- the kernel's
/// primitives (a node added, an operand added or taken away, an operator swapped), which is what a
/// pass written in C++ edits the graph with.
enum class EditKind : uint8_t {
    Replace,
    Erase,
    Eval,
    Inline,
    Outline,
    Order,
    ParamPort,
    ExitValue,
    LowLevel,
    Fuse,
};

std::string_view editKindName(EditKind kind);

/// One region one edit changed, with the kind of edit that changed it. The record of a draft is the
/// list of these in the order the edits were made: an edit that changed three regions is three
/// entries, so the record answers "which regions" without keeping a second table of node lists.
///
/// `origin` is the source position of the statement the edit was written at (0 when the caller did
/// not know one). The node a commit refuses usually came from an edit and not from the program's
/// own text, so a diagnostic that carried only the node's origin pointed at the line the node
/// stands on, never at the edit that put it there (docs/design/graph-editing/edit.cn.md 4).
struct EditNote {
    EditKind kind   = EditKind::LowLevel;
    uint32_t region = 0;
    uint64_t origin = 0;
};

/// One value an edit moved: `to` carries what `from` computed, and `kInvalidNodeRef` in `to` says
/// no node carries it any more -- the edit erased it (the rewrite record of
/// `docs/internals/graph-store.cn.md` 2). The pair is written where the edit is made,
/// by the interface operation that already knows both ends: a pass that asked for the edit never
/// says which node replaced which, so a pass chain that rewrites leaves the same record a run with
/// attribution leaves. That is what makes the record the interface's and not the engine's.
///
/// The relation is many-to-many by construction: one edit may move several values into one node (a
/// merge) and one value into several nodes (an inline that copies a body into each call site), so
/// the record is a list of pairs and not a map. Both ends are draft ids -- the identity that chains
/// one edit to the next; a reader holding a committed node finds the draft id through the graph's
/// cold record, which carries the same pairs.
struct ValueMove {
    gc_node_ref_t from = kInvalidNodeRef;
    gc_node_ref_t to   = kInvalidNodeRef;
};

/// The part of the six commit checks the record owes an answer about (the table's right column is
/// per edit kind; the four structural checks are asked of every commit and are not here). Both
/// false is a draft whose edits keep both promises by theorem.
struct EditTier {
    bool effects = false;
    bool order   = false;

};

/// Told about every edit the draft records, as it is recorded: the rewrite work queue, the facts a
/// session keeps, the commit's check. A listener sees the record of the one edit being made -- the
/// regions span is that edit's and is not kept by the draft for the listener to hold.
class EditListener {
  public:
    virtual ~EditListener()                                                       = default;
    virtual void onEditRecorded(EditKind kind, std::span<const uint32_t> regions) = 0;
};

/// Which part of a draft a rollback did not put back. One name per kind of state the journal
/// records, in the order the self-check compares them: a class that is not back is reported alone,
/// as the class, because that is what a hook that was forgotten is.
enum class UndoClass : uint8_t {
    Nodes,
    Regions,
    Scalars,
    Ports,
    Types,
    LowLevel,
};
std::string_view undoClassName(UndoClass cls);

/// A whole draft as a savepoint found it: taken when the self-check is on, compared with the draft
/// a rollback leaves. It is a copy of every part the journal is responsible for -- one entry per
/// node slot with the body and the five user lists, the region table with the ports of each region,
/// the draft's own scalars, its types, its port tables, the low-level edit list and the equivalence
/// log -- so a part the journal missed shows up as a difference and not as a graph that merely
/// looks plausible.
struct UndoSnapshot;

/// The whole draft, copied (see UndoSnapshot).
std::shared_ptr<const UndoSnapshot> takeUndoSnapshot(const GraphDraft &draft);
/// The first class that differs between `draft` and `snapshot`; empty when the draft is the one the
/// snapshot holds.
std::optional<UndoClass> undoMismatch(const GraphDraft &draft, const UndoSnapshot &snapshot);

// The draft representation of a graph. `camel::graph::Graph` is the graph as a value (the name a
// callee and a fact anchor use, `kernel/graph/include/camel/graph/graph.h`); a draft has an
// identity of its own (`id()`), it is the version the session is building, so it is the other of
// the two representations that derive from it. The base adds no member and is not a way to read the
// draft -- that is `GraphView` and its adapter (`kernel/graph/draft_view.h`).
class WrittenSlotsIndex;

/// One holder more for the value of a static slot of `type` (a counted value only): what a
/// draft that holds counts does before it takes a copy of a value another holder keeps
/// (`cloneStaticSlot`'s copies, a cloned graph's static slots). The draft's slot then holds
/// the count it took and gives it back where it gives back its own.
void retainStaticSlotValue(slot_t value, camel::core::type::Type *type);

class GraphDraft : public camel::graph::Graph {
  public:
    /// The face this draft is read through (`camel/graph/graph.h`): the draft adapter, made on the
    /// first call and kept here, so a reader holding a `const Graph *` can walk back to the view.
    const camel::graph::GraphView &view() const override;

    /// A draft of `graph`, a graph of `program`: the draft reads the graphs it refers to (the
    /// callees of its FUNC nodes) in `program`. Graphs are named in a draft by GraphId.
    static std::unique_ptr<GraphDraft> decode(const Program &program, const GCGraph *graph);

    /// Which draft this is, as opposed to where it happens to live: the number it was given when it
    /// was made, which no other draft in the process has. A DraftNodeRef names its draft by the
    /// pair of this and the address, so that a handle left over a destroyed draft names no draft
    /// instead of naming the one the allocator put in its place.
    uint64_t epoch() const { return epoch_; }
    /// True when `node` was made in this draft: its address and its epoch, which is what a
    /// DraftNodeRef names. It says nothing about a builder, so it is the question to ask of a
    /// handle whose graph may already have been released, where the ownership table has nothing
    /// left to answer; and a handle whose address was handed to a later draft answers no.
    bool isNamedBy(const DraftNodeRef &node) const {
        return node.draft == this && node.epoch == epoch_;
    }

    /// The program the draft resolves the graphs it refers to in; null for a draft the front
    /// end builds, whose graphs do not exist yet.
    const Program *program() const { return program_; }
    void setProgram(const Program *program) { program_ = program; }

    /// The draft the owner holds for graph `target`, which a call of this draft names: a session
    /// that rewrites several graphs holds a draft for each, and the facts of a call read the
    /// callee's draft -- the version the commit will deliver -- and not the frozen version the
    /// program last held. Empty when the owner holds no draft for the target (the front end's
    /// drafts, a draft decoded on its own): the call then answers from the graph the program
    /// holds, as it did before.
    void setDraftOfTarget(std::function<const GraphDraft *(const camel::graph::Graph &)> lookup) {
        draftOfTarget_ = std::move(lookup);
    }
    /// The draft `setDraftOfTarget` answers for `target`, or null when the owner holds none.
    const GraphDraft *draftOfTarget(const camel::graph::Graph &target) const {
        return draftOfTarget_ ? draftOfTarget_(target) : nullptr;
    }

    /// Whether this draft is the module root's: the graph the program it was decoded from is
    /// rooted at (`Program::root`). A module root keeps every nested graph it holds -- the
    /// functions the module declares, kept whether a call names them or not (`Program::holders`,
    /// program.h) -- and no other graph of the program does, so this is the one answer the two
    /// places that need it ask: the nested-graph list an encoding publishes and the byte budget
    /// it reserves (`collectDraftSubGraphs`, `draftGraphBytes`, graph_build.h). The draft answers
    /// it rather than a caller passing it: a caller that does not state the answer publishes a
    /// graph whose declarations the module still holds.
    bool isModuleRoot() const { return moduleRoot_; }
    void setModuleRoot(bool root) { moduleRoot_ = root; }
    /// The graph the draft's graph is written in (GCGraph::outerGraphId).
    GraphId outerGraphId() const { return outerGraphId_; }

    /// A draft always has its body: region 0 is made here, with the draft, so the table is never
    /// empty and `region(0)` answers a region the draft really holds (see `region`).
    ///
    /// A region is a record *and* a membership, and this model keeps the two apart: the record is
    /// `regions_[0]`, while which nodes are in it is written on the nodes themselves
    /// (`DraftNodeHeader::region`, read by `nodeRegion`) -- a region has no member table that could
    /// be empty or full. The body is not a value either: `setRegionResult` takes only ids above 0,
    /// and the exit of a graph is its own field (`exitNode`). So a body record of all defaults is
    /// complete, not missing, and a graph of one region has every node in it.
    GraphDraft() { regions_.push_back(GCRegion{}); }
    ~GraphDraft();

    GraphDraft(const GraphDraft &)            = delete;
    GraphDraft &operator=(const GraphDraft &) = delete;

    /// The graph the draft is a draft of: decode takes the id of the graph it decodes, and the
    /// graph that encode builds carries it (a draft keeps the id of the graph it edits). A draft
    /// of a new graph is given one with setId (Context::graphIds) before it is encoded.
    GraphId id() const { return id_; }
    void setId(GraphId id) {
        noteGraphWideEdit();
        ++mutations_;
        id_ = id;
    }
    /// GCGraph::typeSpecializationRoot and GCGraph::flags of the graph the draft encodes to;
    /// decode takes them from the graph it decodes.
    GraphId typeSpecializationRoot() const { return typeSpecializationRoot_; }
    void setTypeSpecializationRoot(GraphId root) {
        noteGraphWideEdit();
        ++mutations_;
        typeSpecializationRoot_ = root;
    }
    uint8_t flags() const { return flags_; }
    void setFlags(uint8_t flags) {
        noteGraphWideEdit();
        ++mutations_;
        flags_ = flags;
    }
    /// Whether the name the draft is encoded under can be traced to one place in the source
    /// (`GCGraph::nameComesFromSource`). A cold fact of the graph, like `flags` and
    /// `implKernelUri`: decode takes it from the graph it decodes, and only a draft a transform
    /// makes for code no source named starts false.
    bool nameComesFromSource() const { return nameComesFromSource_; }
    void setNameComesFromSource(bool fromSource) { nameComesFromSource_ = fromSource; }
    /// What this graph does with a fault that reaches its exit (design principles 3.6,
    /// GraphExitBehavior). Kept in the draft's flags beside kGraphFlagHasWritings and
    /// kGraphFlagImplBody, so the encoder carries it to the frozen graph and the decoder reads it
    /// back; a draft of a new graph starts at PassOn, like every graph that writes nothing.
    GraphExitBehavior exitBehavior() const {
        return static_cast<GraphExitBehavior>(
            (flags_ & camel::runtime::kGraphFlagExitBehaviorMask) >>
            camel::runtime::kGraphFlagExitBehaviorShift);
    }
    void setExitBehavior(GraphExitBehavior behavior) {
        noteGraphWideEdit();
        ++mutations_;
        flags_ = static_cast<uint8_t>(
            (flags_ & static_cast<uint8_t>(~camel::runtime::kGraphFlagExitBehaviorMask)) |
            ((static_cast<uint8_t>(behavior) << camel::runtime::kGraphFlagExitBehaviorShift) &
             camel::runtime::kGraphFlagExitBehaviorMask));
    }
    /// Whether a cache hit left this declaration graph a placeholder without a body, and the unit
    /// whose hit did. The mark lives on the runtime graph so every reader of the graph -- the
    /// compiler's own body judgment, the fact layer walking a call -- sees the same "the body is
    /// not here" fact; a fact computed over the empty declaration is not a fact about the body.
    bool isCachedPlaceholder() const { return !cachedPlaceholderUnit_.empty(); }
    const std::string &cachedPlaceholderUnit() const { return cachedPlaceholderUnit_; }
    void markCachedPlaceholder(std::string unit) { cachedPlaceholderUnit_ = std::move(unit); }
    /// The part of a rule declaration this graph is (kGraphFlagRuleSideMask), kept in the draft's
    /// flags beside kGraphFlagHasWritings and kGraphFlagImplBody so that it travels with the graph
    /// through encoding and decoding.
    GraphRuleSide ruleSide() const {
        return static_cast<GraphRuleSide>(
            (flags_ & camel::runtime::kGraphFlagRuleSideMask) >>
            camel::runtime::kGraphFlagRuleSideShift);
    }
    void setRuleSide(GraphRuleSide side) {
        noteGraphWideEdit();
        ++mutations_;
        flags_ = static_cast<uint8_t>(
            (flags_ & static_cast<uint8_t>(~camel::runtime::kGraphFlagRuleSideMask)) |
            ((static_cast<uint8_t>(side) << camel::runtime::kGraphFlagRuleSideShift) &
             camel::runtime::kGraphFlagRuleSideMask));
    }
    /// The kernel the semantic body of an `#impl` function implements (kGraphFlagImplBody):
    /// the operator URI its direct calls are compiled to, or empty for every other graph. The
    /// builder sets it when it tags the body (design principles 8.8); it is the link a
    /// consumer that must see inside the function follows from the OPER at a call site. Cold
    /// metadata: it says nothing about the graph's content, so it does not invalidate it.
    const std::string &implKernelUri() const { return implKernelUri_; }
    void setImplKernelUri(std::string uri) { implKernelUri_ = std::move(uri); }
    /// The facts of the declaration this graph is (design principles 9.2), as the interned
    /// attribute set the module keeps for it (`camel/core/node_attrs.h`, `attr::AttrSetId`; 0 for
    /// a graph that is not a declaration). Cold metadata like `implKernelUri`: it says nothing
    /// about the graph's content, so it does not invalidate it. It is what a pass reads a
    /// declaration's facts through the function it was given (`#jvp(rule)` names a graph, a
    /// numeric permission is a flag), without the module that declared the function.
    uint32_t declarationFacts() const { return declarationFacts_; }
    void setDeclarationFacts(uint32_t facts) { declarationFacts_ = facts; }
    camel::core::type::FunctionType *funcType() const { return funcType_; }
    /// The names the function captures, in capture order (GCGraph::captureNames).
    std::span<const camel::core::SymId> captureNames() const { return captureNames_; }
    /// The frame layout: the type of each frame slot, slot 0 (reserved) included. Empty when the
    /// graph has no frame layout, or one without slots (hasFrameLayout tells them apart).
    std::span<camel::core::type::Type *const> runtimeSlotTypes() const { return runtimeSlotTypes_; }
    /// The frame layout as the encoder takes it: nullopt when the graph has none.
    std::optional<std::span<camel::core::type::Type *const>> frameSlotTypes() const {
        return hasFrameLayout_ ? std::optional(runtimeSlotTypes()) : std::nullopt;
    }
    /// The closure a function value of this graph carries: one slot per capture port, of the
    /// port's own type, in the order of the ports (`closureNodes`). The ports state the closure;
    /// this is read from them whenever it is asked, so a draft has nothing to write beside a port
    /// it adds or erases and nothing that can disagree with the ports. Null when the graph has no
    /// capture port.
    camel::core::type::TupleType *closureType() const;
    size_t frameSize() const {
        ASSERT(hasFrameLayout(), "Runtime draft frame layout is not available.");
        return camel::core::context::ActiveFrameStore::frameBytesOf(runtimeSlotTypes_.size());
    }
    bool hasFrameLayout() const { return hasFrameLayout_; }
    /// Whether this graph may be evaluated ahead of time: the `#macro` fact of the declaration it
    /// was built from (recorded on the exit node, tag::markMacro and read back by
    /// tag::declaresMacro), or the flag the two writes with no witness inside the graph still set.
    /// Defined in draft.cpp, where the tag interface is visible.
    bool isMacroGraph() const;
    gc_cnt_t nodeCount() const { return liveNodeCount_; }
    size_t nodeSlotCount() const { return nodesById_.size(); }
    bool empty() const { return liveNodeCount_ == 0; }
    /// The values of this draft that a write may land in, kept as the draft changes: a lookup per
    /// question instead of a walk of the graph per question (`draft_writes.h`). The draft tells the
    /// index what it wrote (`noteUser`) and what it dropped (`noteErased`); nothing else may.
    WrittenSlotsIndex &writtenSlots() const;
    /// Changes whenever the graphs this draft refers to may have changed: a node was added,
    /// erased or rewritten, a payload was handed out for writing, a constant or a dependency
    /// was added. Equal revisions of one draft mean the same references.
    uint64_t revision() const { return revision_; }
    /// The graph this draft was decoded from; nullptr for a draft that was built.
    const GCGraph *baseGraph() const { return base_; }
    /// Whether an encoding of this draft numbers the nodes as they are, leaving the place of
    /// an erased node as a Dead record: a draft decoded from a graph keeps its ids, so that
    /// the version it becomes names its nodes as the graph did. Past half the places dead,
    /// or for a draft that was built and not decoded, the nodes are numbered anew.
    bool keepsNodeIds() const {
        return decoded_ &&
               2 * static_cast<size_t>(nodesById_.size() - liveNodeCount_) <= nodesById_.size();
    }
    /// Counts the calls that may have changed the draft since it was decoded (every call of a
    /// member that is not const): a draft of none is the graph it was decoded from.
    uint64_t mutations() const { return mutations_; }
    /// The existing nodes whose operands or operator this draft changed through the low-level
    /// interface -- the last row of the table in `docs/design/evaluation/effect-facts.cn.md` 4,
    /// "add an edge, change an operator", which owes **all six** commit checks whatever the draft
    /// made. The other half of the tier is `made` (the nodes the commit made, read off the graph in
    /// `src/kernel/runtime/draft_session.cpp`); this list is what the commit changed in place, and
    /// it is here because the table makes the tier a fact about *which edit was used* and not about
    /// whether a node was made: a draft that made nothing and re-pointed one operand of one node
    /// can still have dropped an ordering, and a commit that read only `made` would not ask.
    ///
    /// Only the edits of the table's last row land here. The named edits above it -- `replace`,
    /// `erase`, `eval`, `order` -- promise in their own right that the effect and the ordering they
    /// leave are the ones they left, so a draft that used one opens a `NamedEdit` around it and
    /// what it changes is that edit's rather than this list's. A change that writes down the list a
    /// node already has is no change and is not recorded.
    std::span<const gc_node_ref_t> lowLevelEdits() const { return lowLevelEdits_; }
    /// The edit record: every edit this draft made, as `(kind, region)` pairs in the order they
    /// were made, whichever of the two entries made it -- a named edit operator, or a kernel
    /// primitive. `editCount` counts the edits themselves (an edit that changed no region is still
    /// one edit), and `editedRegions` and `editTier` are what a publish reads off the record.
    /// `EditListener`s are told once per edit, as it is made. Kept on the draft and not on a
    /// journal beside it because both entries already write through this type: a record kept
    /// anywhere else would be one an edit could go round.
    std::span<const EditNote> editNotes() const { return editNotes_; }
    /// The edits recorded, one count per edit whatever it changed (`editNotes` has one entry per
    /// region and so answers nothing for an edit that changed none).
    size_t editCount() const { return editCount_; }
    /// The kinds used, one bit per `EditKind` (bit `i` is the i-th kind).
    uint32_t editKinds() const { return editKinds_; }
    /// Whether the draft used this kind of edit.
    bool editedWith(EditKind kind) const;
    /// The regions the recorded edits changed, ascending and without repetition: what a commit
    /// answers for, and the ancestor walk it does over them is the commit's own (a region around a
    /// changed one is changed too, see `commitViolation`).
    std::vector<uint32_t> editedRegions() const;
    /// The values the recorded edits moved, in the order they were moved (`ValueMove`): the record
    /// a reader follows from an old value to the node that carries it later. Written by the
    /// interface as the edit is made, so it holds for an edit a named operator asked for and for
    /// one a kernel primitive or a rewrite engine made -- the reader does not ask which.
    std::span<const ValueMove> valueMoves() const { return valueMoves_; }
    /// How many values moved (an edit that replaced one value with one node is one move; a merge is
    /// one per value it folded in; an erase is one whose `to` names no node).
    size_t valueMoveCount() const { return valueMoves_.size(); }
    /// Says that `from`'s value is now carried by `to` (`kInvalidNodeRef`: the edit erased it). The
    /// interface's own replacement and erase operations call this themselves, so an operator a pass
    /// writes through them never says it. An operation that rewires reads through the raw setters
    /// -- collapsing a class of writings onto the one that stays is the case -- says it here, once
    /// per value it moved and only when the move stands, so the record follows the value whichever
    /// entry the operation used. A move whose value is already recorded as carried is not recorded
    /// again: the record answers where the value went, and the erasure of the node it left is not a
    /// second answer.
    void noteValueMoved(gc_node_ref_t from, gc_node_ref_t to) { recordValueMove(from, to); }
    /// The checks the record owes at publish, read off the table of
    /// `docs/design/evaluation/effect-facts.cn.md` 4: the effect and order questions are asked when
    /// the kinds used can have changed them, and a draft whose record names none of those kinds
    /// owes neither in any build.
    EditTier editTier() const;
    /// Told about every edit as it is recorded, in the order the edits are made. The draft keeps
    /// the pointer, not the listener: one that is removed before the draft dies is removed before
    /// it.
    void addEditListener(EditListener *listener);
    void removeEditListener(EditListener *listener);
    /// Says that what it covers is one named edit of that table, whose answer to the effect and the
    /// order checks is a theorem about the edit: the raw setters it is written with do not make the
    /// draft a low-level one. Nesting is counted, so a named edit that itself uses another is one
    /// named edit -- and the kind is the outermost one's, because that is the edit the table names.
    ///
    /// Closing it is the high-level entry's recording step: the regions the edit changed are the
    /// union of the ones its primitives touched, and the close records them with the kind and tells
    /// the listeners once (`recordEdit`).
    /// `origin` is where the edit was written -- the source position of the statement that makes
    /// it, 0 when the caller does not know one. It is carried into the notes the close records
    /// (`EditNote::origin`), which is what lets a refused commit point back at the edit that made
    /// the node it names instead of only at the node.
    class NamedEdit {
      public:
        NamedEdit(GraphDraft &draft, EditKind kind, uint64_t origin = 0);
        ~NamedEdit();
        NamedEdit(const NamedEdit &)            = delete;
        NamedEdit &operator=(const NamedEdit &) = delete;
        /// Says this edit is not one after all: an operator that refused what it was asked to do (a
        /// boundary it does not splice, a body that cannot land) made no change, and an edit that
        /// did not happen is not one the table answers for. The close then records nothing and
        /// tells no listener; the regions the aborted primitives touched are dropped with it.
        /// It changes the *draft*, not this object, so a `const NamedEdit` may dismiss itself.
        void dismiss() const { draft_.namedEditDismissed_ = true; }

      private:
        GraphDraft &draft_;
    };
    /// A counter the draft also advances whenever its revision() does: a session keeps one
    /// for all its drafts, to know whether any of them changed what it refers to.
    void setRefsEpoch(uint64_t *epoch) { refsEpoch_ = epoch; }

    bool containsNode(gc_node_ref_t id) const;
    bool containsNode(const DraftNode *node) const;
    bool alive(gc_node_ref_t id) const;
    bool alive(const DraftNode *node) const;
    const DraftNode *node(gc_node_ref_t id) const;
    DraftNode *node(gc_node_ref_t id);
    gc_node_ref_t nodeId(const DraftNode *node) const;
    /// The handle of live node `id`; the null handle when `id` is not a live node.
    DraftNodeRef ref(gc_node_ref_t id) const {
        return alive(id) ? DraftNodeRef(const_cast<GraphDraft *>(this), id, epoch_)
                         : DraftNodeRef();
    }
    const DraftNodeHeader *header(gc_node_ref_t id) const;
    const DraftNodeHeader *header(const DraftNode *node) const;
    gc_node_ref_t draftIdOfSourceRef(gc_node_ref_t sourceRef) const;
    gc_node_ref_t sourceRefOf(gc_node_ref_t draftId) const;
    std::span<const std::byte> payloadOf(gc_node_ref_t id) const;
    std::span<const std::byte> payloadOf(const DraftNode *node) const;
    /// The number of arms of the PICK `id` (0 for another node).
    gc_cnt_t armCountOf(gc_node_ref_t id) const;

    gc_node_ref_t entryNode() const { return entry_; }
    gc_node_ref_t exitNode() const { return exit_; }
    gc_node_ref_t outputNode() const { return output_; }
    gc_node_ref_t returnNode() const { return returnNode_; }
    GCReturnKind returnKind() const { return returnKind_; }

    std::span<const gc_node_ref_t> normPorts() const { return normPorts_; }
    std::span<const gc_node_ref_t> withPorts() const { return withPorts_; }
    std::span<const gc_node_ref_t> closureNodes() const { return closureNodes_; }

    std::span<const slot_t> staticSlots() const { return staticSlots_; }
    std::span<camel::core::type::Type *const> staticSlotTypes() const { return staticSlotTypes_; }
    /// Writes the relocated value of static slot `index`. A collection at a safepoint may move a
    /// value a draft holds; the graph's content does not change, so this is not an edit (it does
    /// not count a mutation or change what the draft refers to).
    void relocateStaticSlot(size_t index, slot_t value) {
        ASSERT(index < staticSlots_.size(), "Draft static slot index is out of range.");
        staticSlots_[index] = value;
    }
    /// Relocates every value the static slots hold: what a rule condition (a safepoint) needs,
    /// since the draft itself is not traced by the collector. Each slot is written back with
    /// relocateStaticSlot, so a collection during the engine is not an edit.
    void relocateStaticValues(const camel::core::rtdata::Object::RefRelocator &relocate);
    /// Whether the draft holds a count for each counted value in its static slots (values-memory,
    /// "a holder holds one count of what it holds now"). A rewrite's draft does: the slot takes
    /// the count the maker had -- or one more when the value is the draft's own, a copy out of
    /// another holder's slot retaining first -- gives it back when the slot's value is replaced,
    /// rolled back, or not carried into the graph, and hands it to the graph's pool when the
    /// commit (or `encode`) carries the value as it is. The compiler's draft does not: its
    /// constants live in static storage (no count), and a value a rule made in the heap is held
    /// by the builder beside its graph.
    bool holdsStaticSlotCounts() const { return holdStaticSlotCounts_; }
    void holdStaticSlotCounts(bool hold) { holdStaticSlotCounts_ = hold; }
    /// Hands the graph about to hold the slot values `carried` (in slot order, as the encoder
    /// wrote them) the counts of the slots those values are the draft's own: a slot the graph
    /// took as it stood is the graph's from here on, and the draft no longer gives its count
    /// back. A carried value the draft only borrows (a slot it was decoded with, a value it did
    /// not make) is retained for the graph's pool instead: the pool holds one count of each
    /// value it carries, so the holder the draft borrowed it from gives its count back when its
    /// own graph goes. A slot the graph replaced with a copy, cleared, or left out keeps its
    /// count with the draft, to be given back when the commit delivers
    /// (`releaseStaticSlotCounts`) or the draft goes. Only a draft that holds counts
    /// (`holdsStaticSlotCounts`) hands anything over or takes anything for the pool.
    void handOverCarriedStaticSlots(std::span<const slot_t> carried) const;
    /// Gives back the count of every static slot value the draft still holds, clearing the
    /// held set: what a draft does with what it has when it ends, and with what a commit it
    /// delivered did not take.
    void releaseStaticSlotCounts();
    /// Gives back the counts of the slots at and after `from` (a rollback truncating the table).
    void releaseStaticSlotCountsFrom(size_t from);
    const std::vector<GraphId> &dependencies() const { return dependencies_; }
    const std::vector<GraphId> &subGraphs() const { return subGraphs_; }
    const std::vector<GraphId> &staticGraphRefs() const { return staticGraphRefs_; }
    /// The graphs a declaration tag of the graph's declaration names (a derivative rule), held by
    /// value: kept in the reference table so that they are part of the program, and read back by
    /// the pass that owns the tag.
    const std::vector<GraphId> &ruleGraphs() const { return ruleGraphs_; }
    /// The environment-table keys the rule entries of the graph's declaration name (`kGraphRefRule`
    /// by name): a rule whose argument is a declaration the tables name is written by that key and
    /// holds no graph here; the key is resolved where the graph reads its names (the program the
    /// graph runs in), the same answer a by-name direct call gets.
    const std::vector<camel::core::SymId> &ruleNames() const { return ruleNames_; }
    /// The graph this draft was lifted from, empty when it was not lifted: `jvp` writes it on the
    /// graph it builds from a primal, and it survives into the encoded graph's reference table.
    const std::vector<GraphId> &lineageRefs() const { return lineageRefs_; }

    /// The normal-role ports of a node: the view of the data ports that a pass caring about the
    /// role reads (`normInputsOf`); `withInputsOf` is the context-role view of the same list.
    /// `dataPortsOf` is the whole list, in port order (all normal-role ports, then the context
    /// ones), and `portRoleOf(id, port)` says which role the port at that index has.
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> normInputsOf(const DraftNode *node) const;
    std::span<const gc_node_ref_t> contextPortsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> contextPortsOf(const DraftNode *node) const;
    /// The ports of the one data edge kind, in port order (docs/design/evaluation/evaluation.cn.md
    /// 2).
    std::span<const gc_node_ref_t> dataPortsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> dataPortsOf(const DraftNode *node) const;
    /// The role of the port at `port` of the node's data port list.
    PortRole portRoleOf(gc_node_ref_t id, size_t port) const;
    PortRole portRoleOf(const DraftNode *node, size_t port) const;
    /// The context-role (`with`) view: the same list `contextPortsOf` answers.
    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> withInputsOf(const DraftNode *node) const;
    /// Order inputs: predecessors that only order (DraftEdgeKind::Order).
    std::span<const gc_node_ref_t> orderInputsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> orderInputsOf(const DraftNode *node) const;
    /// Sync inputs: the statements written before this one in the same `sync` block, whose "used"
    /// reaches it (DraftEdgeKind::Sync).
    std::span<const gc_node_ref_t> syncInputsOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> syncInputsOf(const DraftNode *node) const;
    /// What `id` waits for and is therefore used with: its sync inputs, as a list. An order edge
    /// orders and uses nothing, so it is not a wait in this sense
    /// (docs/design/evaluation/evaluation.cn.md 2).
    std::vector<gc_node_ref_t> waitInputsOf(gc_node_ref_t id) const;
    /// Whether `id` waits for a statement of its block: something stands before it in its chain.
    bool hasWaits(gc_node_ref_t id) const;
    /// The one statement `id` waits for, or `kInvalidNodeRef` when it waits for none or for
    /// several (a gate that joins statements is not placed after any one of them).
    gc_node_ref_t soleWaitOf(gc_node_ref_t id) const;
    /// Whether `id` waits for a statement that satisfies `matches`.
    template <class Pred> bool waitsForAny(gc_node_ref_t id, Pred &&matches) const {
        for (const gc_node_ref_t wait : syncInputsOf(id)) {
            if (matches(wait)) {
                return true;
            }
        }
        return false;
    }
    /// The statement `id` waits for that satisfies `matches`, the last of them in the order the
    /// waits are held; `kInvalidNodeRef` when none does.
    template <class Pred> gc_node_ref_t lastWaitMatching(gc_node_ref_t id, Pred &&matches) const {
        gc_node_ref_t found = kInvalidNodeRef;
        for (const gc_node_ref_t wait : syncInputsOf(id)) {
            if (matches(wait)) {
                found = wait;
            }
        }
        return found;
    }
    /// Whether `id` itself waits for `statement` (not through another node).
    bool waitsDirectlyFor(gc_node_ref_t id, gc_node_ref_t statement) const {
        return waitsForAny(id, [&](gc_node_ref_t wait) { return wait == statement; });
    }
    /// What a rewrite that takes `id` out has to leave waited for: the statements `id` waits for,
    /// as a list the rewrite may keep while it edits the graph.
    std::vector<gc_node_ref_t> waitsToInheritFrom(gc_node_ref_t id) const {
        return waitInputsOf(id);
    }
    /// Whether a node on the waits of `id`, followed back through the waits of those nodes alone
    /// (a value edge orders nothing), satisfies `matches`. `budget` counts the nodes visited and
    /// ends the walk when it is spent; an answer of no after that is no proof.
    template <class Pred>
    bool anyWaitAncestor(gc_node_ref_t id, Pred &&matches, size_t &budget) const {
        std::vector<gc_node_ref_t> work = waitInputsOf(id);
        std::vector<bool> seen(nodeSlotCount(), false);
        while (!work.empty() && budget > 0) {
            const gc_node_ref_t n = work.back();
            work.pop_back();
            if (n >= seen.size() || seen[n] || header(n) == nullptr) {
                continue;
            }
            seen[n] = true;
            --budget;
            if (matches(n)) {
                return true;
            }
            for (const gc_node_ref_t wait : syncInputsOf(n)) {
                work.push_back(wait);
            }
        }
        return false;
    }
    /// Whether `id` stands in a block's chain: it waits for a statement, or a statement waits for
    /// it. A node that holds no place in any chain answers no.
    bool isInChain(gc_node_ref_t id) const;
    /// Whether `id` is tied to another node by an ordering that carries no value and no use, in
    /// either direction.
    bool isOrdered(gc_node_ref_t id) const;
    /// The nodes that must run before `id` by an ordering alone (it reads nothing from them and
    /// does not wait for them): what a rewrite hands on when the node is replaced.
    std::vector<gc_node_ref_t> orderedAfterOf(gc_node_ref_t id) const;
    /// Calls `fn` with every node `id` needs before it can run: the nodes whose value it reads
    /// (by a data or a context input) and the statements it waits for; with `includeOrder` also
    /// the nodes it is ordered after. The question a reachability walk asks of each node on its
    /// way back, so that no walk names an edge kind.
    template <class Fn>
    void forEachDependency(gc_node_ref_t id, Fn &&fn, bool includeOrder = false) const {
        for (const gc_node_ref_t in : normInputsOf(id)) {
            fn(in);
        }
        for (const gc_node_ref_t in : withInputsOf(id)) {
            fn(in);
        }
        for (const gc_node_ref_t in : syncInputsOf(id)) {
            fn(in);
        }
        if (includeOrder) {
            for (const gc_node_ref_t in : orderInputsOf(id)) {
                fn(in);
            }
        }
    }
    /// `forEachDependency` as a list.
    std::vector<gc_node_ref_t> dependenciesOf(gc_node_ref_t id, bool includeOrder = false) const {
        std::vector<gc_node_ref_t> all;
        forEachDependency(id, [&](gc_node_ref_t dep) { all.push_back(dep); }, includeOrder);
        return all;
    }
    /// The node as a creation record: every list it holds, to rebuild it or to copy it.
    DraftNodeInit nodeInitOf(gc_node_ref_t id) const;
    /// The nodes that wait for `id`: its sync users, as a list.
    std::vector<gc_node_ref_t> waitUsersOf(gc_node_ref_t id) const;
    /// Whether something waits for `id` (`waitUsersOf` without the list).
    bool hasWaiters(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> normUsersOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> normUsersOf(const DraftNode *node) const;
    std::span<const gc_node_ref_t> withUsersOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> withUsersOf(const DraftNode *node) const;
    std::span<const gc_node_ref_t> orderUsersOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> orderUsersOf(const DraftNode *node) const;
    std::span<const gc_node_ref_t> syncUsersOf(gc_node_ref_t id) const;
    std::span<const gc_node_ref_t> syncUsersOf(const DraftNode *node) const;
    bool isControlAnchor(gc_node_ref_t id) const;
    bool isControlAnchor(const DraftNode *node) const;
    gc_node_ref_t resolveForwardedValueRef(gc_node_ref_t id) const;
    std::span<std::byte> mutablePayloadOf(gc_node_ref_t id);
    std::span<std::byte> mutablePayloadOf(DraftNode *node);
    /// Writes the record of the call an OPER node is (`GCOperBody::signature`) from the
    /// inputs it has now: the types of its ordinary and `with` inputs, and the type it hands
    /// on. The compiler writes this; the editing side never does, because a record the editor
    /// refreshed would make the commit's Oper check vacuous (`graph/runtime/graph_edges`).
    void refreshOperRecord(gc_node_ref_t id);
    /// The same, for every OPER node of the graph: the pass boundary's blessing of the
    /// graph the compiler's own rewrites produced.
    void refreshOperRecords();
    /// Points the OPER node `id` at the operator `uri` names: it runs that operator from now on,
    /// and the operator pointer the node was created with is dropped (the URI is interned).
    void retargetOperNode(gc_node_ref_t id, std::string_view uri);
    /// Writes the operator a node runs as `oper`, after asking `group` -- the group `oper` was
    /// selected from -- whether it selects `oper` again for the arguments the node is given now. A
    /// node's operands can be retyped under it (a rewrite that changes a port's type, a rule that
    /// rebinds a value), and the operator it resolved for the old types stays: this is the write
    /// that keeps the record and the arguments one statement, and it refuses with the node and the
    /// two selections when the group answers another operator or nothing at all.
    void setOperRecord(gc_node_ref_t id, const oper_group_ptr_t &group, camel::core::OperId oper);

    /// `setOperRecord`, exposed for the one reading that has to make a node run an operator its
    /// group does not select (`test/cases/runtime/oper_selection`): nothing in the tree calls it
    /// but `test::oper_selection`, and its body is `setOperRecord` and nothing else. The production
    /// path to that function is `DraftGraphBuilder::retargetOperNode(node, group, op)`, whose three
    /// call sites always hand it `group->resolve(...)`'s own answer, so no source program reaches
    /// the refusal -- a test has to build the stale record itself.
    void retargetOperNodeForTest(
        gc_node_ref_t id, const oper_group_ptr_t &group, camel::core::OperId oper);

    void setFuncType(camel::core::type::FunctionType *funcType) {
        noteGraphWideEdit();
        noteOriginalTypes();
        ++mutations_;
        funcType_ = funcType;
    }
    /// Fills the result type of an open signature **where it stands**
    /// (`OpenFunctionType::setExitType`). The signature is the function's identity while its body
    /// is built -- a recursive function refers to its own type before the result is worked out --
    /// so it is not replaced by an interned copy, and its pointer does not move. What a rollback
    /// has to put back is therefore the *content*: the record is taken first (`noteOriginalTypes`,
    /// once per segment), and `replayJournal` writes the recorded result type and resources back
    /// into that same object (a rollback restores content, not the pointer).
    /// This is the one place the write is made, so that a caller cannot fill a signature without
    /// the journal seeing it.
    void setOpenExitType(camel::core::type::Type *exitType);
    /// The same for the resources the signature publishes (`OpenFunctionType::setResources`).
    void setOpenResources(const camel::core::sem::ResourceSignature &resources);
    void setCaptureNames(std::span<const camel::core::SymId> names) {
        noteGraphWideEdit();
        noteOriginalTypes();
        ++mutations_;
        captureNames_.assign(names.begin(), names.end());
    }
    /// Records that the function captures `name` (one entry per capture port, in order).
    void addCaptureName(std::string_view name);
    /// Gives the graph this frame layout (possibly one without slots).
    void setRuntimeSlotTypes(std::span<camel::core::type::Type *const> slotTypes) {
        noteGraphWideEdit();
        noteOriginalTypes();
        ++mutations_;
        runtimeSlotTypes_.assign(slotTypes.begin(), slotTypes.end());
        hasFrameLayout_ = true;
    }
    /// Gives the static area this layout, slot for slot; the values in `staticSlots()` stay as they
    /// are. A rewrite that retypes what a constant stands for changes the layout here and not the
    /// value (camel/runtime/retype.h), which is why the two are set apart.
    void setStaticSlotTypes(std::span<camel::core::type::Type *const> slotTypes) {
        noteGraphWideEdit();
        noteOriginalTypes();
        ++mutations_;
        staticSlotTypes_.assign(slotTypes.begin(), slotTypes.end());
        if (ownedStaticSlots_.size() > staticSlots_.size()) {
            ownedStaticSlots_.resize(staticSlots_.size());
        }
    }

    gc_node_ref_t addNode(const DraftNodeInit &init);
    gc_node_ref_t
    addDataNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex, uint8_t runtimeFlags = 0);
    gc_node_ref_t
    addPortNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex, uint8_t runtimeFlags = 0);
    gc_node_ref_t addMemberReadNode(
        camel::core::type::Type *type, uint32_t tupleIndex, gc_slot_idx_t dataIndex = 0);
    gc_node_ref_t addMemberReadNode(
        camel::core::type::Type *type, std::string_view structKey, gc_slot_idx_t dataIndex = 0);
    /// A construction: a call of `:op/fill` whose ordinary operands are the template (a constant of
    /// the target type) and then the values, and whose `with` arguments -- one `int` constant per
    /// value -- say which component each value fills, left out when the values fill components
    /// `0 .. n-1` in order. `slots` empty is that order.
    gc_node_ref_t addConstruction(
        camel::core::type::Type *type, gc_node_ref_t tmpl, std::span<const gc_node_ref_t> values,
        std::span<const gc_slot_idx_t> slots = {}, gc_slot_idx_t dataIndex = 0);
    /// A bind: the function value of `target` closed over `captures` -- the context arguments the
    /// target's captured ports take, in the order of its closure tuple. The node names the target
    /// graph in its payload (as a FUNC names its callee) and takes the captures as its context
    /// inputs.
    gc_node_ref_t addBindNode(
        GraphId target, camel::core::type::Type *type, std::span<const gc_node_ref_t> captures,
        gc_slot_idx_t dataIndex = 0);
    gc_node_ref_t
    addPickNode(camel::core::type::Type *type, gc_cnt_t armCount, gc_slot_idx_t dataIndex = 0);
    gc_node_ref_t addCallNode(
        camel::core::type::Type *type, const GCCallBody &body = {}, gc_slot_idx_t dataIndex = 0);
    /// The graph FUNC node `id` calls: its id (invalid while it names none), and the graph the
    /// program of the draft holds under it (nullptr when none).
    GraphId calleeIdOf(gc_node_ref_t id) const;
    /// The environment-table key of the callee of a FUNC/BIND node `id`, or kEmptySym when it
    /// names none or names by value. A by-name callee has no graph id in the draft's table.
    camel::core::SymId calleeNameOf(gc_node_ref_t id) const;
    /// The graph node `id` names, or kInvalidGraphId when its kind names none: the one place that
    /// says which kinds carry a graph reference. Only a FUNC and a BIND do (the `GCFuncRef` of
    /// their payload); a loop, an each and a branch are regions of the graph that holds them, and a
    /// constant that holds a function value is named by its static slot (`liveStaticSlots`). What a
    /// graph refers to is derived from this and from those slots when it is committed, so a kind
    /// that comes to name a graph is added here and nowhere else.
    GraphId namedGraphOf(gc_node_ref_t id) const;
    GCGraph *calleeGraphOf(gc_node_ref_t id) const;
    void setCalleeGraph(gc_node_ref_t id, GraphId callee);
    /// What LOOP node `id` is: its form, its iterable form and its collection count. A loop names
    /// no graph -- the condition and the body are regions of the graph it is written in (design
    /// principles 4.3).
    GCLoopBody loopGraphsOf(gc_node_ref_t id) const;
    /// The graphs the payloads of FUNC and LOOP nodes index (GCFuncRef, GCLoopRef): the
    /// reference table of the graph the draft was decoded from, then the graphs added since.
    std::span<const GraphId> payloadGraphs() const { return payloadGraphs_; }
    /// The by-name entries of payloadGraphs(), aligned with it: the interned encoded key of the
    /// entry, or kEmptySym for a by-value entry.
    std::span<const camel::core::SymId> payloadNames() const { return payloadRefNames_; }
    /// The index of `graph` in payloadGraphs(), added when it is not there; kNoLoopGraph for
    /// an invalid id.
    uint32_t payloadGraphIndexOf(GraphId graph);
    /// The reference-table index of a by-name callee entry; a new entry is appended when this
    /// draft has none yet. A by-value entry of the same target is a separate entry.
    uint32_t payloadNameIndexOf(camel::core::SymId name);
    gc_node_ref_t addFuncNode(
        GraphId calleeGraph, camel::core::type::Type *type, uint8_t runtimeFlags = 0,
        gc_slot_idx_t dataIndex = 0);
    /// A LOOP node (camel/runtime/loop.h): its form, its collection count and its iterable form.
    /// The caller links its inputs and writes the body's regions on the draft it is made in.
    gc_node_ref_t
    addLoopNode(const GCLoopBody &body, camel::core::type::Type *type, gc_slot_idx_t dataIndex = 0);
    /// An EACH node: how its rounds join. The
    /// caller links its iteration space as its normal inputs and writes its body region
    /// (`GCRegionKind::EachBody`) -- and, when the repetition has an `if`, a condition region
    /// (`GCRegionKind::EachCond`) -- on the draft it is made in.
    gc_node_ref_t
    addEachNode(const GCEachBody &body, camel::core::type::Type *type, gc_slot_idx_t dataIndex = 0);
    /// What EACH node `id` is, as values. A node of another kind is a caller's bug.
    GCEachBody eachBodyOf(gc_node_ref_t id) const;
    /// A JOIN node: no payload, no inputs of its own. The caller writes its segment regions
    /// (`GCRegionKind::JoinSegment`) as the regions it owns, in their order.
    gc_node_ref_t addJoinNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex = 0);
    gc_node_ref_t addOperNode(
        camel::core::type::Type *type, operator_t op, std::string_view uri,
        gc_slot_idx_t dataIndex             = 0,
        camel::core::type::TypeId signature = camel::core::type::kNoTypeId);
    /// The same node for a caller that already holds the operator's id -- a declaration it
    /// resolved (`OperatorIndex::oper`) or an id the compiler resolved once. Nothing is looked up:
    /// the identity is copied into the node.
    gc_node_ref_t addOperNode(
        camel::core::type::Type *type, operator_t op, camel::core::OperId oper,
        gc_slot_idx_t dataIndex             = 0,
        camel::core::type::TypeId signature = camel::core::type::kNoTypeId);
    gc_node_ref_t addGateNode(camel::core::type::Type *type, gc_slot_idx_t dataIndex = 0);

    void eraseNode(gc_node_ref_t id);
    /// Erases a set of nodes that nothing outside the set reads -- a unit of the graph with no
    /// reader left -- and hands the place each one held in its block's chain to the statement
    /// written after it, the way `eraseNode` does (`closeChainOver`, `spliceOrderEdgesOver`).
    ///
    /// The question "may these go" is asked **here**, not by the caller, and asked before anything
    /// is erased: a node that the graph names (`namesNode`: the exit, the output, the returned
    /// value, the entry, a port, a capture, a region's result or a control region's port), a node
    /// that is not alive, a node given twice, or a node whose value a **normal or `with` port of a
    /// node outside the set** reads, makes the answer `false` and leaves the graph as it was found.
    /// The set is what makes the question answerable at once: the nodes of a unit read each other
    /// (a store reads the cell, the GATE that hands the statement's value out reads the store), so
    /// asking one node at a time would call the unit's own nodes readers.
    ///
    /// Sequencing edges -- the chain of a `sync` block, a control edge, an ordering -- are not
    /// reads (docs/design/evaluation/evaluation.cn.md 2): a node nobody reads can still be what a
    /// block's chain or a branch's control runs after, and that is exactly the case the place
    /// handover exists for. The unit's own readers are erased before what they read, so a producer
    /// never goes while the node that reads it is still there; `true` says every node of the set is
    /// gone.
    bool eraseUnreadNodes(std::span<const gc_node_ref_t> nodes);

    /// Erases the inputs `first` leaves with no reader, then the inputs those leave unread, as one
    /// graph edit. `replacement` names the node that took their place and is never erased.
    ///
    /// The questions that decide whether a node may go are asked here, once for a rewrite rule
    /// application and for the C++ fold: a node is left alone when it is not alive, the graph names
    /// it (`namesNode`), its value is written in place, a normal, `with` or chain port still reads
    /// it, or it is the replacement. What a pass may drop on top of that is the caller's answer:
    /// `mayErase(node, forced)` is asked after those questions pass, and `forced` is true exactly
    /// for `first.front()` when `forceFirst` is set. `forceFirst` also exempts that node from the
    /// written-in-place question, because a statement-block rule removes the statements of its left
    /// side by the rule itself (design principles 11.2). `beforeErase(node)` runs while the node
    /// still has its body, for a caller that records the erasure. An erased node's inputs are
    /// walked in normal, `with`, then wait order, as its own value was read.
    void eraseUnusedInputs(
        std::span<const gc_node_ref_t> first, gc_node_ref_t replacement,
        const std::function<bool(gc_node_ref_t, bool)> &mayErase, bool forceFirst = false,
        const std::function<void(gc_node_ref_t)> &beforeErase = {});

    /// Where the draft stood: the counts its node table and its two slot tables had, the regions it
    /// had, how many writes it had seen, and where the undo journal stood.
    ///
    /// A savepoint names a *segment*: what `rollbackTo` takes back is what the draft appended and
    /// what it changed in the nodes it already had. The two halves are both in it. What an
    /// application appends is the counts below; what it changes in place -- a node's inputs, a
    /// region result, the entry or the exit, the user lists -- is in the journal the `undo*`
    /// marks below name, which is written by the draft itself and only while a segment is open.
    ///
    /// The undo rule this serves is the draft's own: one edit lands whole or leaves nothing, and
    /// what an edit changed in place is kept in an undo log while a segment is open (the
    /// graph-editing notes' 16.1 and 16.4). It is stated here in full rather than left to a
    /// document, because it is what this type has to satisfy: a node the segment erased comes back
    /// at the same id with the same body, since a node id is never handed out twice and a rollback
    /// that moved one would break every class and every edge that names it.
    struct Savepoint {
        size_t nodes        = 0;
        size_t staticSlots  = 0;
        size_t frameSlots   = 0;
        size_t regions      = 0;
        uint64_t mutations  = 0;
        bool hasFrameLayout = false;
        // The journal's own marks, one per record kind (see the `UndoNode`, `UndoRegions`,
        // `UndoScalars`, `UndoTypes`, `UndoPorts` and `UndoLowLevel` records below). The
        // equivalence log is not one of them: the store owns it (`writings.h`,
        // `DraftWritings::ApplicationMark`), and the draft's copy of it is a copy.
        size_t undoNodes    = 0;
        size_t undoRegions  = 0;
        size_t undoScalars  = 0;
        size_t undoTypes    = 0;
        size_t undoPorts    = 0;
        size_t undoLowLevel = 0;
        /// The draft as the mark found it, when the self-check was on: `rollbackTo` compares the
        /// draft it put back with this and reports the first class that differs.
        std::shared_ptr<const UndoSnapshot> check;
    };
    Savepoint savepoint() const;
    /// Opens a segment: the journal starts recording, and the returned mark names its start. Every
    /// `markUndo` taken while it is open is a rollback point inside it; `endUndo` closes the
    /// outermost one and drops the journal. The record cost is what the segment changed, not the
    /// size of the graph, so a caller that never rolls back pays the copies of the nodes it wrote
    /// to and nothing else.
    Savepoint beginUndo();
    /// A rollback point inside the segment already open. Outside one it names no journal, and a
    /// rollback to it is the count rollback `savepoint()` always was.
    Savepoint markUndo();
    /// Closes one segment; the outermost one drops the journal and the recording stops.
    void endUndo();
    /// Puts the draft back where `mark` found it: every node, static value and frame slot it
    /// appended after the mark goes, then the journal is replayed backwards over the nodes it
    /// changed in place and the ones it erased, and the counters go back. A commit after a rolled
    /// back segment sees a draft that was not written to.
    ///
    /// The **ids** are not given back: `addNode` never reuses one, and the lists that keep the ids
    /// of erased nodes (`gateIds_` and its two siblings) count on that, so the nodes go and the id
    /// space keeps them. A node the segment erased comes back **at its own id** with the body it
    /// had -- the id was never handed out twice, so putting the old body back at it is not a
    /// reuse, and every class and edge that names the id is right again. A rollback with no
    /// journal (a mark taken outside a segment) restores the counts alone, as it always did.
    void rollbackTo(const Savepoint &mark);

    /// How a rollback answers a class it did not put back. `Off` (a Release build's default) keeps
    /// no copy at all; `Report` stores the class in `undoMismatch()` and stays quiet; `Abort` (a
    /// debug build's default) also fails the invariant. The copy at a mark is the whole draft, so
    /// only a build that is auditing a rollback pays for it: a test that walks the classes turns
    /// `Report` on and reads them one by one, and a debug build starts in `Abort`.
    enum class SelfCheckMode : uint8_t {
        Off,
        Report,
        Abort,
    };
    void setUndoSelfCheck(SelfCheckMode mode) { selfCheck_ = mode; }
    /// The first class the last `rollbackTo` did not put back; empty when it put everything back
    /// (and empty when the mark carried no copy).
    std::optional<UndoClass> undoMismatch() const { return lastMismatch_; }
    /// Makes one class's hook record nothing, which is what a hook that was forgotten amounts to:
    /// the check's own test does this on purpose, one class at a time, and requires the class back.
    void skipUndoClassForTest(UndoClass cls) { skippedClass_ = cls; }
    void clearSkippedUndoClassForTest() { skippedClass_.reset(); }

    /// Whether the graph names `id` by something other than a read, so that a policy which erases a
    /// node nobody reads -- dead-code removal, a rules driver, extraction -- must leave it alone:
    /// the entry, the exit, the node whose value it returns, its ports, its captures, the result of
    /// each region, and the ports of a control region (an arm of a branch, the condition and the
    /// body of a loop).
    ///
    /// The last of those is not bookkeeping: a control region is entered with its port list, and
    /// the list is positional -- `LoopView::bodyStateParam(j)` is entry `j`, which is the j-th
    /// state -- so a port node an erasure took leaves the entry naming nothing, which the commit
    /// refuses (`validateRuntimeRegions`), and a table that dropped the entry instead renames every
    /// state after it. An unread port of such a region is therefore a name and not dead code. The
    /// ports of an annotation region are not in this list: a rewrite may remove one, and the
    /// published graph then holds that entry as "none" (src/kernel/runtime/graph.cpp, the encoder).
    bool namesNode(gc_node_ref_t id) const;
    /// The statements written directly after `id` follow what `id` followed: the block's chain
    /// closes over a node the graph loses (docs/design/evaluation/evaluation.cn.md 7, removing a
    /// node splices the orderings that pass through it). The control edge names the same pair
    /// beside the sync edge, so a consumer that reads only that kind keeps reading the chain
    /// (src/kernel/runtime/graph_edges.cpp, `checkSyncEdges` is what reads the sync edge back). A
    /// successor whose predecessor belongs to another block heads its own block's chain instead: a
    /// sync edge never leaves the block it joins (docs/design/graph-model/model.cn.md 5.2).
    /// eraseNode calls this itself, so no erasure leaves a hole; a rewrite that erases the node
    /// through its own path calls it before the edges go.
    void closeChainOver(gc_node_ref_t id);
    /// Hands the chain place `id` had in its block to `tail`: the statements written after `id` are
    /// written after `tail`, and `tail` is written after what `id` followed when it stands in no
    /// chain of its own (docs/design/evaluation/evaluation.cn.md 7, 4). The node that takes the
    /// place is the last statement of the code that replaces `id` -- the tail of a taken branch arm
    /// or of an inlined body: what the block's value reads, or, when that value carries no chain of
    /// its own (a void block, a constant), the last statement of that block's chain
    /// (docs/design/graph-model/model.cn.md 5.3).
    ///
    /// A rewrite that replaces a statement by a node of the same region can call takeStatementPlace
    /// instead. This is the other case: the replacing code keeps a block of its own (a branch arm,
    /// the body of an inlined call), and a sync edge never leaves the region of its block (4.6), so
    /// the place is handed over rather than closed over `id`. Handing it over is what keeps the
    /// replacing code reachable from the graph's result: the chain is what says a statement runs
    /// (docs/design/evaluation/evaluation.cn.md 1), and closing the chain over `id` steps over that
    /// code.
    ///
    /// `how` says whether that block survives the rewrite. A caller splicing code it keeps -- an
    /// inlined body -- keeps it, and then a statement of *another* block cannot follow `tail`: it
    /// does not run whenever `tail` runs (src/kernel/runtime/branch_arms.cpp refuses exactly that
    /// graph, docs/design/graph-model/model.cn.md 5.4), so it heads its own block's
    /// chain instead -- the same sentence `closeChainOver` applies to a predecessor of another
    /// block. A caller that dissolves the block in the same rewrite -- a pruned branch, whose arm's
    /// code becomes the block's code when `eraseNode` re-parents its regions -- hands the place
    /// over normally, because by the time the graph is committed the two ends are statements of one
    /// block. The distinction is the caller's to make: it is the only place that knows whether the
    /// region outlives the rewrite, and it says so with `PlaceHandover`.
    void handChainPlaceTo(
        gc_node_ref_t id, gc_node_ref_t tail, PlaceHandover how = PlaceHandover::KeepsItsBlock);
    /// Hands the chain place `gone` had in its block over to the effect chain `effects`, given in
    /// the order the effects run (source order is creation order). The effects become one chain of
    /// the block: each is written after the one before it; an effect of another sync block, or one
    /// computed after the one before it, keeps its own place and is not chained. The chain `gone`
    /// stood in reaches the first effect and the statements written after `gone`, or the block's
    /// value, follow the last; what `gone` was ordered after orders the last effect as well. A
    /// structural statement -- a branch or a loop that owns a region -- is one station of the
    /// chain, and the effects inside its regions are not members of `effects`
    /// (docs/design/evaluation/evaluation.cn.md 4: the block sees the region's owner). Waits on
    /// writes stay beside the place (docs/design/evaluation/resources.cn.md 7).
    ///
    /// A caller that removes a node and keeps the effects that ran for it hands them here: the
    /// effects `gone` was the last reader of (a gate being dissolved, a node replaced by a
    /// constant), or the statements of the body of a call it replaces (an inline splice). `how`
    /// says whether the effects keep a block of their own (`KeepsItsBlock`, an inlined body) or the
    /// same rewrite dissolves it (`DissolvedIntoIdsBlock`, a pruned branch). Returns the last
    /// effect that took the place, or `kInvalidNodeRef` when no effect was handed over.
    gc_node_ref_t handEffectChainOver(
        gc_node_ref_t gone, std::span<const gc_node_ref_t> effects,
        PlaceHandover how = PlaceHandover::KeepsItsBlock);
    /// The node `newId` takes the place `oldId` had in its block's chain: the statements written
    /// after `oldId` are written after `newId`, and `newId` is written after what `oldId` followed
    /// (docs/design/evaluation/evaluation.cn.md 7: a replacement transfers the replaced node's
    /// orderings to its replacer). A non-statement value between a predecessor and a successor is
    /// wrapped in a GATE that takes the chain place. A rewrite that puts a node it built where a
    /// statement stood calls this before erasing the statement; a node already in a chain keeps
    /// that place.
    ///
    /// The same clause covers the order edges that met at `oldId`: they meet at `newId` instead,
    /// in both directions (replaceOrderEdgesAt). A node that stood in no chain still hands its
    /// order edges over -- the clause is about replacing a node, not about sync blocks.
    void takeStatementPlace(gc_node_ref_t oldId, gc_node_ref_t newId);
    /// A node `gone` is no longer there: the nodes that waited on it wait on the exits that took
    /// its place instead. `exits` names those exits -- the statements that write where it wrote, in
    /// an inlined body every write its chain ends in -- and a waiter waits on every one of them:
    /// the writes they stand for need not be ordered among themselves, and each wait it had on
    /// `gone` is replaced by all of them. A waiter keeps its other waits and its place; only its
    /// wait on `gone` goes. When nothing takes the node's place, the waiters wait on what `gone`
    /// itself waited on. A statement that merely followed `gone` in its chain is not a waiter: its
    /// place is handed over by the caller (`handChainPlaceTo`, `takeStatementPlace`,
    /// `closeChainOver`). Called by those three places and by a splice that knows the writes its
    /// body ends in; a waiter whose wait edge would become a second place for it is left with the
    /// waits that are waits and no second link.
    void redirectWaitsOver(gc_node_ref_t gone, std::span<const gc_node_ref_t> exits);
    /// The order edges that met at `oldId` meet at `newId`: what ordered `oldId` orders `newId`,
    /// and what `oldId` ordered is ordered by `newId` (docs/design/evaluation/evaluation.cn.md 7).
    /// An edge whose other end lies outside `newId`'s region is dropped rather than moved: an
    /// ordering never leaves the region that holds it. Called by takeStatementPlace; a rewrite that
    /// replaces a node without giving it the replaced node's place calls it itself.
    void replaceOrderEdgesAt(gc_node_ref_t oldId, gc_node_ref_t newId);
    /// The order edges that passed through `id` survive it: a node ordered after `id` is ordered
    /// after what `id` was ordered after (A -> B -> C becomes A -> C;
    /// docs/design/evaluation/resources.cn.md docs/design/evaluation/evaluation.cn.md 7). eraseNode
    /// calls this itself, before the node's own runs go, so no erasure leaves the ordering around
    /// the node expressed by nothing.
    void spliceOrderEdgesOver(gc_node_ref_t id);
    void setNormInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs);
    void setWithInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs);
    /// The edit surface of a node's port list (docs/design/graph-model/model.cn.md 5.1): the ports
    /// of a node are one ordered list whose `withStart` first port has the context role, so the
    /// only edit that can express "insert or replace port 2" is the whole list. Value-based edits
    /// (replaceInput, unlinkInput) stay for a rewrite that only swaps or drops one producer.
    void setPorts(
        gc_node_ref_t id, std::span<const gc_node_ref_t> ports,
        std::span<const gc_node_ref_t> withPorts);
    /// Order predecessors as a whole list (DraftEdgeKind::Order). One whole-list edit rather than
    /// add/remove-one, because validity is a property of the list: it is the resource order the
    /// node executes in, and a half-edited list is a state the seal check forbids.
    void setOrderInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs);
    /// The next order predecessor of `id`, in the order it is written (`predecessor` before
    /// `id`); refuses a self edge and one the node already has.
    bool appendOrderDependency(gc_node_ref_t id, gc_node_ref_t predecessor);
    /// Sync predecessors as a whole list (DraftEdgeKind::Sync). Like the order list, validity is a
    /// property of the list -- it is a chain of the statements one `sync` block writes, and the
    /// chain's tail is what the block's value reads -- so it is edited as a whole.
    void setSyncInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> inputs);
    /// Writes the inputs of `made` as the images of the inputs `ref` holds in `source`: each run of
    /// the input table -- the normal ports, the context ports, the order predecessors and the sync
    /// predecessors -- is mapped through `image` and written to the same run of `made`. `image`
    /// answers the node of this graph standing for an input, or `kInvalidNodeRef` when it stands
    /// for none; then nothing is written and the answer is false. A copy of a node of another
    /// graph (`GraphTransaction::copy`) asks this instead of reading the runs itself, so which
    /// runs the table has stays here with the declaration of the table.
    template <class Image>
    bool setInputsFrom(
        const GCGraph &source, gc_node_ref_t ref, gc_node_ref_t made, const Image &image) {
        const auto mapped = [&](std::span<const gc_node_ref_t> ins,
                                std::vector<gc_node_ref_t> &out) -> bool {
            out.clear();
            out.reserve(ins.size());
            for (const gc_node_ref_t in : ins) {
                const gc_node_ref_t img = image(in);
                if (img == kInvalidNodeRef) {
                    return false;
                }
                out.push_back(img);
            }
            return true;
        };
        std::vector<gc_node_ref_t> norm, with, order, sync;
        if (!mapped(source.normInputsOf(ref), norm) || !mapped(source.withInputsOf(ref), with) ||
            !mapped(source.orderInputsOf(ref), order) || !mapped(source.syncInputsOf(ref), sync)) {
            return false;
        }
        if (!norm.empty()) {
            setNormInputs(made, norm);
        }
        if (!with.empty()) {
            setWithInputs(made, with);
        }
        if (!order.empty()) {
            setOrderInputs(made, order);
        }
        if (!sync.empty()) {
            setSyncInputs(made, sync);
        }
        return true;
    }
    /// Writes the place of `id` in its chain -- the sync predecessors that are its chain link,
    /// keeping the sync predecessors that are its waits beside the chain (a read's wait on a write,
    /// resources.cn.md 7; an effect of an inlined body waiting on the statement before the call,
    /// docs/design/evaluation/evaluation.cn.md 4). A wait is not a place: rewiring a statement in
    /// its chain does not end its wait on a write it reads.
    void setChainInputs(gc_node_ref_t id, std::span<const gc_node_ref_t> chain);
    /// The sync predecessors of `id` that are its place in the chain: the chain link (for a GATE,
    /// the statements it waits on). `kInvalidNodeRef` for a node not in a chain.
    std::vector<gc_node_ref_t> chainPredecessorsOf(gc_node_ref_t id) const;
    /// The sync predecessors of `id` that are waits beside the chain (`readsWaitOnWrite`): the
    /// edges that are not its place. A read's wait on a write, and an inlined body's effect waiting
    /// on the statement before the call.
    std::vector<gc_node_ref_t> writeWaitsOf(gc_node_ref_t id) const;
    /// Whether `user` is a statement written after `pred` in their block's chain: the chain
    /// predecessor of `user` is `pred`. A read that waits on `pred`'s write, or an effect of an
    /// inlined body that waits on the statement before the call, is not one.
    bool isChainFollowerOf(gc_node_ref_t pred, gc_node_ref_t user) const;
    /// Carries a wait from `earlier` to `later` to the node that takes an erased node's place: a
    /// read waits on every earlier write it reads, and the code that stands where the erased node
    /// stood carries that wait (resources.cn.md 7). The two endpoints are brought to the same
    /// block first: a node inside a chosen region (an arm, a round, a filter) stands for its
    /// region's owner in the block around it (`decidingRegionOf`, `decidingOwnerOf`, the reading
    /// the front end writes region effects with). `syncWaitOf` is the one judge of whether the
    /// pair is a wait at all; a pair that is none, or still of different blocks after the owners
    /// are put in their place, writes no edge.
    bool carryWaitEdge(gc_node_ref_t earlier, gc_node_ref_t later);
    /// Makes `predecessor` the statement written before `id` in the same `sync` block; refuses a
    /// self edge. A node has at most one: the block is a chain.
    bool setSyncPredecessor(gc_node_ref_t id, gc_node_ref_t predecessor);
    /// Joins two chain fragments. A non-statement value that already has a predecessor hands the
    /// continuation to a GATE instead of becoming a non-statement in the middle of the chain.
    /// Returns the predecessor's actual exit, which is that GATE when one was needed.
    gc_node_ref_t appendChainStatement(gc_node_ref_t id, gc_node_ref_t predecessor);
    /// Moves a pure value out of the middle of a chain, putting its incoming and outgoing waits
    /// on a GATE that reads it. A terminal block value keeps its own incoming wait.
    size_t normalizeChainPlaces();
    /// `role` says which port of the one data edge kind the input is (the default is the ordinary
    /// argument role); every other kind ignores it.
    void appendInput(
        DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t inputId,
        PortRole role = PortRole::Normal);
    /// Makes `user` run after `pred` without a chain of its own to put the wait on: a rewrite that
    /// removes a node hands its waits to the nodes that waited on it with this. A GATE waits on a
    /// statement of its block with a sync edge (the gate is where a block or a region hands its
    /// value on, and the wait is what keeps `pred` used); any other node is ordered after `pred`
    /// with an order edge, which says nothing when the two ends are not both effects or faulting
    /// nodes (the encoder drops it there) and is moved onto the owners of the regions it crosses at
    /// commit. False when the wait is already there or `user` is `pred`.
    bool appendWait(gc_node_ref_t user, gc_node_ref_t pred);
    bool unlinkInput(
        DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t inputId,
        PortRole role = PortRole::Normal);
    void replaceInput(
        DraftEdgeKind kind, gc_node_ref_t userId, gc_node_ref_t oldInputId,
        gc_node_ref_t newInputId, PortRole role = PortRole::Normal);
    void replaceAllNormUses(gc_node_ref_t oldId, gc_node_ref_t newId);
    void replaceAllWithUses(gc_node_ref_t oldId, gc_node_ref_t newId);
    void replaceAllOrderUses(gc_node_ref_t oldId, gc_node_ref_t newId);
    /// The graph's own names for the point where a computation completes -- its entry and exit,
    /// and the PICK/JOIN pairing -- move from `oldId` to `newId`, for a node that stands where
    /// another one stood. The value names (`output`, `return`, a region's result) are
    /// `replaceAllValueUses`'s.
    void replaceCompletionRefs(gc_node_ref_t oldId, gc_node_ref_t newId);
    void replaceAllValueUses(gc_node_ref_t oldId, gc_node_ref_t newId);
    /// Removes GATEs that wait on nothing (no sync predecessor): such a gate only forwards its
    /// value, so its users read the value directly. Rewrites that remove what a gate waited on (a
    /// pruned branch, a constant an inlined gate was ordered after) leave them behind. A gate that
    /// is the head or tail of a branch arm is kept; when it waits on nothing it is made to wait on
    /// its PICK. Returns the number removed.
    size_t dissolveUnorderedGates();
    /// Writes every order edge that reaches into a control region on the node that owns that
    /// region (docs/design/graph-model/model.cn.md 5.2): an arm or a part of a loop runs as a whole
    /// with its PICK or LOOP, so the order it has with the code around it is an order on that
    /// node. A rewrite that moves a node -- into an arm, into a part of a loop, out of one --
    /// moves the nodes its order edges name with it, and the two ends can end up in regions the
    /// other does not share; the edge keeps saying what it said, on the owner. An edge whose two
    /// ends come out as one node is dropped: the owner runs before the code inside it. Returns
    /// the number of nodes whose order edges it rewrote.
    size_t rehomeOrderEdges();
    bool chainReachesBlockValue(gc_node_ref_t id) const;
    /// Whether `from` runs after `target`: `target` is reached from `from` along the inputs of
    /// the edge kinds named. The answer is exact -- every node is visited once, so the cost is
    /// the number of edges and the walk always ends -- and it is never a guess: a caller that
    /// writes an edge only where this answers no can rely on a no, and one that writes it only
    /// where it answers yes can rely on a yes. `All` is every kind the cycle check follows;
    /// `DataAndSync` leaves the order edges out, for a caller whose question is about the chain.
    enum class WaitEdges { All, DataAndSync };
    bool waitsOn(gc_node_ref_t from, gc_node_ref_t target, WaitEdges edges = WaitEdges::All) const;
    /// Removes chain GATEs left with no value user, no sync successor, and no block result.
    size_t eraseOrphanedChainGates();
    void setNodeDataType(gc_node_ref_t id, camel::core::type::Type *type);
    void setNodeDataIndex(gc_node_ref_t id, gc_slot_idx_t dataIndex);
    void setNodeRuntimeFlags(gc_node_ref_t id, uint8_t runtimeFlags);
    /// Marks LOOP or EACH node `id` as making the terminal record `(terminal, delivered rounds)`
    /// instead of the sequence of its rounds' values (kGCNodeFlagTerminalRecord). The node's value
    /// type is the record type, `(terminalType, int64)`; the loop's state storage and body result
    /// stay what they were. A producer that builds a terminal-mode loop calls this; the source
    /// syntax never does. Asserts that `id` is a LOOP or EACH node.
    void markTerminalRecord(gc_node_ref_t id);
    /// Gives LOOP node `id` `count` collection slots (camel/runtime/loop.h): its body must then
    /// return the next state followed by the values to collect, and its value type must name the
    /// state and one array per slot. The front end calls this for a loop that collects a value
    /// each round (a declared state, a head of no state whose body gives a value, a body ending
    /// in a spread), and so does a graph producer that builds such a node. Asserts that `id` is a
    /// LOOP node.
    void setLoopCollectionCount(gc_node_ref_t id, uint32_t count);
    /// Makes LOOP node `id` take its elements from the interval `(from, to)` rather than from an
    /// array (camel::core::LoopIterableForm): its first Norm input is then the pair of the two
    /// bounds, and a round takes `from + round` while `round < to - from`. The front end calls
    /// this for `for i in a..b` (design principles 6.2: the compiler fuses the interval, without
    /// materialising an array); no graph producer of a library does. Asserts that `id` is a LOOP
    /// node.
    void setLoopIterableInterval(gc_node_ref_t id);
    /// Regions (GCRegion). Region 0 is the body and the draft makes it when it is made, so the
    /// table always holds the body and then the other regions; ids are not reused.
    size_t regionCount() const { return regions_.size(); }
    /// The region `id`.
    ///
    /// Region 0 is **the body**, and it is a record of this draft like any other: the draft is
    /// made with it, `clearRegions` keeps it, and `nodeRegion` answers 0 for every node that is in
    /// no other. So "which region encloses this node" has an answer, and the answer is a region
    /// the draft holds -- nothing here makes one up. Any id the draft does not have is a `GUARD`
    /// failure, and the `GUARD` stays in every build: a build that reads past the end of the table
    /// without saying anything is one where only a Debug build's standard library would object
    /// (a walk of the regions once read `regions_[0]` of an empty table in Release, bound the
    /// reference, never read through it and passed, while Debug aborted).
    const GCRegion &region(uint32_t id) const {
        GUARD(
            id < regions_.size(),
            std::format(
                "A draft names a region by id, and this one has {}: id {} is neither the body, "
                "which is region 0, nor a control region it carries.",
                regions_.size(),
                id));
        return regions_[id];
    }
    size_t regionPortCount() const { return regionPorts_.size(); }
    gc_node_ref_t regionPort(size_t index) const { return regionPorts_[index]; }
    std::span<const gc_node_ref_t> regionPortsOf(uint32_t id) const {
        const GCRegion &record = region(id);
        return {regionPorts_.data() + record.portBegin, record.portCount};
    }
    /// The equivalences between the nodes of the draft (writings.h): the draft is not in the
    /// executable state while there are any. Until they are extracted, the nodes can only be
    /// added to: every member that changes or removes a node refuses (std::logic_error),
    /// except inside a WritingScope, which the engine of writings.h opens.
    std::span<const WritingUnion> writings() const { return writings_; }
    void setWritings(std::vector<WritingUnion> log);
    /// True while the draft carries values with several writings and no scope has opened the
    /// edits that state allows: the state a saturation leaves behind, and the one an extraction
    /// takes the draft out of. A graph encoded in it is not the graph a commit reads, so the
    /// member that writes a node's record asks this before it asks for a payload.
    bool carriesSeveralWritings() const { return !writings_.empty() && writingScope_ == 0; }
    /// What an action rule's block is doing while the engine runs it (graph-editing README 16.2):
    /// the mode its graph operations judge themselves by, and the node the application rewrites.
    /// The engine sets it before the call and clears it after; outside a block it is `None`.
    /// A rewrite's block edits the draft as an `edit` block does. A saturation's block adds
    /// writings and merges classes; an operation that would rewire or erase fails on the spot, and
    /// the application is dropped.
    enum class ActionMode : uint8_t { None, Rewrite, Saturate };
    ActionMode actionMode() const { return actionMode_; }
    gc_node_ref_t actionRoot() const { return actionRoot_; }
    void beginAction(ActionMode mode, gc_node_ref_t root) {
        actionMode_ = mode;
        actionRoot_ = root;
    }
    void endAction() {
        actionMode_ = ActionMode::None;
        actionRoot_ = kInvalidNodeRef;
    }
    class WritingScope {
      public:
        explicit WritingScope(GraphDraft &draft) : draft_(draft) { ++draft_.writingScope_; }
        ~WritingScope() { --draft_.writingScope_; }
        WritingScope(const WritingScope &)            = delete;
        WritingScope &operator=(const WritingScope &) = delete;

      private:
        GraphDraft &draft_;
    };
    /// The region node `id` is in: 0 is the body, which every node the draft holds is in unless a
    /// control region holds it. An `id` the draft does not hold (erased, or never a node of it) has
    /// no region at all: it is not answered as 0, because 0 names the body, a region that exists.
    /// Asking for it fails (`GUARD`), so "which region" has an answer or none, never a wrong one.
    uint32_t nodeRegion(gc_node_ref_t id) const;
    void setNodeRegion(gc_node_ref_t id, uint32_t region);
    /// Brings a node the draft does not hold yet into it and returns its draft id.
    ///
    /// A draft is written copy on write: a node an edit does not touch has no draft record, and
    /// `node()` answers null for it. This asks for such a node: a draft id if it is already here, a
    /// fresh copy of it when the graph the draft was made over holds it, and a named error when
    /// neither does -- a ref that belongs to no graph this draft knows is the caller's mistake, not
    /// an empty answer. A node whose payload refers to another node or graph is refused by name: it
    /// cannot be brought in on its own (`cloneRuntimeGraphIntoDraft` brings the whole graph in).
    gc_node_ref_t ensureDraftNode(gc_node_ref_t sourceRef);
    /// A new region in `parent`; for a control region the node that owns it and its index.
    uint32_t addRegion(
        GCRegionKind kind, uint32_t parent, gc_node_ref_t owner = kInvalidNodeRef,
        uint32_t index = 0);
    /// An Inline region: the body of `callee`, which replaced the call `callSite`.
    uint32_t addInlineRegion(uint32_t parent, GraphId callee, gc_node_ref_t callSite);
    void setRegionResult(uint32_t id, gc_node_ref_t result);
    /// Whether the region's exit yields one value or a run of elements (`GCRegionExit`): the one
    /// record the array delivery and the stream delivery both read.
    void setRegionExit(uint32_t id, GCRegionExit exit);
    GCRegionExit regionExit(uint32_t id) const;
    void setRegionPorts(uint32_t id, std::span<const gc_node_ref_t> ports);
    void setRegionOrigin(uint32_t id, uint32_t origin);
    /// `name` is the interned name of the function when the caller has it (a copy of a region), 0
    /// when it is to be read from the callee's graph as the region is made.
    void setRegionInline(uint32_t id, GraphId callee, gc_node_ref_t callSite, uint32_t name = 0);
    void setRegionAttrs(uint32_t id, uint32_t attrs);
    void setRegionParams(uint32_t id, const camel::core::type::FunctionType *params);
    /// The control regions that node `id` owns end with it: what they held is in the region
    /// around them, and the regions inside them are inside that one. (Done by eraseNode.)
    void dissolveRegionsOf(gc_node_ref_t id);
    /// Ends the region `id` (unless `keepRegion`) and the regions inside it; nodes that are still
    /// in them go to the region around.
    void retireRegion(uint32_t id, bool keepRegion = false);
    /// What the editing primitive (`camel/runtime/branch_draft.h`) records when it begins a branch,
    /// when it closes one and when it gives one up. The encoder reads all three: a branch that was
    /// begun and is in neither ending list is refused. The begun list is what the question is
    /// asked about -- a draft also holds branches the front end wrote, and those are not this
    /// primitive's to account for.
    void noteBegunBranch(gc_node_ref_t pick);
    void noteFinishedBranch(gc_node_ref_t pick);
    void noteDiscardedBranch(gc_node_ref_t pick);
    const std::vector<gc_node_ref_t> &begunBranches() const;
    const std::vector<gc_node_ref_t> &finishedBranches() const;
    const std::vector<gc_node_ref_t> &discardedBranches() const;
    /// The region a node is put in when it is added without one (0: the body). The front end
    /// sets it to the arm it is writing; passes leave it alone.
    uint32_t insertRegion() const { return insertRegion_; }
    /// Which region a node is added into. A segment writes it and puts it back with everything
    /// else the draft itself holds (`UndoScalars`), so the write goes through the hook.
    void setInsertRegion(uint32_t region) {
        noteGraphWideEdit();
        noteOriginalScalars();
        insertRegion_ = region;
    }
    /// Whether a node that reads a node of a deeper control region moves into that region
    /// (inheritRegion). The front end places every node itself, so a read across the border
    /// of an arm is left for the validator to report.
    void setInheritsRegions(bool inherits) { inheritsRegions_ = inherits; }
    /// Sets the owner of a control region made before its PICK or LOOP node was.
    void setRegionOwner(uint32_t id, gc_node_ref_t owner, uint32_t index);
    /// The region `id` is in when it is not the body: a region made inside another region takes
    /// that region, and an edit that moves a region under another one says so here. `parent` may
    /// not lie inside `id`: a region cannot contain itself through its parent chain.
    void setRegionParent(uint32_t id, uint32_t parent);
    /// The region of arm `index` of the PICK `pick`; 0 when there is none.
    uint32_t armRegionOf(gc_node_ref_t pick, size_t index) const;
    /// The LoopCond or LoopBody region (`part`) of the LOOP node `loop`; 0 when it has none.
    uint32_t loopRegionOf(gc_node_ref_t loop, GCRegionKind part) const;
    /// Makes the region `id` the body of the graph: its nodes are in region 0, the regions in it
    /// are in region 0, and the regions around it end. For a draft that is only the content of
    /// that region (outlining).
    void flattenRegion(uint32_t id);
    /// Drops every region: all nodes are in the body.
    void clearRegions();
    /// True when `inner` is `outer` or lies in it.
    bool regionWithin(uint32_t inner, uint32_t outer) const;
    /// True when node `id` lies in a copy that was inlined from the function `callee` is a version
    /// of (an Inline region around it says the body came from that graph, at any depth). The
    /// inline source is the history the inliner reads: a call of a function inside an inlined copy
    /// of that function is not inlined again, or the copy would contain a copy of itself (design
    ///  9.4, the inline history). A type specialization counts as a version of the function it
    /// refines the types of; a value specialization (a fixed-length unrolling, different
    /// constants) is a callee of its own.
    bool inlinedCopyOf(gc_node_ref_t id, const GCGraph *callee) const;
    /// Source origin of node `id` (see DraftNodeHeader::origin).
    uint64_t nodeOrigin(gc_node_ref_t id) const;
    /// The origin of the first live node that has one, 0 when none has: where to report
    /// something about the graph as a whole when its definition is not known.
    uint64_t firstNodeOrigin() const;
    void setNodeOrigin(gc_node_ref_t id, uint64_t origin);
    /// The origin a pass bound to node `id` while this draft was being built, 0 when none was. The
    /// record belongs to the draft, so it is gone with the draft: a later draft that reuses the
    /// number has nothing here to read.
    uint64_t boundNodeOrigin(gc_node_ref_t id) const;
    void setBoundNodeOrigin(gc_node_ref_t id, uint64_t origin);
    /// How many nodes a pass bound an origin to in this draft: a reading for the tests that the
    /// record is the draft's, not a value anything compiles from.
    std::size_t boundNodeOriginCount() const;
    /// Numeric permissions of node `id` (see DraftNodeHeader::permissions).
    camel::core::sem::PermissionMask nodePermissions(gc_node_ref_t id) const;
    void setNodePermissions(gc_node_ref_t id, camel::core::sem::PermissionMask permissions);
    /// Attributes of node `id` (camel/core/node_attrs.h; see DraftNodeHeader::attrs).
    uint32_t nodeAttrs(gc_node_ref_t id) const;
    void setNodeAttrs(gc_node_ref_t id, uint32_t attrs);
    /// The source name of the value at node `id` (camel::core::SymId), camel::core::kEmptySym
    /// when it has none. Cold metadata: it never enters a frozen graph's columns
    /// (GCGraph::nodeName).
    uint32_t nodeName(gc_node_ref_t id) const;
    void setNodeName(gc_node_ref_t id, uint32_t name);
    void rewriteNode(gc_node_ref_t id, const DraftNodeInit &init);
    void appendNormPort(gc_node_ref_t id);
    /// The ordinary parameter ports as one list: the write a block makes of `d.ports`, whole
    /// (`d.ports = [...]`) or with one entry put (`d.ports[i] = p`). The signature is not written
    /// here, for the reason `appendNormPort` gives: a parameter is two statements about one
    /// thing, and the block's own head states the declaration the commit publishes.
    void setNormPorts(std::span<const gc_node_ref_t> ports);
    void appendWithPort(gc_node_ref_t id);
    void appendClosureNode(gc_node_ref_t id);
    void removeNormPort(gc_node_ref_t id);
    void removeWithPort(gc_node_ref_t id);
    void removeClosureNode(gc_node_ref_t id);
    void setEntryNode(gc_node_ref_t id) {
        noteOriginalScalars();
        ++mutations_;
        entry_ = id;
        noteEditedNode(id, true);
    }
    void setExitNode(gc_node_ref_t id) {
        noteOriginalScalars();
        ++mutations_;
        exit_ = id;
        noteEditedNode(id, true);
    }
    void setOutputNode(gc_node_ref_t id) {
        noteOriginalScalars();
        ++mutations_;
        output_ = id;
        noteEditedNode(id, true);
    }
    void setReturnNode(gc_node_ref_t id, GCReturnKind kind) {
        noteOriginalScalars();
        ++mutations_;
        returnNode_ = id;
        returnKind_ = kind;
        noteEditedNode(id, true);
    }
    gc_slot_idx_t allocateRuntimeSlot(camel::core::type::Type *type);
    /// Adds a static slot for a value the caller made, whose count the slot takes; `borrowed` is
    /// true for a value another holder keeps, which the slot retains a count for instead.
    size_t appendStaticSlot(slot_t value, camel::core::type::Type *type, bool borrowed = false);
    /// Makes the constant node that holds `value` under `type`. The value must be what `type`
    /// takes: a word of another kind is refused here, at the caller (the reading names the
    /// caller's `site`), rather than stored under a type it would later be read through
    /// (`camel/core/rtdata/slot_contract.h`). The caller hands over the count the value was made
    /// with; a value another holder keeps is materialized through `materializeBorrowedStaticValue`.
    gc_node_ref_t materializeStaticValue(
        slot_t value, camel::core::type::Type *type, uint8_t runtimeFlags = 0,
        const std::source_location &site = std::source_location::current());
    /// Makes the constant node that holds `value` under `type` for a value the draft does not hold
    /// the count of: a constant read from another graph or draft (a rewrite copying a constant). A
    /// draft that holds slot counts retains a count for the new slot, so the holder the value was
    /// read from keeps its own and the graph pool this draft becomes can give the new count back.
    gc_node_ref_t materializeBorrowedStaticValue(
        slot_t value, camel::core::type::Type *type, uint8_t runtimeFlags = 0,
        const std::source_location &site = std::source_location::current());
    void setStaticSlot(size_t index, slot_t value);
    void addDependency(GraphId graph);
    void addSubGraph(GraphId graph);
    void addStaticGraphRef(GraphId graph);
    void addRuleGraphRef(GraphId graph);
    /// Records a rule named by environment-table key (`kGraphRefRule` by name), once per key.
    void addRuleGraphNameRef(camel::core::SymId name);
    void addLineageRef(GraphId graph);

    /// Encodes the draft into a graph. The by-value references become the target graphs
    /// themselves, resolved in `resolveIn` (the program whose graph table the draft's reference
    /// ids name); a draft decoded from a program answers through its own program, and a draft of
    /// no program needs the caller to name the program it belongs to.
    GCGraph *encode(
        const std::string &mangledName, const std::string &name,
        const Program *resolveIn = nullptr) const;

    /// Binds the by-value entries of `graph` (built by `encode`) that the encoder left without a
    /// graph because the target was not in the program it resolved against, to the graphs
    /// `program` holds under the ids this draft's reference table names. A pass that makes a batch
    /// of graphs naming one another (a device copy calling another device copy) encodes each graph
    /// before every target it names is in the program; once they all are, this finishes those
    /// references, each at the slot its id has in the table. A target `program` still does not
    /// hold leaves its entry empty for a later call.
    void bindForwardReferences(GCGraph *graph, const Program &program) const;

    /// The by-name entries of the reference table an `encode` of this draft builds, in its order:
    /// the names its live nodes call by, the environment-table keys of the function values its
    /// static slots hold written by name (`Function::nameSym()`), and the keys its rule entries
    /// name (`ruleNames`, `kGraphRefRule`; a rule tag is a fact on the declaration, kept while the
    /// draft carries the tag, not a name a live node calls). `live`, when given, is the slot table
    /// the encode keeps (`liveStaticSlots`), so the entries are exactly the values the new graph
    /// holds; a draft encoded whole passes none and still counts its live nodes. The decoded
    /// reference table is only the index of the payloads (`payloadRefNames_`): a callee name it
    /// carries that no live node calls and no live slot holds is a name the graph read once and
    /// reads no more. The role says what the name is read for: a callee key is `kGraphRefCallee`,
    /// a function constant's key `kGraphRefStatic`, a rule's key `kGraphRefRule`; a key used for
    /// two of them is one entry carrying both roles. The name is the value's own: whether a node
    /// reads the slot as a value or calls it does not decide the table, so a slot a commit keeps
    /// as a value (`keepValueHeldFunctions`) still carries its keys -- the same walk, and the same
    /// entries, as the draft's own encode.
    std::vector<GCGraphRef> namedReferenceEntries(const std::vector<bool> *live = nullptr) const;

    /// Visits every name this draft resolves through its environment table: the names its nodes
    /// call by, the environment-table keys of the function values its live static slots hold
    /// written by name, and the keys its rule entries name (`ruleNames`), as
    /// `namedReferenceEntries`. One place answers "which names does this graph resolve" beside
    /// `GCGraph::forEachNamedReference`, so a reader that follows names asks this and not the
    /// nodes alone: a by-name function value is no node's callee, and a rule is no node's callee
    /// either. The visitor receives the encoded key.
    template <typename Visitor>
    void forEachNamedReference(Visitor &&visit, const std::vector<bool> *live = nullptr) const {
        for (const GCGraphRef &entry : namedReferenceEntries(live)) {
            visit(entry.name);
        }
    }

  private:
    /// The reference table an `encode` of this draft builds, in its order: the entries a caller
    /// binds later (`bindForwardReferences`) take their ids from it.
    std::vector<GCGraphRef> referenceTable() const;

    /// The view `view()` answers, made on the first call and freed with the draft (`~GraphDraft`,
    /// defined beside the frozen graph's destructor: runtime/graph.cpp). Kept as an opaque pointer
    /// because the adapter names this type, so this header cannot hold one.
    mutable const void *viewCache_ = nullptr;

    static gc_node_ref_t
    translateNodeRef(gc_node_ref_t sourceRef, const std::vector<gc_node_ref_t> &sourceToDraft);
    static size_t payloadBytesForSourceNode(const GCGraph *graph, gc_node_ref_t sourceRef);

    DraftNode *createDecodedNode(
        const GCGraph *graph, gc_node_ref_t sourceRef,
        const std::vector<gc_node_ref_t> &sourceToDraft);
    DraftNode *rebuildNode(gc_node_ref_t id, const DraftNodeInit &init);
    void replaceNodeStorage(gc_node_ref_t id, DraftNode *node);
    void removeUserRef(gc_node_ref_t id, gc_node_ref_t userId, DraftEdgeSlot slot);
    void appendUserRef(gc_node_ref_t id, gc_node_ref_t userId, DraftEdgeSlot slot);
    /// A node that reads a node of a control region (an arm, a loop part) is in that region, or in
    /// one inside it: it cannot run before what it reads. A merge reads the results of its arms and
    /// a LOOP those of its parts; they stay where the branch or the loop is. Only a value read
    /// moves a node (docs/design/graph-model/model.cn.md 5.2): an order or a control edge says when
    /// the user runs, not what it reads, so it leaves the user where it was written.
    void inheritRegion(gc_node_ref_t input, gc_node_ref_t user, DraftEdgeSlot slot);
    std::span<const gc_node_ref_t> usersOf(gc_node_ref_t id, DraftEdgeSlot slot) const;
    std::vector<gc_node_ref_t> &userListOf(gc_node_ref_t id, DraftEdgeSlot slot);
    std::span<gc_node_ref_t> mutableInputs(DraftNode *node, DraftEdgeSlot slot);
    /// The inputs of a node for a `(kind, role)` pair, and the whole-list edit of them: the
    /// entry points of the public API that name an edge kind rather than a storage slot.
    std::span<const gc_node_ref_t>
    inputsOf(gc_node_ref_t id, DraftEdgeKind kind, PortRole role) const;
    void setInputs(
        gc_node_ref_t id, DraftEdgeKind kind, PortRole role, std::span<const gc_node_ref_t> inputs);
    /// Adds `inputId` at the end of the `slot` inputs of `userId`, in place when the node's
    /// storage has room.
    void appendInputEntry(gc_node_ref_t userId, DraftEdgeSlot slot, gc_node_ref_t inputId);
    void replaceValueStructuralRefs(gc_node_ref_t oldId, gc_node_ref_t newId);
    void replaceUsesInList(
        gc_node_ref_t ownerId, std::span<const gc_node_ref_t> users, gc_node_ref_t oldId,
        gc_node_ref_t newId, DraftEdgeSlot slot);
    GraphId payloadGraphAt(uint32_t index) const;
    void appendUniqueNodeRef(std::vector<gc_node_ref_t> &refs, gc_node_ref_t id);
    /// Records node `id` in the list of its kind when that kind has one (see gateIds_).
    void noteNodeKind(gc_node_ref_t id, GCNodeKind kind);

    GraphId id_           = kInvalidGraphId;
    GraphId outerGraphId_ = kInvalidGraphId;
    // program-holder-exempt: kept-by-another-root -- the group's program is the session's
    // (ProgramHold work_) or the pass's own; the draft is a view inside it.
    const Program *program_ = nullptr;
    /// The owner's answer for the draft of a graph this draft's calls name (`draftOfTarget`): the
    /// session that made the draft supplies it, and a draft made outside one holds none.
    std::function<const GraphDraft *(const camel::graph::Graph &)> draftOfTarget_;
    GraphId typeSpecializationRoot_ = kInvalidGraphId;
    uint8_t flags_                  = 0;
    std::string implKernelUri_;
    /// The unit whose cache hit left this declaration graph without a body (see
    /// `markCachedPlaceholder`): empty until a hit marks it, and never cleared, since a hit unit's
    /// graph is never built from source in this program.
    std::string cachedPlaceholderUnit_;
    bool nameComesFromSource_                  = true;
    uint32_t declarationFacts_                 = 0; // see declarationFacts()
    camel::core::type::FunctionType *funcType_ = nullptr;
    std::vector<camel::core::SymId> captureNames_;
    // The frame layout, by slot. It becomes a tuple type only when the draft is encoded, inside
    // the graph's own block (TupleType::constructFrameLayout).
    std::vector<camel::core::type::Type *> runtimeSlotTypes_;
    bool hasFrameLayout_ = false;
    DraftNodePool pool_;
    std::vector<GraphId> payloadGraphs_;
    std::vector<camel::core::SymId> payloadRefNames_; // aligned with payloadGraphs_
    std::unordered_map<GraphId, uint32_t> payloadGraphIndex_;
    std::unordered_map<camel::core::SymId, uint32_t> payloadNameIndex_;
    std::vector<DraftNode *> nodesById_;
    /// The origin a pass bound to a node, by node id: what the binding pass recorded for the node,
    /// beside the node header's own `origin`. Both are the draft's, so neither outlives it.
    std::unordered_map<gc_node_ref_t, uint64_t> boundNodeOrigins_;
    /// The written-slot index (`writtenSlots` above), built on the first question and kept in step
    /// with the writes this draft makes. A shared_ptr to an incomplete type: the index is defined
    /// where the write judgement lives (draft_writes.h), and a draft does not include that header.
    mutable std::shared_ptr<WrittenSlotsIndex> writtenSlots_;
    std::vector<std::unique_ptr<DraftUserLists>> users_; // by node id; null: no users
    /// The control region results an owner reads without an input port (a loop filter's test, a
    /// region JOIN's segment). Their owners are Normal readers of the result, as
    /// `controlRegionResultAddsNormalReader` states; this is derived from `regions_` and `users_`
    /// and rebuilt when either changes, so it is never journaled or rolled back.
    mutable uint64_t regionResultReadersBuilt_ = ~uint64_t{0};
    mutable std::vector<std::vector<gc_node_ref_t>> regionResultNormalReaders_;  // by result node
    mutable std::vector<std::vector<gc_node_ref_t>> normUsersWithRegionReaders_; // by node id
    mutable std::vector<uint64_t> normUsersWithRegionReadersBuilt_;
    std::vector<GCRegion> regions_; // region 0 (the body), made with the draft, then the others
    uint32_t insertRegion_ = 0;
    bool inheritsRegions_  = true;
    std::vector<gc_node_ref_t> regionPorts_;
    std::vector<WritingUnion> writings_;
    uint32_t writingScope_ = 0;
    ActionMode actionMode_    = ActionMode::None;
    gc_node_ref_t actionRoot_ = kInvalidNodeRef;
    void requireOneWriting(const char *what) const {
        if (!writings_.empty() && writingScope_ == 0) [[unlikely]] {
            refuseWithWritings(what);
        }
    }
    [[noreturn]] void refuseWithWritings(const char *what) const;
    std::vector<gc_node_ref_t> sourceRefsById_;
    std::vector<gc_node_ref_t> draftIdsBySourceRef_;
    gc_cnt_t liveNodeCount_ = 0;
    uint64_t revision_      = 0;
    bool decoded_           = false; // see keepsNodeIds()
    bool moduleRoot_        = false; // see isModuleRoot()
    const GCGraph *base_    = nullptr;
    uint64_t mutations_     = 0;
    uint64_t *refsEpoch_    = nullptr;
    /// This draft's identity (epoch()). Minted when the draft is made, before any node of it
    /// exists, and never changed: it is what a DraftNodeRef keeps so that the draft cannot be
    /// mistaken for the next one the allocator puts at the same address.
    const uint64_t epoch_ = nextDraftEpoch();
    void touchRefs() {
        ++revision_;
        if (refsEpoch_) {
            ++*refsEpoch_;
        }
    }
    // The nodes that are, or were, a GATE, by id, each once. Erased nodes stay in the list (ids are
    // not reused) and are skipped by whoever walks it. The rewrites that concern only this kind
    // walk the list instead of every node.
    std::vector<gc_node_ref_t> gateIds_;

    /// One segment's undo journal: what it changed outside its own appends. The records are kept
    /// per kind, so a rollback takes the *first* record a mark has of each kind -- the state the
    /// mark found -- instead of replaying later records over it. Every mark bumps `journalEpoch_`,
    /// which is what makes that first record per segment: a node written by the outer segment and
    /// again by an inner one is recorded once with the outer epoch and once with the inner one.
    struct UndoNode {
        gc_node_ref_t id = kInvalidNodeRef;
        DraftNodeHeader header{};
        std::vector<std::byte> tail; // the payload and the five input runs, as the node had them
        std::vector<gc_node_ref_t>
            users[kDraftEdgeSlotCount]; // its user lists, when the segment wrote them
        bool usersRecorded = false;
    };
    struct UndoRegions {
        std::vector<GCRegion> regions;
        std::vector<gc_node_ref_t> regionPorts;
    };
    struct UndoScalars {
        gc_node_ref_t entry      = kInvalidNodeRef;
        gc_node_ref_t exit       = kInvalidNodeRef;
        gc_node_ref_t output     = kInvalidNodeRef;
        gc_node_ref_t returnNode = kInvalidNodeRef;
        GCReturnKind returnKind  = GCReturnKind::None;
        uint64_t mutations       = 0;
        bool hasFrameLayout      = false;
        uint32_t insertRegion    = 0;
    };
    struct UndoPorts {
        std::vector<gc_node_ref_t> norm, with, closure;
    };
    /// The graph's own types, as the segment found them. `funcType_` is graph content a segment
    /// writes: a rewrite republishes the graph under another signature (`setFuncType`), a port that
    /// goes takes its parameter out of the signature with it (`removeNormPort`, `removeWithPort`),
    /// and the builder fills an open signature where it stands (`setOpenExitType`,
    /// `setOpenResources`). The other members are the same kind of state -- the frame layout a
    /// rewrite retypes, the capture names -- so one record holds them and one class of the
    /// self-check compares them, by content rather than by pointer (see `exitType` below). The
    /// closure type is not one of them: it is read from the capture ports, which the port record
    /// restores as a list and the node record as nodes:
    struct UndoTypes {
        camel::core::type::FunctionType *funcType = nullptr;
        /// What that signature *holds*, which is the half a segment can change without its pointer
        /// moving: an open signature is the function's identity while its body is built -- a
        /// recursive function names its own type before its result is known -- so it is filled
        /// where it stands (`OpenFunctionType::setExitType`, `setResources`) instead of being
        /// replaced by an interned copy. `exitType` is nullptr while the signature has no result
        /// type yet; `resources` is the signature the declaration publishes. A rollback writes
        /// these two back into the signature the record names, and the self-check compares them.
        camel::core::type::Type *exitType = nullptr;
        camel::core::sem::ResourceSignature resources;
        std::vector<camel::core::SymId> captureNames;
        std::vector<camel::core::type::Type *> runtimeSlotTypes;
        std::vector<camel::core::type::Type *> staticSlotTypes;
    };
    struct UndoLowLevel {
        size_t edits = 0;
        /// The edit record as the segment found it (`editNotes_`, `editCount_`, `editKinds_`): the
        /// record of an edit a rollback took back goes with the edit, or a commit would read the
        /// kinds and regions of a change that is not in the graph it publishes.
        size_t notes   = 0;
        size_t count   = 0;
        uint32_t kinds = 0;
    };

    bool journalOpen() const { return journalDepth_ != 0; }
    /// Rebuilds the derived readers a control region result has when its owner has no input edge to
    /// it, and the normal-user lists that add those readers to the draft's own answer.
    void cacheRegionResultReaders() const;
    /// Records `id` as the segment found it, once per segment: the body and its user lists.
    void noteOriginalNode(gc_node_ref_t id);
    void noteOriginalRegions();
    void noteOriginalScalars();
    void noteOriginalTypes();
    void noteOriginalPorts();
    void noteOriginalLowLevel();
    /// Puts one recorded node back at its own id: allocated again when the segment erased it, and
    /// written over the body that stands there when it did not.
    void restoreUndoNode(UndoNode &record);
    /// Drops the records after `mark` and restores what they held (the journal half of
    /// `rollbackTo`).
    void replayJournal(const Savepoint &mark);
    void dropJournal();
    std::vector<UndoNode> undoNodes_;
    std::vector<uint64_t> undoNodeEpoch_; // by node id: the epoch a node was last recorded in
    std::vector<UndoRegions> undoRegions_;
    std::vector<UndoScalars> undoScalars_;
    std::vector<UndoTypes> undoTypes_;
    std::vector<UndoPorts> undoPorts_;
    std::vector<UndoLowLevel> undoLowLevel_;
    uint64_t undoRegionsEpoch_  = 0;
    uint64_t undoScalarsEpoch_  = 0;
    uint64_t undoTypesEpoch_    = 0;
    uint64_t undoPortsEpoch_    = 0;
    uint64_t undoLowLevelEpoch_ = 0;
    uint64_t journalEpoch_      = 0;
    unsigned journalDepth_      = 0;
    /// Set while the journal is putting itself back: a restore writes bodies, and a body write is
    /// not an edit of the segment that is being rolled back.
    bool undoSuspended_ = false;
#ifdef NDEBUG
    SelfCheckMode selfCheck_ = SelfCheckMode::Off;
#else
    SelfCheckMode selfCheck_ = SelfCheckMode::Abort;
#endif
    std::optional<UndoClass> lastMismatch_;
    std::optional<UndoClass> skippedClass_;
    /// True when this class's hook must record nothing: the journal is open, it is not putting
    /// itself back, and the check's own test did not ask this class to be forgotten.
    bool journalSkips(UndoClass cls) const {
        return skippedClass_.has_value() && *skippedClass_ == cls;
    }

    /// What the commit checks read as the second half of their tier (see `lowLevelEdits`): the
    /// existing nodes this draft changed in place, in the order the changes were first made, and a
    /// bitmap so that a node changed twice is named once.
    void noteLowLevelEdit(gc_node_ref_t id);
    std::vector<gc_node_ref_t> lowLevelEdits_;
    std::vector<uint8_t> lowLevelSeen_;
    /// The named edits open right now (NamedEdit); the raw setters record nothing into
    /// `lowLevelEdits_` while one is.
    unsigned namedEdits_ = 0;

    /// The recording step both entries share: one note per region, then one notification per edit.
    /// A rollback is not an edit and records nothing (`undoSuspended_`). Private with the rest of
    /// the journal: `NamedEdit` is a member of this class and calls it, and a caller outside the
    /// type reaches it only through an edit that changes the graph.
    void recordEdit(EditKind kind, std::span<const uint32_t> regions, uint64_t origin = 0);
    /// One node an edit changed, and the region it was in. `inPlace` says the change is one the
    /// commit answers for as a change *in place* (an operand added or taken away, an operator
    /// swapped), which is the last row of the table and the list `lowLevelEdits_` keeps. A node the
    /// edit made or erased is not that: `made` already names it.
    ///
    /// With a named edit open the node's region goes into that edit's union and no note is written
    /// here: the named edit is the edit, and it records once when it closes.
    void noteEditedNode(gc_node_ref_t id, bool inPlace);
    /// One write of the graph's header (a type, a name, an entry node, a property) when no named
    /// edit is open: the header is the graph's whole, so the write is one low-level edit with no
    /// region. A draft with no node in it is the graph coming into being and records nothing.
    void noteGraphWideEdit();
    /// One value the edit moved: `from`'s value is now carried by `to` (`kInvalidNodeRef` when the
    /// edit erased it). Called by the interface operation that moved it, before the draft forgets
    /// either end; the pair is not recorded twice when one operation reaches here twice with the
    /// same ends (a replace of the normal and the `with` uses of one value is one move).
    void recordValueMove(gc_node_ref_t from, gc_node_ref_t to);
    /// The regions the named edit open right now has changed so far, ascending and without
    /// repetition.
    std::vector<uint32_t> namedEditRegions_;
    /// The kind of the outermost named edit open now, recorded when it closes: a named edit written
    /// in terms of another is still one row of the table, and the row is the outer one's.
    EditKind namedEditKind_ = EditKind::LowLevel;
    /// Where the outermost named edit open now was written (`NamedEdit`'s origin), recorded with
    /// it.
    uint64_t namedEditOrigin_ = 0;
    /// Whether the outermost named edit open now said it made no change (NamedEdit::dismiss): the
    /// close then records nothing.
    bool namedEditDismissed_ = false;
    /// The edit record (see `editNotes`), and the listeners told about each entry.
    std::vector<EditNote> editNotes_;
    std::vector<gc_node_ref_t> begunBranches_;
    std::vector<gc_node_ref_t> finishedBranches_;
    std::vector<gc_node_ref_t> discardedBranches_;
    size_t editCount_ = 0;
    /// The kinds used, one bit per `EditKind`: the record a region cannot answer for -- an edit
    /// that changed no region is still an edit of its kind, and the tier reads kinds.
    uint32_t editKinds_ = 0;
    /// The values the edits moved (see `valueMoves`): the rewrite record, kept beside the edit
    /// record because the same operation that makes the change knows both ends of it.
    std::vector<ValueMove> valueMoves_;
    /// The `from` ends already recorded in `valueMoves_` with a carrier: the erasure of such a
    /// value is not a second answer, and this set answers that in constant time. A pass that
    /// rewires a class of writings and then takes the rest out erases once per member, so asking
    /// the record itself would make that run quadratic (a hundred thousand erasures scan the
    /// record a hundred thousand times).
    std::unordered_set<gc_node_ref_t> carriedValues_;
    std::vector<EditListener *> editListeners_;

    gc_node_ref_t entry_      = kInvalidNodeRef;
    gc_node_ref_t exit_       = kInvalidNodeRef;
    gc_node_ref_t output_     = kInvalidNodeRef;
    gc_node_ref_t returnNode_ = kInvalidNodeRef;
    GCReturnKind returnKind_  = GCReturnKind::None;

    std::vector<gc_node_ref_t> normPorts_;
    std::vector<gc_node_ref_t> withPorts_;
    std::vector<gc_node_ref_t> closureNodes_;
    std::vector<slot_t> staticSlots_;
    std::vector<camel::core::type::Type *> staticSlotTypes_;
    /// One byte per static slot: the draft holds a count of the value in this slot (the count
    /// rule, `holdsStaticSlotCounts`). Mutable because a const graph build (`encode`) hands the
    /// counts to the graph it makes.
    mutable std::vector<uint8_t> ownedStaticSlots_;
    bool holdStaticSlotCounts_ = false;
    std::vector<GraphId> dependencies_;
    std::vector<GraphId> subGraphs_;
    std::vector<GraphId> staticGraphRefs_;
    std::vector<GraphId> ruleGraphs_;
    std::vector<camel::core::SymId> ruleNames_;
    std::vector<GraphId> lineageRefs_;
};

/// The port node a *new* parameter is: one node of `GCNodeKind::Port` typed by `type`, in the
/// graph's own region, registered as the last ordinary parameter. It does not touch the signature,
/// and that is the point: a parameter is two statements about one thing -- the node the body
/// computes with, and the entry of the function type a caller is told about -- and an edit that
/// adds the first owes the second (`add_param`, the block head that will write it). A commit of a
/// graph whose port list is one entry longer than its signature refuses it and names the port
/// (`EdgeChecker::checkPortTypes`, src/kernel/runtime/graph_edges.cpp), which is the reading this
/// helper makes possible; the caller that *does* declare the parameter calls
/// `GraphDraft::setFuncType` with the widened type and publishes. `origin` is where the edit that
/// makes the port was written.
gc_node_ref_t
addParameterPort(GraphDraft &draft, camel::core::type::Type *type, uint64_t origin = 0);

/// The control region a node's code lies in: the innermost region that is an arm of a branch or a
/// part of a loop, 0 for the graph's own frame. The regions that only annotate where a node came
/// from (Inline, Block) are looked through, which is the notion the region rules and the layout use
/// (camel/runtime/control_regions.h).
uint32_t controlRegionOf(const GraphDraft &draft, gc_node_ref_t id);

/// The control region that encloses `region`: `region` itself when it is one, the innermost control
/// region around it otherwise, and 0 for the graph's own frame.
uint32_t controlRegionOfRegion(const GraphDraft &draft, uint32_t region);

/// True when two nodes are statements of one `sync` block: the chain of a block joins its own
/// statements (docs/design/graph-model/model.cn.md 5.2), and the code a splice moved into a block
/// is a statement of it (section 5.7), so the region that annotates the moved code (Inline) is
/// looked through. Every other region separates blocks.
bool sameSyncBlock(const GraphDraft &draft, gc_node_ref_t a, gc_node_ref_t b);

/// The runtime node id every live node of the transaction's draft takes when the draft is encoded,
/// indexed by draft node id (`kInvalidNodeRef` for a node the draft erased, which no commitment
/// keeps unless the draft keeps its ids). The commit drops the dead places and numbers the rest in
/// order, so a step recorded with draft ids can name a node of the program the commit made (rewrite
/// design 8.7, `explain`: a `Node` of the program finds the rewrite it was made by). The answer is
/// about a commitment, so it is asked of the transaction that would make it.
std::vector<gc_node_ref_t> draftRuntimeNodeRefs(const GraphTransaction &transaction);

/// Which of the four operations a node of a draft performs, whichever way it is spelled
/// (`camel/graph/oper_shape.h`): the operator its payload names, and for a node of one of the
/// four kinds the kind's own answer -- `Construction` and `Access` are the two a kind still states,
/// because a conversion and a copy are calls of `:op/cast` and `:op/copy` and their shape is the
/// operator's record. `None` for a node that performs none of them.
camel::ops::OperShape draftOperationShape(const GraphDraft &draft, gc_node_ref_t id);

/// `isChainStatement` (camel/graph/graph_placement.h) asked of a node of a draft: the operator
/// from the node's payload, a cast's types from its input, whether it owns a region from the
/// draft's own regions, and for a direct call the callee from the program the draft holds
/// (`draft.calleeGraphOf`, `draft.program()`). A draft with no program, or a callee the program
/// does not hold, answers true for a direct call.
bool isChainStatement(const GraphDraft &draft, gc_node_ref_t id);
/// Which kind a sync edge `pred -> user` is, the one question about the edge's kind (model.cn.md
/// 5.2): `None` for the chain link of a statement or a GATE's wait on its block, `ReadOnWrite` for
/// a read waiting on a write it reads (resources.cn.md 7), `InlinedBody` for an effect, may-fault
/// node or chain-place GATE of a body an inline splice moved into the block waiting on the
/// statement written before the call (docs/design/evaluation/evaluation.cn.md 4).
enum class SyncWaitKind : std::uint8_t {
    None        = 0,
    ReadOnWrite = 1,
    InlinedBody = 2,
};
/// The kind of the sync edge `pred -> user` of a draft: one answer, asked of the draft's own
/// regions and of what its program stands for, or of the operator table while the draft holds no
/// program yet (the front end is still building it). `inlinedEffectWait` is the `InlinedBody` half
/// and the pair reading of resources is the `ReadOnWrite` half.
SyncWaitKind syncWaitOf(const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user);
/// Whether the sync edge `pred -> user` is a wait beside the chain (`syncWaitOf` is not `None`): a
/// read's wait on a write (resources.cn.md 7) or an effect of a body an inline splice moved into
/// the block waiting on the statement written before the call
/// (docs/design/evaluation/evaluation.cn.md 4; model.cn.md 5.2). It is the one reading the draft's
/// edge writers, the chain facts, the inliner and the rewiring of a chain place share, so that the
/// chain link is always the sync edge that is not a wait. A draft that holds its program is read
/// through it; a draft the front end is still building has no program yet, and the operator table's
/// records are the reading there -- a node the table cannot place is taken to read and write
/// anything, so an edge to it is allowed as a wait and the commit's check answers for it. The
/// inlined body's wait is the regions' answer and is read in both cases. A reader that means a read
/// of a write -- the inliner carrying what a call waited on to the body's code that takes its place
/// -- asks `syncWaitOf` for `ReadOnWrite` exactly: the inlined body's wait is the regions' answer
/// and no read of anything.
bool readsWaitOnWrite(const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user);
/// Whether the sync edge `pred -> user` is an effect, may-fault node or chain-place GATE of a body
/// an inline splice moved into the block, waiting on the statement written before the call
/// (docs/design/evaluation/evaluation.cn.md 4; docs/design/graph-model/model.cn.md 5.2): the user
/// is code the splice moved into the block -- its innermost enclosing region is an `Inline` region
/// -- and the pred is code of the block around it, outside that region. The regions say it in a
/// draft and in the finished graph alike, and this is the one implementation of that reading: the
/// `InlinedBody` half of `syncWaitOf`, which is what `chainPlaceOf` asks to tell this wait from a
/// read's wait on a write (a read's wait can be the statement's place when the statement follows
/// the write it reads; this wait is beside the chain and no place).
bool inlinedEffectWait(const camel::graph::Graph &graph, gc_node_ref_t pred, gc_node_ref_t user);
/// Whether `id` occupies a chain position rather than only receiving a chain tail as a block value.
/// A terminal GATE is a block-value carrier, not a continuation of the chain.
bool occupiesChainPlace(const GraphDraft &draft, gc_node_ref_t id);
/// Whether `id` is the value the draft's graph or one of its live regions hands on.
bool isBlockValue(const GraphDraft &draft, gc_node_ref_t id);

/// `nodeMayFault` (camel/graph/graph_placement.h) asked of a node of a draft, with the same
/// `byShape` reading of an elementwise operator: the fault half of the arrangeable question, which
/// the fact `core.arrangeable` answers as one of its four terms.
bool nodeMayFault(const GraphDraft &draft, gc_node_ref_t id, bool byShape = false);

/// Whether a node carries the program's order instead of being a value a pass may compute for
/// itself: a branch, join, sync or loop runs (or orders) what it holds, a gate waits -- for the
/// sync edge the chain of a `sync` block is written as (docs/design/graph-model/model.cn.md 5.3) --
/// a direct call carries the order where its callee's declaration names an effect or the callee's
/// body holds a chain statement (`CarriesOrder::Callee`; a call of a freely arrangeable callee
/// carries none), and every other node that is not freely schedulable (an operator with an effect,
/// one that may fault, one that must run where the program writes it, a conversion that can fail).
/// The rewrite engine and the generic passes refuse to reorder, drop or recompute such a node.
bool carriesOrdering(const GraphDraft &draft, gc_node_ref_t node);

/// Whether a node is a pure computation that no statement waits for and that waits for none: an
/// operator that may be recomputed, or a conversion, with no order or sync edge on either
/// side. Nothing anchors it, so when nothing reads its value it is not run and not kept, even if it
/// may fault (design principles 3.1: a node runs iff the run uses it); a node on a chain is a
/// statement and stays.
bool isUnanchoredPure(const GraphDraft &draft, gc_node_ref_t node);

/// Whether the node is a closure definition nothing can call: a FUNC node the graph does not export
/// (`closureNodes`), with no order or sync edge on either side. A FUNC node is a value,
/// not a statement (design principles 3.1): what runs is the CALL of it, so an unread definition
/// runs nothing, drops no effect and faults nothing. What it captured is read only by its body,
/// which is why letting it go is what leaves a write nothing else reads a dead write (9.7).
bool isUnreadClosure(const GraphDraft &draft, gc_node_ref_t node);

/// The live set of a graph: the nodes backward reachable from its roots -- entry, exit, output,
/// return, the norm and `with` ports, the closure nodes it exports -- over the norm, `with`,
/// control and sync inputs, with a loop's region ports. A node outside it can
/// never be run or read by the program, so a value it reads is read by nobody. Sorted by ref.
/// One implementation: the compiler's own `liveDraftNodes` is this function, and every caller
/// that needs the set asks it here rather than walking the graph again.
std::vector<gc_node_ref_t> liveNodesOf(const GraphDraft &draft);

/// How many members an aggregate has (0 for a node that is not one): the `slotCount` of its
/// payload. The members themselves are the frame slots the payload names, not the aggregate's
/// inputs, so this number and the input count are two different things -- which is why the verdict
/// below refuses.
uint32_t aggregateArity(const GraphDraft &draft, gc_node_ref_t ref);

AggregateTailVerdict aggregateTailVerdict(const GraphDraft &draft, gc_node_ref_t ref);

/// Fusing a for-loop consumer with the stream-delivering loop that is its iteration space, on the
/// draft an edit holds. The contract is the `graph.fuse` operator's (src/stdlib/graph.cml): the
/// fused loop takes the consumer's place; a stateless producer keeps the consumer's value, and a
/// stateful producer over an effect-only consumer becomes a plain loop on the producer's state
/// value (no one reads it, and the rounds run), the consumer is gone, and the producer stays for
/// such readers as remain. A shape whose value cannot be kept answers nothing and leaves the draft
/// alone.
///
/// The loop `consumer` becomes, or nothing when its shape is not one this primitive fuses.
/// Throws `std::runtime_error` when the request itself is malformed (the consumer is not a for
/// loop); the caller turns that into the operator's `InvalidArgument`.
std::optional<gc_node_ref_t> fuseLoopConsumer(GraphDraft &draft, gc_node_ref_t consumer);

/// One node as a savepoint found it: the body, the tail bytes the body reads and the lists of
/// readers that point at it. `present` is false for a node slot the draft had not handed out.
struct UndoSnapshotNode {
    bool present = false;
    DraftNodeHeader header{};
    std::vector<std::byte> tail;
    std::array<std::vector<gc_node_ref_t>, kDraftEdgeSlotCount> users;
};

/// A whole draft as a savepoint found it (see `takeUndoSnapshot`). The parts are the classes
/// `UndoClass` names, field for field: a rollback that leaves any of them changed is the mismatch
/// the self-check reports, and the class it reports is the hook that was forgotten.
struct UndoSnapshot {
    std::vector<UndoSnapshotNode> nodes;
    std::vector<GCRegion> regions;
    /// The ports of each region, by region id (`regionPortsOf`).
    std::vector<std::vector<gc_node_ref_t>> regionPorts;
    // Scalars: the names the graph gives its own values and the counters a commit reads.
    gc_node_ref_t entry      = kInvalidNodeRef;
    gc_node_ref_t exit       = kInvalidNodeRef;
    gc_node_ref_t output     = kInvalidNodeRef;
    gc_node_ref_t returnNode = kInvalidNodeRef;
    GCReturnKind returnKind  = GCReturnKind::None;
    uint64_t mutations       = 0;
    bool hasFrameLayout      = false;
    uint32_t insertRegion    = 0;
    // The graph's own types.
    camel::core::type::FunctionType *funcType = nullptr;
    /// What the signature held at the mark, for the same reason the journal records it: a segment
    /// fills an open signature where it stands, so its pointer names the same object on both sides
    /// of the write and a copy of the pointer answers "unchanged" for a signature that changed.
    /// `exitType` is nullptr while the signature had no result type yet.
    camel::core::type::Type *exitType = nullptr;
    camel::core::sem::ResourceSignature resources;
    std::vector<camel::core::SymId> captureNames;
    std::vector<camel::core::type::Type *> runtimeSlotTypes;
    std::vector<camel::core::type::Type *> staticSlotTypes;
    // The port tables.
    std::vector<gc_node_ref_t> normPorts;
    std::vector<gc_node_ref_t> withPorts;
    std::vector<gc_node_ref_t> closureNodes;
    // The nodes this draft changed in place, as the commit checks read them.
    std::vector<gc_node_ref_t> lowLevelEdits;
    /// The edit record, as the commit's tier reads it: a rollback that left an edit of a segment
    /// that never happened in the record would be a commit reading kinds and regions the graph does
    /// not have.
    std::vector<EditNote> editNotes;
    size_t editCount   = 0;
    uint32_t editKinds = 0;
};

inline std::string_view undoClassName(UndoClass cls) {
    switch (cls) {
    case UndoClass::Nodes:
        return "nodes";
    case UndoClass::Regions:
        return "regions";
    case UndoClass::Scalars:
        return "scalars";
    case UndoClass::Ports:
        return "ports";
    case UndoClass::Types:
        return "types";
    case UndoClass::LowLevel:
        return "low-level";
    }
    return "unknown";
}

/// A draft read as a graph reader, so that the walks written over a graph answer for a draft too:
/// `camel/runtime/graph.h`'s gate walk asks for `nodeCount`, `node`, `normInputsOf` and
/// `withInputsOf`, and `camel/runtime/terminal_readers.h`'s reader question (asked by the JVP lift,
/// the stream refusal and the reverse pass's seed) also for the graph's exit, the collection slots
/// of a loop's value, a node's payload and the static area. A draft has them under the names
/// `nodeSlotCount`, `header`, `exitNode`, `loopGraphsOf`, `payloadOf` and `staticSlots`; one
/// reading of the graph, one walk, two readers.
struct DraftGateReader {
    const GraphDraft *draft;

    size_t nodeCount() const { return draft->nodeSlotCount(); }
    const DraftNodeHeader *node(gc_node_ref_t ref) const { return draft->header(ref); }
    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        return draft->normInputsOf(ref);
    }
    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        return draft->withInputsOf(ref);
    }
    gc_node_ref_t exitNodeRef() const { return draft->exitNode(); }
    size_t loopCollectionCountOf(gc_node_ref_t ref) const {
        return draft->loopGraphsOf(ref).collectionCount;
    }
    /// Whether the node has a payload: the header states how many bytes it keeps.
    bool hasPayload(gc_node_ref_t ref) const {
        const DraftNodeHeader *header = draft->header(ref);
        return header != nullptr && header->payloadBytes > 0;
    }
    std::span<const std::byte> payloadOf(gc_node_ref_t ref) const { return draft->payloadOf(ref); }
    std::span<const slot_t> staticSlots() const { return draft->staticSlots(); }
};

/// The value a chain of gates passes on, over a draft: the walk is `valueBehindGates`'s
/// (camel/runtime/graph.h), and this is that walk with a draft as its reader. A gate orders the
/// value it reads after other nodes and changes nothing else
/// (docs/design/graph-model/model.cn.md 5.2 and 5.3), so a question about that value is a question
/// about what the first ordinary input carries; the gate keeps its place and its wait either way.
inline gc_node_ref_t ungated(const GraphDraft &draft, gc_node_ref_t node) {
    return valueBehindGates(DraftGateReader{&draft}, node);
}

/// The one input a gate of a draft forwards (camel/runtime/graph.h, `forwardedInputOf`).
inline gc_node_ref_t forwardedInputOf(const GraphDraft &draft, gc_node_ref_t ref) {
    return forwardedInputOf(DraftGateReader{&draft}, ref);
}

} // namespace camel::runtime
