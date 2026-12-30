// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Internal GCGraph construction helpers shared by runtime graph materializers.
 * This file is intentionally not exposed as a public runtime API.
 */

#pragma once

#include "camel/runtime/graph.h"
#include "camel/runtime/graph_refs.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::runtime {

class GraphDraft;
class GraphTransaction;
class Program;

/// The graph's cold data: its names and the names it captures.
struct GCGraphDebugRecord {
    std::string mangledName;
    std::string name;
    // Whether `name` can be traced to one place in the source (GCGraph::nameComesFromSource): a
    // declaration's name, and an instance name derived from one, can be; a name the compiler made
    // up for code no source named (`__g_7__`), and a name a transform derives from such a name,
    // cannot. It is set where the name is set -- there is nothing in the text to read it off.
    bool nameComesFromSource = true;
    // The kernel an `#impl` function's semantic body implements (GCGraph::implKernelUri), empty
    // for every other graph. A direct call of the function is one OPER of that kernel, and the
    // link back from that OPER to this body is what design principles 8.8 needs: a consumer
    // that must see inside the function (autodiff, fusion, export, a rule) reaches the body
    // through it instead of the kernel's own rule.
    std::string implKernelUri;
    // The facts of the declaration this graph is, as the module's interned set
    // (GCGraph::declarationFacts; 0 for a graph that is not a declaration). A declaration fact
    // stays on the declaration: no node carries it (`attr::fateOf` says so for the ones that
    // name a function), and a pass reads it here, through the function it was given.
    uint32_t declarationFacts = 0;
    // The names the graph captures, in the order it captured them (GCGraph::captureNames).
    std::vector<camel::core::SymId> captureNames;
    // The source name of each node's value (`let x`, `var x`), indexed by node reference;
    // empty when no node has one (GCGraph::nodeName). Cold debug data like the names above:
    // it is not a column of the graph and not part of the canonical document.
    std::vector<camel::core::SymId> nodeNames;
    // The graph this one is written in, invalid for a root graph; the graph this one is a type-only
    // specialization of; and the graphs this one was lifted from. These are cold derivation data,
    // not graph content: a reader names them for the debugger or a transform, and the graph's
    // reference table carries no role for them.
    camel::runtime::GraphId outerGraph             = kInvalidGraphId;
    camel::runtime::GraphId typeSpecializationRoot = kInvalidGraphId;
    std::vector<camel::runtime::GraphId> lineageRefs;
    // The graphs written inside this graph (a lambda, a branch arm, a declaration the module
    // keeps). They are also entries of the reference table by value, with no role; this list is
    // what a reader asks for "the graphs this one holds" without walking its nodes.
    std::vector<camel::runtime::GraphId> subGraphs;
    // The pass that made this version, when a pass of the pipeline produced it; empty for a graph
    // built from source or read from a unit body. The record is the version's cold provenance: a
    // reader names the pass that changed a graph along the version chain, and a graph whose
    // revision did not move keeps the pass that last changed it.
    std::string passName;
    // The values the edits that made this version moved, in edit order (GCGraph::valueMoves): `to`
    // carries what `from` computed, and a `to` of kInvalidNodeRef says the edit erased the value
    // and nothing carries it. `from` is the id the old node had in the draft that made this version
    // -- the edit took that node out, so this graph has no other name for it -- and `to` is this
    // graph's own reference. This is the "which version, which node, which value" chain a reader
    // follows through the versions (provenance design 2, 3): the record is made by the edit
    // interface as it makes the change and travels with the graph, so a debugger answers "where did
    // this value go" after the run and not only inside the pass.
    // An edit that copies nodes in from another graph (an inline splice, a clone) names `from` in
    // that graph's numbering instead: the source node is still there, and the copy is the only way
    // back to it. The region the copied node lies in names the graph it came from
    // (GCRegion::inlineOf and inlineName), so the pair itself carries no graph of its own, and a
    // value copied into two call sites is two entries with one `from`.
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> valueMoves;
};

struct GCGraphPayloadShape {
    gc_cnt_t nodeCount        = 0;
    gc_cnt_t edgeCount        = 0;
    gc_cnt_t payloadWordCount = 0;
    gc_cnt_t normPortCount    = 0;
    gc_cnt_t withPortCount    = 0;
    gc_cnt_t closureCount     = 0;
    // Whether some node has numeric permissions: only then the graph has a permission column.
    bool permissions = false;
    // Whether some node has attributes: only then the graph has an attribute column.
    bool attrs = false;
    // Whether some node is in a region but the body: only then the graph has a region column.
    bool regions = false;
    gc_cnt_t regionCount     = 0;
    gc_cnt_t regionPortCount = 0;
    // The equivalences between the nodes (GCGraph::writings); only then the graph is not in the
    // executable state.
    gc_cnt_t writingCount = 0;
    // The order edges of the graph (GCGraph::orderInputsOf); 0 when it has none.
    gc_cnt_t orderEdgeCount = 0;
    // The sync edges of the graph (GCGraph::syncInputsOf); 0 when it has none.
    gc_cnt_t syncEdgeCount = 0;
    // The branches of the graph. A run keeps which arm each took in the frame, so the frame has one
    // slot per branch after the slots of the values (GCGraph::branchChoiceSlots); the graph's
    // payload names none of them.
    gc_cnt_t branchCount = 0;
    // The graph the draft was decoded from: a chunk of the new graph that has all the content of
    // the same chunk of this one is that chunk (GCNodeChunk::shares). nullptr: none.
    const GCGraph *base = nullptr;
};

struct GCGraphPayloadArena {
    // The graph's reference table, already built, and the index of each entry: the encoder
    // writes a FUNC node's callee as its index (GCFuncRef). A by-value callee is looked up by its
    // graph id; a by-name callee by its interned encoded key.
    std::span<const GCGraphRef> refs;
    const std::unordered_map<GraphId, uint32_t> *refIndex = nullptr;
    const std::unordered_map<camel::core::SymId, uint32_t> *refNameIndex = nullptr;
    // A compile-side encoder that writes a direct FUNC call by name names the target's encoded
    // key here; a BIND node to the same target keeps the by-value entry. Unused by other builders.
    const std::unordered_map<GraphId, camel::core::SymId> *refNameByTarget = nullptr;

    GCNode *nodes              = nullptr; // nodeCount + 1 records
    uint32_t *origins          = nullptr; // nodeCount source origins
    camel::core::sem::PermissionMask *permissions = nullptr; // nodeCount permissions, or null
    uint32_t *attrs            = nullptr; // nodeCount attribute sets, or null
    uint32_t *regions          = nullptr; // nodeCount regions, or null
    GCRegion *regionTable      = nullptr; // regionCount regions
    gc_node_ref_t *regionPorts = nullptr; // regionPortCount form ports
    gc_cnt_t regionCount       = 0;
    gc_cnt_t regionPortCount   = 0;
    WritingUnion *writings     = nullptr; // writingCount equivalences
    gc_cnt_t writingCount      = 0;
    gc_node_ref_t *inputs      = nullptr;
    gc_payload_word_t *payload = nullptr;
    gc_node_ref_t *normPorts   = nullptr;
    gc_node_ref_t *withPorts   = nullptr;
    gc_node_ref_t *closure     = nullptr;
    // How many order and sync edges the input table holds (stored sorted by pred within a node).
    gc_cnt_t orderEdgeCount = 0;
    gc_cnt_t syncEdgeCount  = 0;

    gc_cnt_t nodeCount        = 0;
    gc_cnt_t edgeCount        = 0;
    gc_cnt_t payloadWordCount = 0;
    gc_cnt_t normPortCount    = 0;
    gc_cnt_t withPortCount    = 0;
    gc_cnt_t closureCount     = 0;

    gc_node_ref_t entryNode  = kInvalidNodeRef;
    gc_node_ref_t exitNode   = kInvalidNodeRef;
    gc_node_ref_t outputNode = kInvalidNodeRef;
    gc_node_ref_t returnNode = kInvalidNodeRef;
    GCReturnKind returnKind  = GCReturnKind::None;
};

GCGraphDebugRecord *
createGraphDebugRecord(std::string mangledName, std::string name, bool nameComesFromSource = true);

/// Records the cold data of `draft` in `record`: the names it captures and how it was derived.
/// (The source origins of its nodes are a column of the frozen graph, written with the records.)
/// Every encoding of a draft calls it, so that nothing of the draft's debug data is lost on a
/// commit. `live` names the nodes the graph being built has when it is a part of the draft's
/// nodes (see describeDraftNativePayload); the node names are indexed by the runtime node id the
/// subset gives them.
void recordDraftDebugData(
    GCGraphDebugRecord *record, const GraphDraft &draft,
    std::optional<std::span<const gc_node_ref_t>> live = std::nullopt);

/// How a graph was derived, besides what its nodes say (GCGraph::typeSpecializationRoot,
/// GCGraph::flags).
struct GCGraphDerivation {
    GraphId typeSpecializationRoot = kInvalidGraphId;
    uint8_t flags                  = 0;
    /// The graph's constant pool holds one count of each counted heap value in its static slots,
    /// and gives those counts back when the graph is reclaimed. A graph encoded from a draft that
    /// holds such counts (`GraphDraft::holdsStaticSlotCounts`) has it; the compiler's pool does
    /// not: its constants live in static storage (no count), and a value a rule made in the heap
    /// is held by the builder beside its graph.
    bool poolOwnsCounts = false;
};

/// The frame layout of a graph being built: the slot types, slot 0 included, or nullopt for a
/// graph without one. The encoder builds the layout inside the graph's block
/// (TupleType::constructFrameLayout).
using FrameSlotTypes = std::optional<std::span<camel::core::type::Type *const>>;

/// Where the tail segments of a frame begin, after the graph's own value slots. A run keeps the
/// arm a branch took in the frame: one slot per branch follows the value slots
/// (`GCGraph::branchChoiceSlots`), and the collecting loops' collection arrays follow those, one
/// slot per collected value per loop in the order of the loops. The frame type holds the three
/// segments in that order, and this is the one place that cuts a frame type's size into them:
/// `graph.cpp`, `draft.cpp` and `graph_block.cpp` all cut the same frame the same way, so a new
/// kind of tail slot moves this function and not its readers.
struct FrameTail {
    /// The frame's value slots: the slots the graph's own nodes are given.
    size_t nodeSlots = 0;
    /// The first branch-choice slot.
    size_t branchBegin = 0;
    /// The first collection-array slot; the frame's end when the frame has none.
    size_t collectionBegin = 0;
    /// How many collection-array slots the frame holds: one per collected value of every loop that
    /// collects.
    size_t collectionCount = 0;
};

/// The tail of a frame of `frameSize` slots that holds `branchCount` branch-choice slots and
/// `collectionCount` collection-array slots.
FrameTail frameTailOf(size_t frameSize, size_t branchCount, size_t collectionCount = 0);

/// The tail of `graph`'s frame, read from the graph: the branches it has and the collection
/// arrays its loops keep. Every count is zero and the tail empty for a graph without a frame type.
FrameTail frameTailOf(const GCGraph &graph);

/// Whether the value a loop's node is written at is the tuple that holds the arrays it collects:
/// the k state values and then one array per collection slot. A loop whose value is a terminal
/// record or a run it delivers has no such tuple (the arrays stay in its state, not in frame slots
/// of their own), so the frame's collection tail counts only the loops this answers true for.
inline bool loopValueHoldsCollectionSlots(
    const camel::core::type::Type *valueType, std::size_t collectionCount) {
    if (collectionCount == 0 || valueType == nullptr ||
        valueType->code() != camel::core::type::TypeCode::Tuple) {
        return false;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(valueType);
    if (tuple->size() < collectionCount) {
        return false;
    }
    for (std::size_t c = 0; c < collectionCount; ++c) {
        const camel::core::type::Type *member = tuple->typeAt(tuple->size() - collectionCount + c);
        if (member == nullptr || member->code() != camel::core::type::TypeCode::Array) {
            return false;
        }
    }
    return true;
}

/// The collection-array slots of `graph`'s frame: the array type of every collected value of every
/// loop that collects, in the order `frameTailOf(graph).collectionCount` counts them in. A graph
/// whose loops collect makes the frame hold them after the branch-choice slots; the encoder does
/// not copy them into the block and the load reads them again from the loops.
std::vector<camel::core::type::Type *> loopCollectionFrameSlots(const GCGraph &graph);

/// The collection-array slots a draft being committed gives the graph it becomes: the same list,
/// from the draft's loops in the order the graph's nodes take.
std::vector<camel::core::type::Type *> loopCollectionFrameSlots(const GraphDraft &draft);

/// Merges the role views of a graph's references into the final reference table. A graph made
/// from `base` keeps the base table's order for the references it still makes, so a payload that
/// indexes the table keeps its indices and the chunks that hold it can be shared. A by-value
/// reference and a by-name reference to the same graph are distinct entries.
std::vector<GCGraphRef> mergeGraphRefs(
    std::span<const GraphId> dependencies, std::span<const GraphId> subGraphs,
    std::span<const GraphId> staticGraphRefs, std::span<const GraphId> ruleGraphs,
    std::span<const GCGraphRef> namedRefs = {}, const GCGraph *base = nullptr);

struct GCGraphBuildAccess {
    static size_t requiredBytes(
        std::span<const GCGraphRef> refs, const GCGraphPayloadShape &payload,
        std::span<const slot_t> staticSlots, const FrameSlotTypes &frameSlots,
        std::span<camel::core::type::Type *const> collectionFrameSlots);

    /// The reference table of the built graph holds the target graphs, not their ids: `resolveRef`
    /// turns a by-value entry's target id into the graph it names (the program the graph is built
    /// in, or the encoding in progress). An empty resolver or a target the builder cannot name
    /// yet (a forward reference of a unit body's graphs) leaves the entry without a graph, for the
    /// builder to bind once the target is bound (`bindReference`).
    static GCGraph *constructInPlace(
        void *memory, size_t bytes, GraphId id, const GCGraphDerivation &derivation,
        GCGraphDebugRecord *debugRecord, camel::core::type::FunctionType *funcType,
        const FrameSlotTypes &frameSlots,
        std::span<camel::core::type::Type *const> collectionFrameSlots,
        camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
        GraphId outerGraph, std::span<const GCGraphRef> refs,
        const GCGraphPayloadShape &payloadShape,
        const std::function<void(GCGraphPayloadArena &)> &emitPayload,
        std::span<const slot_t> staticSlots, std::function<GCGraph *(GraphId)> resolveRef = {});

    static GCGraph *create(
        GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
        camel::core::type::FunctionType *funcType, const FrameSlotTypes &frameSlots,
        std::span<camel::core::type::Type *const> collectionFrameSlots,
        camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
        GraphId outerGraph, std::span<const GCGraphRef> refs,
        const GCGraphPayloadShape &payloadShape,
        const std::function<void(GCGraphPayloadArena &)> &emitPayload,
        std::span<const slot_t> staticSlots, std::function<GCGraph *(GraphId)> resolveRef = {});

    /// Sets the graph a by-value reference entry `index` holds, for a builder whose target was not
    /// bound when the graph was constructed (a unit body's forward reference, bound after the
    /// unit's graphs are all in the program). `target` must be the graph `index` names.
    static void bindReference(GCGraph *graph, size_t index, GCGraph *target);

    /// Frees graph memory the caller allocated in the graph space and no Program binds or has
    /// been told of: `built` says whether the encoder constructed the graph in it. A block never
    /// constructed is only memory, given back as the space handed it out; a built graph gets its
    /// debug record, node chunks and destructor first. The session that allocated the memory is
    /// its only owner until a Program binds it, and the one that gives it back when an encode or a
    /// commit is refused.
    static void discard(void *memory, bool built);

    static void inheritRevision(GCGraph *copy, const GCGraph *source, bool changed) {
        if (!changed) {
            copy->revision_ = source->revision_;
        }
    }

    /// Marks the graph's constant pool as the holder of the counts of its static slots
    /// (`GCGraphDerivation::poolOwnsCounts`): the encoder calls it once it has moved the draft's
    /// counts into the pool and taken the pool's own for the rest. Until then the graph gives no
    /// count back, so a commit refused before that leaves the counts with the draft.
    static void poolOwnsStaticCounts(GCGraph *graph) { graph->poolOwnsCounts_ = true; }

    /// Stores a value the load made after the graph was bound (a deferred function constant) into
    /// static slot `index` and makes the graph's pool the holder of the value's one count: the
    /// value was just made with its creator's count and the slot takes that count, as the load's
    /// own rebuild does. The pool gives the count back when the graph goes; the bit is set for a
    /// graph whose load held no top-level object constant and so had not owned counts before.
    static void setStaticSlot(GCGraph *graph, size_t index, slot_t value) {
        if (graph == nullptr || graph->staticArea() == nullptr ||
            graph->staticDataType() == nullptr) {
            return;
        }
        graph->staticArea()->set<slot_t>(index, value, graph->staticDataType());
        graph->poolOwnsCounts_ = true;
    }
};
/// The shape and the bytes of the frozen payload of `draft`. A caller that builds a graph from
/// part of a draft's nodes names them in `live` (sorted draft ids): the nodes the draft holds
/// besides them are not in the graph, and an order edge that names one of them goes with it.
/// `std::nullopt` means every node the draft has; an empty set is a graph of no node.
GCGraphPayloadShape describeDraftNativePayload(
    const GraphDraft &draft, std::optional<std::span<const gc_node_ref_t>> live = std::nullopt);
void emitDraftNativePayload(
    const GraphDraft &draft, GCGraphPayloadArena &payload,
    std::optional<std::span<const gc_node_ref_t>> live = std::nullopt);

void collectStaticGraphRefsRecursive(
    std::vector<GraphId> &refs, slot_t slot, camel::core::type::Type *type,
    std::unordered_set<const camel::core::rtdata::Object *> &visited);
/// Structural checks on one encoded graph, in every build mode: node, slot and edge references
/// in range, inputs and outputs mirroring each other, PICK arm counts, GATE with a value
/// and a sync predecessor, FUNC with a callee, CALL with a callee input. Throws std::runtime_error;
/// inside a pass that becomes RuntimeDiag::PassInternalError naming the pass.
void validateRuntimeGraphPayload(const Program &program, const GCGraph *graph);
/// The branch-arm invariant (branch_arms.cpp; docs/design/graph-model/model.cn.md,
/// 5.4): between a PICK and its merge every executed node belongs to exactly one arm. Part of
/// validateRuntimeGraphPayload; throws std::runtime_error naming the graph, the node and the arms.
void validateRuntimeBranchArms(const Program &program, const GCGraph *graph);
/// The type invariant (graph_types.cpp): no type on the graph (function type, runtime, static
/// and closure slots, at any depth) is an auxiliary type of the compiler. Part of
/// validateRuntimeGraphPayload; throws std::runtime_error naming the graph and the type.
void validateRuntimeGraphTypes(const GCGraph *graph);
/// The checks that need the callees encoded: every direct call passes as many arguments as its
/// callee has ports, and every graph a function constant of the static area points to is in
/// the reference table (graphs refer to graphs only through it; the FUNC payload is an index
/// into it by construction, checked by validateRuntimeGraphPayload). Run on each graph once the
/// whole set of a commit is encoded. `state` is the graph's (GraphState): the state-dependent
/// rules are applied here, with the edge invariants, so that every state is checked by this one
/// validator.
void validateRuntimeGraphCalls(
    const Program &program, const GCGraph *graph, GraphState state = GraphState::Executable);
/// The edge invariants (graph_edges.cpp): no cycle of inputs, and the types agree along the
/// edges. Run with validateRuntimeGraphCalls, because the types of a call's callee are read.
/// Throws std::runtime_error naming the graph, the nodes and what disagrees. A pass boundary
/// reports that as `RuntimeDiag::PassInternalError`; an edit commit reports it as a `GraphInvalid`
/// error value.
void validateRuntimeGraphEdges(
    const Program &program, const GCGraph *graph, GraphState state = GraphState::Executable);

/// The promise a graph makes twice (graph_edges.cpp, `EdgeChecker::checkPortTypes`): its ports are
/// the parameters its own signature declares. A call site is checked against the port node and the
/// value a graph hands on against the signature, so a graph that publishes both must publish one
/// answer -- and a draft that writes a new signature over port nodes it did not touch
/// (`GraphDraft::setFuncType`) published a graph that says one type to its callers and another to
/// its own body.
///
/// Asked of *every* graph a commit encodes, in every build, as the call and payload checks are
/// (`validateRuntimeGraphCalls` above): a graph that is wrong from the moment it is made is exactly
/// what a check placed only on republished graphs misses. The commit asks it beside those two, for
/// every graph it encoded and not only for one it edited. Throws std::runtime_error naming the
/// parameter, the declared type and the type the port node carries.
void validateRuntimeGraphPortTypes(
    const Program &program, const GCGraph *graph, GraphState state = GraphState::Executable);

/// What the commit delivered, read back against the draft it encoded: `graph`, the graph the
/// program holds for `transaction`'s draft, must hold exactly the draft's edges -- the four groups
/// (normal and context data ports, a sync edge, an order edge), both ways, in the numbering the
/// encoder gave the draft's nodes. `name` is the graph's name, for
/// the sentence. Throws std::runtime_error naming the edge that disagrees: a graph the commit made
/// without an edge its draft holds is an edit the caller wrote and will never see, and this is the
/// only place that knows both sides of it. A debug build runs this at every commit; a Release build
/// runs it in a test that asks for it (`camel::runtime::setDraftDeliveryCheckEnabled`).
void verifyDraftDelivery(
    const GraphTransaction &transaction, const GCGraph &graph, std::string_view name);

/// The nested graphs the draft keeps: one the graph still names by a call, a bind or a constant it
/// reads stays; one nothing names any more is not part of the program (definition in
/// draft_session.cpp). A module root is the other side of that rule: the graphs it holds nested are
/// the functions the module declares, named by the module and not by a call, so the root's draft
/// keeps every nested graph it holds. Which drafts those are is the draft's own answer
/// (`GraphDraft::isModuleRoot`), set where the draft is made -- it is not a parameter, because a
/// caller that forgot it published a graph whose declarations the module still held. Exposed here
/// because a unit test asks the two branches themselves: a walk of a live program cannot tell "the
/// declaration was kept" from "something else named it".
std::vector<GraphId> collectDraftSubGraphs(
    const GraphTransaction &transaction, const std::vector<GraphId> &dependencies,
    const std::vector<GraphId> &staticGraphRefs);

/// The bytes a commit reserves for the encoding of `transaction`'s graph: the budget the encoder
/// writes into, computed from the same nested-graph list it publishes (`collectDraftSubGraphs`
/// above, which asks the draft the same question). Exposed for the same reason: a budget computed
/// from one list and a graph encoded from another is the shape where a commit writes past what it
/// reserved.
size_t draftGraphBytes(
    const std::shared_ptr<camel::core::context::Context> &context,
    const GraphTransaction &transaction, const GCGraph *fallback,
    bool keepValueHeldFunctions = false);

} // namespace camel::runtime
