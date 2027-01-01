// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources of the nodes of a frozen graph (docs/design/operators/record.cn.md, section 1):
 * what each node reads and writes besides its operands' values, and the questions a scheduler asks
 * about two nodes. The declarations are the operators' (camel/core/resource_semantics.h); this file
 * resolves them in a graph.
 *
 *   resourcesOf(owner, graph, node)      the accesses of one node, each with the node of the same
 * graph whose value names the resource. An OPER: its operator's declaration, or the conservative
 * reading; one whose declaration names function slots
 * (`sem::ResourceSpec::functionSlots`) has the clauses of the function values that arrive there,
 * read where a call through a value reads it. A FUNC, a LOOP, a CALL whose callee is known: what
 * the graphs it runs do to resources
 * they receive (their footprint), mapped onto the node's inputs; a CALL through an unknown value:
 * conservative. Other nodes touch nothing. footprintOf(owner, graph)           what running a
 * graph once does to resources it does not make itself: through its ports, its captures, ambient
 * state. originOf / mayAlias          where a resource value comes from within one activation of
 * its graph (a fresh allocation of a node, a port, or unknown), and whether two values may be one
 * resource. resourceConflict(a, b)       whether two nodes touch overlapping parts of one resource
 * with at least one write: they must then run in the order the program gives them. A conflict is
 * judged by resource alone (design principles 3.3): two effects on different resources are not a
 * pair, and the order between effects on one resource is the program's to write (a `sync` block);
 * an effect outside the program that names no resource is the "global" resource and meets every
 * effect. dependsOn(later, earlier)    computation dependence: the data edges (Norm,
 * With) only. orderedBefore(a, b)          any path, control edges included (the order the front
 * end gave conflicting effects, design principles 3.3). orderStandingPair(a, b)   the two nodes
 * that stand for `a` and `b` in the innermost region both are judged in, which are the two nodes
 * the order between their accesses is asked of. unorderedOrderPairsIn(graph, scope)   the pairs of
 * nodes of a graph that conflict and that no path orders, over the regions `scope` touches.
 *
 * Computation dependence, resource conflict and asynchronous completion are three different
 * things (design 8.2): the first is the graph's data edges, the second is answered here, the
 * third is not the core's (a node's result is there once it has run; a device's own
 * asynchrony is its back end's). Nothing here changes a graph or what any back end does.
 *
 * Conservative throughout: an operator without a declaration reads and writes every operand
 * and may have an external effect; a value whose origin cannot be told may be any resource of
 * its class; a region that cannot be computed is the whole resource.
 */

#pragma once

#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/index_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_types.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"

#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
} // namespace camel::core::context

namespace camel::runtime {

namespace sem = camel::core::sem;

struct ResourceOwner;

/// One access of a node to a resource, resolved in the node's graph.
struct NodeAccess {
    sem::Resource resource;
    sem::AccessMode mode = sem::AccessMode::ReadModifyWrite;
    sem::ResourceRegion region;
    /// The node of the same graph whose value names the resource (the input the declaration's
    /// binding selects); kInvalidNodeRef for an ambient resource and for `anyValue`.
    gc_node_ref_t value = kInvalidNodeRef;
    /// The resource cannot be told: any resource of its class the node can reach (an
    /// undeclared operator's operand of unknown origin, an element of a loop's array, a call
    /// through a value). Its class is the class it may reach; the mode is the access it makes.
    bool anyValue = false;
    /// What the resource's declaration says about it (design principles 3.3, the resource effect
    /// system): the words a `resource` declaration wrote, empty for a resource no declaration
    /// names. Carried here because the order check reads a node's accesses and not the operator's
    /// spec, and the promise is the resource's; whether two accesses commute is `sem::commute`'s
    /// answer, never a flag read here.
    sem::ResourceModifiers modifiers;
    /// The access is the reading of a function value handed to a call whose own resources are
    /// open: it stands for what that value's caller may run, not for a resource this node names.
    bool open = false;
    /// The access is the "global" reading: it meets every resource, whatever its class or name.
    /// Two things read that way: the `*` entry of a signature (`uses *`, `uses var *`, `uses [*,
    /// var *]`) and the synthetic reading of an outside effect when no access names one. It is no
    /// resource an operand or a name could be bound to, so such an access always carries
    /// `anyValue`.
    bool global = false;

    bool operator==(const NodeAccess &) const = default;
};

/// What one node does to resources.
struct NodeResources {
    std::vector<NodeAccess> accesses;
    sem::ResultAlias result;
    /// The resource the node allocates. A class of Unknown names no one resource: the node may
    /// allocate a resource of any class (a call through a function value whose graph is not in
    /// hand), and is counted as touching one so two calls are never taken for one value.
    std::optional<sem::Resource> allocates;
    bool external = false;
    /// The accesses come from declarations (and the footprints of graphs built from them); false
    /// when any part is the conservative reading of something undeclared or unknown.
    bool declared = true;
    /// The node reads the spelling of a value.
    bool spelling = false;
    /// The node hands a call a value whose function type leaves the callback's reach open.
    bool usedOpenCallback = false;
    /// The node's reading includes the conservative value of something that names no resources:
    /// every class the program can hold, and (unless `unknownOpen`) an outside effect.
    /// `unknownOpen` marks that contribution as the caller's, not the node's own promise.
    bool unknownAll  = false;
    bool unknownOpen = false;
    /// The part of `external` that comes from a value the node's caller supplies.
    bool openExternal = false;
    /// The ambient reads the reading observed and then removed from `accesses`: they are not part
    /// of a signature's promise and are reported where the read is written.
    std::vector<NodeAccess> observedReads;
    /// Why the node's reading is not complete, one entry per statement the reading could not name.
    std::vector<std::string> unknown;

    /// Touches no resource: no access, nothing allocated, no external effect (how the result
    /// relates to the operands' resources is not a touch).
    bool none() const { return accesses.empty() && !allocates && !external; }
    bool operator==(const NodeResources &) const = default;
};

/// Where the resources a function value handed to a call brings are written down. The compiler's
/// effect analysis and the runtime's footprint write different readings, so each side supplies a
/// sink; `readFunctionArgument` is the one traversal that decides what the value brings. An open
/// argument (an open signature, or a capture the value names only by position) calls
/// `openArgument`; otherwise the signature's ambient, parameter, anyOf, external and spelling
/// parts are handed over in the order it records them.
class FunctionArgumentSink {
  public:
    virtual ~FunctionArgumentSink()                                        = default;
    virtual void openArgument()                                            = 0;
    virtual void ambientUse(const sem::ResourceSignature::AmbientUse &use) = 0;
    virtual void parameterUse(const sem::ResourceSignature::ParamUse &use) = 0;
    virtual void anyOf(const sem::AnyUse &use)                             = 0;
    /// The value's clause wrote `*`: every resource, with this access.
    virtual void anyResource(sem::AccessMode mode)                         = 0;
    virtual void external(bool value)                                      = 0;
    virtual void spelling(bool value)                                      = 0;
};
void readFunctionArgument(
    const camel::graph::GraphView &graph, gc_node_ref_t operand, FunctionArgumentSink &sink);

/// Where the function-typed operands of a call are handed to the side that reads them.
/// `openCallback` is called once, before any operand, when the callee has an open callback
/// parameter: the side replaces what its signature said about that parameter. Every function-typed
/// operand follows in the callee's parameter order (`with` arguments first, then ordinary ones),
/// with kInvalidNodeRef where the call supplies none. The compiler adds the operands for every
/// call; the runtime only needs them once `openCallback` was called, and both read the same list.
class FunctionCallArgumentSink {
  public:
    virtual ~FunctionCallArgumentSink()          = default;
    virtual void openCallback()                  = 0;
    virtual void argument(gc_node_ref_t operand) = 0;
};
void addFunctionCallArguments(
    const camel::graph::GraphView &graph, gc_node_ref_t call,
    const core::type::FunctionType *calleeType, size_t withArgBase, FunctionCallArgumentSink &sink);

/// A function value standing at one of a node's operands: the function type it carries, the clause
/// that type writes for the position, and the graph the owner resolves behind the value (null when
/// the program names none).
struct FunctionValueAt {
    const core::type::FunctionType *function = nullptr;
    core::FunctionValueClause site;
    const camel::graph::Graph *body = nullptr;
};
std::optional<FunctionValueAt> functionValueAt(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node,
    const sem::ResourceBinding &where);

/// What running `graph` once does to resources it receives (bindings Norm, With and Capture are
/// its norm ports, with ports and closure ports), to ambient state, and outside the program.
/// Accesses to resources the graph makes itself are not part of `accesses`; regions are whole.
/// The summary also carries two facts about the call's result that cannot be written in a
/// signature or printed in a type: where the result comes from and what it allocates. A caller
/// of a known graph reads both from here; a call through a function value, which has no graph in
/// hand, reads its result as unknown and its allocation as possibly one of any class.
struct GraphFootprint {
    std::vector<sem::ResourceAccess> accesses;
    /// It touches resources it cannot name (an undeclared operator on a value of unknown origin,
    /// a call through a value): any resource of the classes listed may be read and written, with
    /// the access each entry carries. One entry per class, the modes united.
    std::vector<sem::AnyUse> anyOf;
    /// It reaches every resource, with this access: a call of a `uses *`/`uses var *` function or
    /// operator, and the conservative reading of an operator that declares nothing (`[*, var *]`).
    /// The access is the "global" one of `NodeAccess::global`, kept as one entry of its own so its
    /// mode reaches the signature a body publishes.
    std::optional<sem::AccessMode> anyResource;
    /// Where the graph's return value comes from (docs/design/evaluation/resources.cn.md 6): Fresh
    /// when it makes one, Same when it returns one of its norm ports (directly, through a GATE or
    /// through a call that returns the parameter), Unknown otherwise. A `Same` names the norm port.
    sem::ResultAlias result;
    /// A resource the graph or one of the graphs it calls allocates; a fact the caller counts
    /// when it is the caller's own result or a later access's origin. It is not an access and
    /// takes no part in ordering or in the accesses a declaration covers. A class of Unknown says
    /// the graph may allocate a resource of any class, not that it allocates none.
    std::optional<sem::Resource> allocates;
    bool external = false;
    bool declared = true;
    /// The graph reads spelling.
    bool spelling = false;
    /// The graph hands a call a value whose function type leaves the callback's reach open.
    bool usedOpenCallback = false;
    /// The graph's reading includes the conservative value of something that names no resources;
    /// `unknownOpen` marks that value as one the graph's caller supplies.
    bool unknownAll  = false;
    bool unknownOpen = false;
    /// The classes of `anyOf` that stand for a value the graph's caller supplies (`unknownAll`
    /// with `unknownOpen`), and the part of `external` that stands for one.
    std::vector<sem::AnyUse> openAnyOf;
    bool openExternal = false;
    /// The part of `anyOf` and `external` that is the graph's own: what its body reaches itself,
    /// not what a value supplied by its caller brings (the declaration check reads this part for a
    /// body with an open callback parameter).
    std::vector<sem::AnyUse> ownAnyOf;
    bool ownExternal = false;

    bool operator==(const GraphFootprint &) const = default;
};

/// Facts of a body that its function type does not carry: where its return value comes from and
/// what it allocates (docs/design/evaluation/resources.cn.md 6), and whether it -- or a function a
/// direct call of it names, followed transitively -- holds an atomic region, which a `do atomic`
/// block that calls it would nest inside its own (`settleAtomicBlock`). A record kept outside the
/// body -- the module cache's per-graph facts -- answers them for a declaration whose body the
/// caller does not hold.
struct GraphBodyFacts {
    sem::ResultAlias result;
    std::optional<sem::Resource> allocates;
    bool reachesAtomic = false;

    bool operator==(const GraphBodyFacts &) const = default;
};

/// Where the facts of a graph's body are read from: the one judgment every reader of "does this
/// graph have a body" asks -- the owner's `bodyFacts` hook, `Resolver::callBodyFacts` and a
/// compiler's atomic-reach walk -- so the three cannot disagree.
/// - `Here`: the body is (or is being) built here and is read by walking the graph.
/// - `Record`: a module-cache hit left the declaration graph a placeholder; the record its hit
///   kept names the facts. A placeholder without a record is a compiler defect (not a hit).
/// - `NativeDeclaration`: a body-less declaration -- a native function's declaration or a rule's
///   binding graph -- that has no body anywhere and no record. Its result alias and allocation
///   answer unknown, never fresh: a write through the result is kept, not dropped as local.
/// The question is never answered by counting nodes: a declaration graph carries a port node for
/// every parameter, and a graph being built from source is not a placeholder and never reads a
/// record.
enum class GraphBodyPlace { Here, Record, NativeDeclaration };

/// A node named together with the graph it belongs to: a value a capture came from may be a node
/// of another graph, and its number alone would not say which graph to read.
struct GraphNodeRef {
    const camel::graph::Graph *graph = nullptr;
    gc_node_ref_t node               = kInvalidNodeRef;

    bool valid() const { return graph != nullptr && node != kInvalidNodeRef; }
};

/// What the walk needs from the owner of a graph that the graph itself does not store. The view
/// answers what the graph contains; an owner answers what a reader resolves through the program
/// the graph was built in: the graph behind a function value or a name, the reach a body under
/// construction has so far, which captured values are cells of a module, and the cache a result is
/// kept under.
///
/// Every callback is optional. An owner that leaves one empty gets the reading the graph's own
/// content gives: no live reach, no module-variable identity beyond the graph's captures, and no
/// cache shared across calls.
struct ResourceOwner {
    /// The graph a direct call, a Bind or a named function value runs. Null when the owner
    /// resolves none. Unlike `GraphView::calleeOf`, the answer includes BIND targets and names
    /// resolved through the owner's environment table.
    std::function<const camel::graph::Graph *(const camel::graph::Graph &, gc_node_ref_t)> callee;
    /// The graph a function value at a node runs, through gates, a function constant or a
    /// closure. Null when the owner names none.
    std::function<const camel::graph::Graph *(const camel::graph::Graph &, gc_node_ref_t)>
        functionTarget;
    /// The reach of a body that is being built or has an inferred signature, when that reach is
    /// not the one its function type writes. Empty answers through the function type.
    std::function<std::optional<sem::ResourceSignature>(const camel::graph::Graph &)> liveSignature;
    /// Where a body's result comes from, what it allocates and whether it reaches an atomic
    /// region, for a graph whose body the owner does not hold (a declaration a module-cache hit
    /// left unbuilt) and keeps a record of instead. A record names every fact for every body it
    /// carries; a record that does not is not a hit. Asked only for a graph `graphBodyPlace`
    /// answers `Record`; a body-less graph with no record answers unknown in `callBodyFacts`,
    /// never fresh, so a write through the result is kept and ordered rather than dropped as local
    /// to the callee.
    std::function<std::optional<GraphBodyFacts>(const camel::graph::Graph &)> bodyFacts;
    /// Where this graph's body facts are read from (GraphBodyPlace). Empty answers `Here`. The one
    /// judgment `callBodyFacts` reads; the compile owner answers it from the graph's placeholder
    /// mark and from whether the declaration it was made for writes a body at all.
    std::function<GraphBodyPlace(const camel::graph::Graph &)> graphBodyPlace;
    /// An ambient resource name as the module reading the graph names it. A published signature
    /// or operator record names its own module's resource bare; the reader of another module
    /// binds that resource through an import, so the reading resolves the name before comparing
    /// it with the reader's clause. Empty, or a name this module has no binding for, keeps the
    /// name as written.
    std::function<std::string(const std::string &)> ambientName;
    /// Whether the body's reach may still grow. A cache does not keep a value computed for an
    /// open body.
    std::function<bool(const camel::graph::Graph &)> bodyOpen;
    /// The module variable a captured value is, by the name it reaches as ambient state. Empty
    /// when the value is a capture of a function or a value the body made.
    std::function<std::optional<std::string>(const camel::graph::Graph &, gc_node_ref_t)>
        moduleVariable;
    /// The node a capture port captured from, in the graph that made the capture.
    std::function<std::optional<GraphNodeRef>(const camel::graph::Graph &, gc_node_ref_t)>
        captureOrigin;
    /// The captured values of a graph, by capture position, as the nodes they came from.
    std::function<std::vector<GraphNodeRef>(const camel::graph::Graph &)> capturedValues;
    /// The footprint cached for the graph by a caller that keeps one, and the write that keeps it
    /// there. The owner decides the lifetime and invalidation of what it keeps.
    std::function<std::optional<GraphFootprint>(const camel::graph::Graph &)> cachedFootprint;
    std::function<void(const camel::graph::Graph &, GraphFootprint)> cacheFootprint;
    /// The graph a view belongs to, for a caller that holds only the view.
    std::function<const camel::graph::Graph *(const camel::graph::GraphView &)> graphOfView;
    /// The program graph face: the entry graph, every graph the program holds, the graph an id
    /// names, whether the program holds a graph, and the graphs a graph's reference table reaches
    /// (a function value, a nested body, a declaration, and a call resolved by name). These
    /// resolve and enumerate graphs only; they compute no resource and no effect.
    std::function<const GCGraph *()> root;
    std::function<std::vector<const GCGraph *>()> graphs;
    std::function<const GCGraph *(GraphId)> graph;
    std::function<bool(const GCGraph &)> holds;
    std::function<std::vector<const GCGraph *>(const GCGraph &)> references;
};

/// The program graph face of an owner, empty when the owner states none. These forward to the
/// owner's callbacks; a reader that holds an owner reads graphs through them.
const GCGraph *ownerRoot(const ResourceOwner &owner);
std::vector<const GCGraph *> ownerGraphs(const ResourceOwner &owner);
const GCGraph *ownerGraphById(const ResourceOwner &owner, GraphId id);
bool ownerHolds(const ResourceOwner &owner, const GCGraph &graph);
std::vector<const GCGraph *> ownerReferences(const ResourceOwner &owner, const GCGraph &graph);
std::vector<const GCGraph *> ownerReachableGraphs(const ResourceOwner &owner, const GCGraph *root);

/// The footprint of a graph read through the walk's unified face: the graph's content through its
/// view, and what only its owner resolves through `owner`.
GraphFootprint footprintOf(const ResourceOwner &owner, const camel::graph::Graph &graph);
GraphFootprint footprintOf(const ResourceOwner &owner, const camel::graph::GraphView &view);

/// The accesses of one node of a graph read through the same face.
NodeResources
resourcesOf(const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node);

/// One class in which the effects of a body are not within what its operator declares.
struct BeyondDeclaration {
    /// "access", "alloc" or "external": the class the declaration does not cover.
    const char *cls = "";
    /// What in that class is beyond: the resource and how it is touched, the allocated class, or
    /// that the body is visible outside the program.
    std::string detail;
};

/// Whether the effects of a body are within what its operator declares: the judgment every
/// `#impl` body owes its operator, as a pure function of the two readings, so that the place it is
/// asked at can move without the judgment moving with it.
///
/// A body that touches nothing is within every declaration. An access is covered by a declared
/// access to the same resource with a mode at least as strong (a read-modify-write or an atomic
/// update covers a read and a write); an allocation is covered by the declared allocation of the
/// same resource; a body visible outside the program is covered by a declared external effect.
/// `spelling` is not an effect and is not read here.
///
/// `bodyAllocations` is what the body's own nodes allocate. It is a separate reading because a
/// graph's footprint is over the resources it *receives* -- what a graph makes itself is not part
/// of it -- while a declaration that states an allocation is a promise about what the body makes,
/// and the two are compared here.
bool bodyWithinDeclaration(
    const GraphFootprint &body, const core::sem::ResourceSpec &declared,
    std::span<const sem::Resource> bodyAllocations = {});

/// The classes of `body` its declaration does not cover, one entry each; empty when the body is
/// within the declaration (`bodyWithinDeclaration`).
std::vector<BeyondDeclaration> effectsBeyondDeclaration(
    const GraphFootprint &body, const core::sem::ResourceSpec &declared,
    std::span<const sem::Resource> bodyAllocations = {});

/// Where a value comes from within one activation of its graph, seen through GATEs.
struct ValueOrigin {
    enum class Kind : uint8_t {
        Fresh,   // made by this node in this activation (an operator whose result is fresh, a COPY)
        Port,    // received: a norm or with port, a closure port
        Unknown, // anything else (a call's result, a projection, a value read from a variable)
    };
    Kind kind          = Kind::Unknown;
    gc_node_ref_t node = kInvalidNodeRef;

    bool operator==(const ValueOrigin &) const = default;
};

/// The owner resolves a call's result: a FUNC or CALL node's value may be its callee's result,
/// which is a fact about the callee's graph (or its function type).
ValueOrigin originOf(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t value);

/// Whether the values of `a` and `b` (nodes of `graph`) may be the same resource: the same
/// origin; never two different fresh allocations, nor a fresh allocation and a received value
/// (what a caller passes exists before the activation that allocates); otherwise yes (two ports
/// may receive one cell), except two `var` ordinary parameters of this graph, which are two cells
/// because a call that gives one name to both is refused (`VarArgumentSameRoot`, design principles
/// 3.5) -- a `var` parameter whose type is a handle keeps the yes, as two names of one handle are
/// one object.
bool mayAlias(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b);

/// The bounding box of the elements a mapped region reaches: one inclusive [lo, hi] per axis
/// of the resource, or `empty` when the instance's domain has no point.
struct RegionBounds {
    bool empty = false;
    std::vector<std::pair<int64_t, int64_t>> axes;
};

/// The bounds of `region` (ResourceRegion::Kind::Mapped) in `instance`, the index instance of
/// the node that accesses it: the range of each coordinate of the map it names over the domain
/// (the guard ignored: a superset). nullopt when it cannot be told (not Mapped, an indirect or
/// non-affine map, an unknown parameter): read as the whole resource.
std::optional<RegionBounds>
regionBounds(const camel::core::sem::IndexedInstance &instance, const sem::ResourceRegion &region);

/// Whether two regions of one resource may overlap; unknown bounds (nullopt) overlap anything
/// that is not empty.
bool regionsMayOverlap(const std::optional<RegionBounds> &a, const std::optional<RegionBounds> &b);

/// Why two nodes must keep their relative order.
enum class ConflictKind : uint8_t {
    None,
    Resource, // they touch overlapping parts of one resource and at least one writes
};

std::string_view conflictKindName(ConflictKind kind);

struct ResourceConflict {
    ConflictKind kind = ConflictKind::None;
    /// Resource: the accesses of the two nodes (indexes into their NodeResources::accesses).
    size_t accessA = 0, accessB = 0;
    /// One line, for diagnostics and tests.
    std::string why;

    explicit operator bool() const { return kind != ConflictKind::None; }
};

/// Whether nodes `a` and `b` of `graph` conflict (see ConflictKind). Symmetric.
ResourceConflict resourceConflict(
    const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b);

/// Whether the sync edge `earlier -> later` is a read's wait on a write (docs/design/evaluation/
/// resources.cn.md 7): the earlier node writes a resource through a value (or names it as an
/// ambient resource), and the later node reads that same resource. Two values of one reference
/// type may name one box, so a write through one and a read through the other are one resource's
/// write and read (reference 6.8, 6.9); the reference value decides only what an `overwriting`
/// write covers, and a pair the builder left an edge on is read here by the rule the builder
/// ordered it with. A read-modify-write and an atomic update read the state they replace, so they
/// wait as a read does; a plain write to the resource is the chain's next statement writing it and
/// that pair keeps only its order edge. A node that reads one resource and writes another still
/// waits on the read's write. A `*` access, or an access of unknown class, stands for every
/// resource (resources.cn.md 7: a `*` read reads every resource): a write of every resource is a
/// write of each resource a later read names, and a read of every resource reads each write before
/// it, so either side of the pair is met as if it named the other's resource.
///
/// This is the one reading of what a wait is: the draft's edge writers, the chain facts
/// (`occupiesChainPlace`), the rewiring of a chain place, the inliner's place resolution and the
/// commit's sync check all ask it, so no two of them can disagree about which sync predecessors are
/// the chain and which are waits. The chain link is every other sync edge. This pair reading asks
/// it of two lists of accesses; the graph reading below asks it of two nodes, which is what an edge
/// has.
bool readsWaitOnWrite(const NodeResources &earlier, const NodeResources &later);

/// The kind of the sync edge `earlier -> later` of `graph`, asked of `owner`'s tables: the one
/// answer to which kind the edge is (`SyncWaitKind`, draft.h): `InlinedBody` when the later node is
/// code an inline splice moved into the block and the earlier node is the statement it waits on
/// (the regions' answer, no table consulted); otherwise `ReadOnWrite` or `None` by the pair reading
/// below. `readsWaitOnWrite` is this answer being not `None`; a caller that means a read of a write
/// -- the inliner carrying a call's waits to the body's code that takes its place -- asks this for
/// `ReadOnWrite` exactly.
SyncWaitKind syncWaitOf(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t earlier,
    gc_node_ref_t later);

/// Whether the sync edge `earlier -> later` of `graph` is a wait beside the chain, not a link of
/// it. Two edges are waits: a read's wait on a write, asked of what the two nodes stand for in the
/// block they sit in (docs/design/evaluation/resources.cn.md 7), and an effect, may-fault node or
/// chain-place GATE of a body an inline splice moved into the block waiting on the statement
/// written before the call (docs/design/evaluation/evaluation.cn.md 4; docs/design/graph-model/
/// model.cn.md 5.2). The first is read through the standing of a node that owns regions: a node
/// that owns regions stands for the accesses of the nodes in them (and of the regions those nodes
/// own, on down), which is how a region's effects are represented in the block around it, and the
/// same standing the order pairs read (`orderStandsOf`). The builder puts a read's wait on the
/// owner node when the read is inside a region it owns, and a region's write stands on the owner
/// likewise; `resourcesOf` gives an owner node no accesses of its own (a PICK, a LOOP: no other
/// kind reaches a resource through this node), so the pair reading alone would call those edges the
/// chain's next statement and disagree with the graph they were written on. A node that owns no
/// region stands for itself. The second is read from the regions alone: the later node is code an
/// inline splice moved into the block (its innermost enclosing region is an `Inline` region) and
/// the earlier node is code of the block around it, outside that region. The splice writes that
/// wait for every node the body's own sync waits do not carry to the statement before the call
/// (`addSpliceOrderEdges`), so a fault in that statement still stops the body's effects; the
/// body's other effects follow the body's own chain, so the edge is beside the block's chain and
/// not a link of it, as a read's wait is. This reading and the pair reading are the one question
/// `syncWaitOf` answers, and this is the question `syncWaitOf` being not `None`; the draft's chain
/// facts, the inliner's place resolution and the commit's sync check all ask `syncWaitOf` (or this
/// as its "is a wait at all").
bool readsWaitOnWrite(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t earlier,
    gc_node_ref_t later);

/// Whether one access, made once in every round of a repetition, conflicts with the same access
/// made in another round. The pair a repetition asks about is an access and itself: which round
/// runs first is not written down, so no data edge, sync edge, order edge or region's GATE input
/// could order the two. This is the one answer to that question -- the commit's refusal of a write
/// in an EACH body and the lowering that gives a comprehension a LOOP instead both read it. It
/// reads the resource's modifiers: a write to an `unordered` resource commutes with itself, so the
/// rounds that make it may overlap, and a write that does not commute is the conflict. An atomic
/// update whose answer the program reads conflicts with itself even on an `unordered` resource:
/// the answer is the state before the update, so a reader can tell which round ran first
/// (evaluation 9). `resultUsed` is the caller's answer to whether the answer is read; a caller
/// that cannot tell -- a footprint does not say -- reads it as used.
bool roundConflictsWithItself(
    const camel::core::sem::ResourceModifiers &modifiers, camel::core::sem::AccessMode mode,
    bool resultUsed);

/// Whether the rounds of the repetition `owner` runs in `graph` may conflict: any access of the
/// regions it owns (its body and its condition) that conflicts with itself in another round.
bool roundsConflict(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t roundOwner);

/// Whether the rounds of the repetition `owner` write, and no write conflicts with the same write
/// in another round: the rounds may overlap while they write (their resources are declared so that
/// two such writes cross each other). It is derived from the body's accesses by the same rule as
/// `roundsConflict`, and kept nowhere in the graph, so an edit of the body cannot leave it stale.
bool roundsOverlap(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t roundOwner);

// ---- Region footprints -------------------------------------------------------------------------
//
// A footprint question is asked of a piece of a graph: a set of nodes, or a region (the nodes it
// holds, everything under it), or a node (the code it stands for: a repetition owner is the nodes
// of the regions it owns -- one round; any other node is itself). One implementation answers all
// three: the set of nodes is the question, the other two spellings say which set.
//
// A round that makes a value of its own does not share it with the round before: an access whose
// resource is a fresh allocation of a node of the set is `local`, and two local accesses never
// meet, whichever rounds they are in. What a round receives (a port, a captured value, the state a
// repetition carries) is shared: an access to it meets the same access of another round.

/// One access a set of nodes makes, with the node that makes it and whether the resource it names
/// is the set's own.
struct FootprintAccess {
    NodeAccess access;
    gc_node_ref_t node = kInvalidNodeRef;
    /// The resource is a fresh allocation of a node of the set: each round that runs the set makes
    /// its own, and two accesses to it do not meet across rounds.
    bool local                                     = false;
    bool operator==(const FootprintAccess &) const = default;
};

/// What a set of nodes does to resources: its accesses, whether it writes or reaches outside, and
/// whether any of it cannot be told. `unknown` covers an access of a resource the reading cannot
/// name (an unknown class, a value of unknown origin, the global resource) and a reading that is
/// not from declarations: commutation is refused then, because it cannot be proven.
struct RegionFootprint {
    std::vector<FootprintAccess> accesses;
    bool external                                  = false;
    bool writes                                    = false;
    bool unknown                                   = false;
    bool declared                                  = true;
    bool operator==(const RegionFootprint &) const = default;
};

/// The nodes `region` holds: every node whose innermost region is `region`, and every node of a
/// region it owns under them, transitively. Both a published graph and a draft answer through the
/// shared view.
std::vector<gc_node_ref_t>
regionNodes(const camel::graph::Graph &graph, camel::graph::RegionId region);
/// The nodes the regions `roundOwner` owns hold, with everything under them: the nodes one round of
/// the repetition runs. Empty for a node that owns no region.
std::vector<gc_node_ref_t> roundNodes(const camel::graph::Graph &graph, gc_node_ref_t roundOwner);
/// The footprint of a set of nodes of `graph`. A node repeated in `nodes` is counted once.
RegionFootprint footprintOfNodes(
    const ResourceOwner &owner, const camel::graph::Graph &graph,
    std::span<const gc_node_ref_t> nodes);
/// The footprint of a region: the special case of `footprintOfNodes` over `regionNodes`.
RegionFootprint footprintOfRegion(
    const ResourceOwner &owner, const camel::graph::Graph &graph, camel::graph::RegionId region);
/// The footprint of the code a node stands for: a LOOP or an EACH is the nodes of the regions it
/// owns (its round); any other node is itself. What `commute(e, e)` asks about, twice.
RegionFootprint
footprintOfNode(const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node);
/// Whether the write a footprint makes is one a region owes: an outside effect that itemizes
/// nothing (`external` with no access), a write of every resource, a write that reaches outside
/// the program or of a `Handle`, and a write the reading could not place (`unknown`). It is
/// `core::sem::writesForTheRegion` read over the accesses a resolved footprint holds, so the
/// question one node's effect is asked and the question its region's write edge is asked get the
/// same answer.
bool footprintOwesWrite(const RegionFootprint &footprint);
/// Whether two footprints commute: no access of one meets an access of the other with which it
/// conflicts (`sem::accessesConflict`). `false` when either cannot be told (`unknown`).
bool footprintsCommute(
    const ResourceOwner &owner, const camel::graph::Graph &graph, const RegionFootprint &a,
    const RegionFootprint &b);
/// Whether two copies of the node's code commute: the rounds of a repetition, the accesses of any
/// other node. One reading of the node's footprint, judged against itself.
bool nodeCommutesWithItself(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node);

/// Computation dependence: `later` uses the value of `earlier`, directly or not, through Norm
/// and With edges only.
bool dependsOn(const GCGraph &graph, gc_node_ref_t later, gc_node_ref_t earlier);

/// Any path from `a` to `b`, control edges included.
bool orderedBefore(const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b);

/// The two nodes that stand for `a` and `b` in the innermost region both are judged in: a node
/// itself when it sits in that region, and the owner of the region around it when it sits under
/// one. The order between two accesses is asked of these two nodes and not of the nodes
/// themselves -- a node inside a loop stands in the region around the loop as the loop node, and
/// the two nodes of a pair are one effect seen at two depths when one thing stands for both (an
/// owner and what it stands for, two regions of one owner): there is no answer then.
std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
orderStandingPair(const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b);

/// The pairs of nodes of `graph` that conflict on a resource in the region they stand in and that
/// no path orders, over the regions `scope` touches: the order reading of analysis 4.1, the same
/// walk the commit's `Order` check reads (`commitViolation`), exposed for a caller that reads a
/// graph as a whole. Each pair is `(the smaller node, the larger node)` and the list is sorted, so
/// two readings of two versions of one graph compare as sets.
/// A pair the graph does not order is two effects on one resource the program left unordered
/// (design principles 16, undecided: writes through references outside a sync block).
std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> unorderedOrderPairsIn(
    const ResourceOwner &owner, const GCGraph &graph, std::span<const gc_node_ref_t> scope);

// ---- Which port of a graph an access came through
// -------------------------------------------------
//
// A resource use that reaches its graph through a port is written down by the port's number in the
// graph's own numbering (sem::ResourceSignature: `with` parameters first, then ordinary ones, and a
// capture by its position). Two readers need that number, and they must not spell it themselves:
// this analysis binds an access to the port it came through, and the GIR printer says which port a
// drawn node is. The last group is the one that bit -- a graph that a direct call already runs
// holds the values it captured as further `with` ports after the ones it declares
// (`Builder::captureInto`), and numbering those by their `with` index names a slot no clause ever
// wrote. `Builder::numberBodyPorts` numbers them by their capture position, so this does too.

/// A port, in the group whose numbering names it (`camel::graph::PortGroup`: the graph's one name
/// for the three groups a port belongs to).
struct PortPlacement {
    camel::graph::PortGroup group = camel::graph::PortGroup::Normal;
    /// The index the group's own numbering gives this port: the norm port's position, the declared
    /// `with` port's position, or the capture's position in the graph's capture table.
    size_t index = 0;
};

/// How many `with` ports `graph` declares: all of its context ports. A graph's captures are its
/// capture ports, so no `with` port stands for a capture.
size_t declaredWithPorts(const GCGraph &graph);

/// Which group `ref` is a port of, and where it stands there. A node of no group answers nothing --
/// no built graph has one, and a reader that meets one has no number to give.
std::optional<PortPlacement> portPlacement(const GCGraph &graph, gc_node_ref_t ref);

// ---- The place a value handed back for a `var` argument stands for
// ----------------------------------------------------------------
//
// A `var` parameter is a value handed in and handed back (design principles 3.5): the call's value
// is the pack of its result and the final value of each `var` argument (`FunctionType::
// loweredExitType`), and each of those parts is the caller's own place -- the value the call
// received -- not a value the callee made. A reader that takes such a part for a value made in the
// body under-reports what the body reaches (an access through the part is an access through the
// place) and releases the caller's value too early (the part is a use of the place, not its end).

/// The place `value` stands for when it is a value handed back for a `var` argument of a direct
/// call: the value the call received for that argument, in this graph's numbering. Nothing when
/// `value` is not one of those parts, or when the pack is not a direct call's (a call through a
/// value states its own types, and the place is not read from them here).
std::optional<gc_node_ref_t> handedBackPlaceOf(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t value);

/// The graph a FUNC node calls, answered by whoever holds the graphs: `Program::calleeOf` when a
/// caller holds one, the owner's own resolver when it does not (a fact computation is anchored on
/// a graph and reads another through the store, `facts::GraphAccess::callee`).
using CalleeGraphOf = std::function<const GCGraph *(const GCGraph &, gc_node_ref_t)>;

/// The same answer for a caller that reaches the callee through `calleeOf` rather than through a
/// program. The two entries read one implementation, so a reader that has a program and one that
/// has only the graphs' owner cannot disagree about which part of a pack is a place.
std::optional<gc_node_ref_t>
handedBackPlaceOf(const GCGraph &graph, gc_node_ref_t value, const CalleeGraphOf &calleeOf);

// ---- Effect containment, the first commit check of the effect analysis --------------------------
//
// docs/design/evaluation/effect-facts.cn.md 4: "at each call site, the footprint of the function
// value called (by instantiation) must not exceed what the type at the call site declares; when it
// does, refuse, and the diagnostic names the call node and the accesses that are beyond". Read off
// the analysis above -- `footprintOf` for what the body does, the graph's function type for what it
// says -- and nothing else.
//
// It is a query rather than a check here because what to do with the answer -- which diagnostic,
// carrying which pass name -- belongs to the pass boundary that knows the pass (execute/pass.cpp).
// A pass that rewrites through the graph module alone cannot build an effectful node, so for it the
// answer is a theorem and it does not ask (GraphIRPass::rewritesThroughTheGraphModuleOnly).

/// A call site of one graph that does more than its type says: the node, the type it declares as
/// the declaration spells it, and the accesses of the footprint the declaration does not cover.
struct EffectContainment {
    gc_node_ref_t call = kInvalidNodeRef;
    /// The declared clause, in the spelling a type uses (`pure`, `uses var console`).
    std::string declared;
    /// The accesses beyond it, one line each, sorted and without repeats.
    std::vector<std::string> beyond;
    /// Where the analysis could not name what the body reaches: the graph the call site runs, the
    /// node of it whose access is of unknown class, and the reason no clause can state it. A
    /// reading of unknown class is refused, not counted: a body with an access the checker cannot
    /// name cannot be proved to stay inside its clause, and a refusal has to name the node.
    /// `body` is nullptr and `unnamed` invalid when every reading could be named.
    const GCGraph *body   = nullptr;
    gc_node_ref_t unnamed = kInvalidNodeRef;
    std::string unnamedWhy;
};

/// What the check looked at and what it declined to judge. A decline is not a verdict: it is the
/// analysis saying it cannot name the resource, and the count is here so that "I looked and it is
/// fine" and "I refused to look" cannot read the same in a log -- a checker that grows its declines
/// to stay green has to make a number grow first.
///
/// One component is a refusal, not a decline: a reading of unknown class is refused (see
/// EffectContainment::unnamed), so the run stops on it. It stays counted here so that a summary of
/// a refused run says how many readings the refusal was about, and so that the line keeps six
/// components that add up to `declined()`.
struct EffectContainmentReport {
    /// Call sites whose footprint was compared with the type at the site.
    size_t checked = 0;
    /// Readings of unknown class (GraphFootprint::anyOf, or an access of class Unknown): the
    /// analysis cannot name the resource, so no clause is proved to cover it and the check refuses
    /// (EffectContainment::unnamed).
    size_t anyUnknown = 0;
    size_t anyObject  = 0;
    size_t anyHandle  = 0;
    /// A cell of a variable: not something a `uses` clause can spell
    /// (docs/design/evaluation/state.cn.md 1).
    size_t variableCell = 0;
    /// A call site the check could not read at all, counted rather than passed: no function value
    /// at its first `with` input, or one whose body the graph does not name -- a `Fill` closure
    /// value, a parameter of function type, a value an operator made. It is a gap in the analysis
    /// and not a limit of the language: there is a body behind the value, the checker just cannot
    /// find it from the graph. It has its own count for that reason, and it is a to-do, not a
    /// silence.
    size_t unresolved = 0;
    /// Readings declined for a reason the counts above do not name.
    size_t other = 0;
    /// The two numbers answer different questions and do not add up to one another: `checked`
    /// counts call sites, `declined` counts readings, and one site can contribute several readings.
    /// The summary line says which unit is which, so that no one reads "19 checked plus 3 declined"
    /// as 22 call sites.
    size_t declined() const {
        return anyUnknown + anyObject + anyHandle + variableCell + unresolved + other;
    }
};

/// The first call site of `graph` -- FUNC and CALL nodes, by node order -- whose callee does more
/// than the type there says, or nullopt when every call site is covered. A type that carries no
/// clause (Generic) promises nothing and `covers` says it covers anything: it is not a violation.
/// So is a call through a value the graph does not resolve: there is no body to compare.
///
/// An external resource is judged by name and a handle by the parameter that names it. A reading
/// the analysis cannot name at all -- `ResourceClass::Unknown`: an operator that declares nothing,
/// a call through a function value whose type publishes no clause, an access of no nameable port --
/// is refused: nothing proves such a body stays inside its promise, and "a possibility is not an
/// access" cannot be read as "the promise holds". The refusal names the node and the reason
/// (EffectContainment::body, `unnamed`, `unnamedWhy`).
///
/// Two readings stay counted and passed. A cell of a variable: its mutability is declared where the
/// variable is (docs/design/evaluation/state.cn.md 1), not in a `uses` clause, so the clause is not
/// the place that promises about it, and writing variables is what the order check asks about. And
/// a class the footprint names but a clause cannot spell (`any object`, `any handle`): the analysis
/// knows the class and the design models "may reach any one of them" deliberately (design
/// principles 3.3, effect masking), so refusing it is an item of its own and not this one.
///
/// `report`, when given, counts what was judged and what was declined.
std::optional<EffectContainment> effectContainmentViolation(
    const ResourceOwner &owner, const GCGraph &graph, EffectContainmentReport *report = nullptr);

/// The clause a graph's body writes: `footprintOf` measured, said in the graph's own numbering --
/// the same conversion `effectContainmentViolation` compares a call site against, read the other
/// way. A pass that rewrote a body reads it to bring the type over that body up to date, instead of
/// leaving a caller to find out at the next boundary. The graph is read through the graph face, so
/// a frozen graph and a draft answer through the same call.
sem::ResourceSignature bodySignature(const ResourceOwner &owner, const camel::graph::Graph &graph);

/// The part of `bodySignature` that is the graph's own: the classes and external flag an open
/// callback parameter contributes are dropped. A declaration with such a parameter is judged
/// against this part; the callback's resources belong to the argument and are checked at the call.
sem::ResourceSignature
bodyOwnSignature(const ResourceOwner &owner, const camel::graph::Graph &graph);

/// `declared` widened to name everything `body` names and never narrower: what a type has to carry
/// once the body under it reaches more than the clause did. A clause the `body` cannot be written
/// as leaves `declared` as it is (widening never invents a promise the language cannot spell).
sem::ResourceSignature
widened(const sem::ResourceSignature &declared, const sem::ResourceSignature &body);

/// The text forms (core.resources, test output).
std::string toString(const NodeAccess &access);
std::string toString(const NodeResources &resources);
std::string toString(const GraphFootprint &footprint);

// ---- The commit checks of the effect analysis, asked of one graph as one question
// ----------------
//
// docs/design/evaluation/effect-facts.cn.md 4 names the two things a commit owes the program it
// publishes. They are one question here because both commit paths (a pass, and the graph module's
// `commit`) have to ask both, and a second copy of either reading would be a second answer:
//
//   Effect  the footprint the graph's body reaches (resolved bottom-up from the nodes' operator
//           declarations, principle 3.3) must stay inside the clause the graph's own type
//           declares. A reading the analysis cannot name (class Unknown) is refused, at the same
//           line the call-site check draws and with the same diagnostic form -- node and reason.
//           A cell of a variable is still not judged: its mutability is declared where the
//           variable is, not in a `uses` clause.
//   Order   within one region, any two accesses to one resource of which at least one writes must
//           have a path between them in the graph (a data, sync or order edge, or a region's
//           `GATE` input). A region is the body, an arm, a loop's condition or a loop's body; an
//           owner node (the PICK or LOOP) stands in the region it sits in for every region under
//           it, so two accesses in different arms of one branch are never asked to be ordered --
//           they never both run -- while an access inside a loop and one outside are ordered
//           through the loop node. A resource a declaration names `unordered` carries no promise
//           and is passed over (principle 3.3).
//
// The reading is per graph because a commit edits graphs; which of them it must answer for is the
// caller's question (`commitViolation`'s `made` and `changed`), and which regions inside one are
// the commit's is the same pair's (the regions those nodes are in, and every region around them).
//
// Three more things are part of the same commitment. Two of them are asked by the seal every commit
// already runs, and are said here so that a reader of this file knows where each of the four lands:
//
//   Exit    the value the graph hands on is read at its exit, and the exit must be a node of the
//           function body (region 0). Asked in the seal (`validateRuntimeGraphPayloadImpl`,
//           src/kernel/runtime/graph.cpp), in every build and of every commit: it is a property of
//           the graph published, not of what the commit added, so it is not one of the two checks
//           below and does not read the tier.
//   Cycle   a graph that closes a cycle of inputs has no order any back end can run. Asked by the
//           same seal (`EdgeChecker::findCycle`, src/kernel/runtime/graph_edges.cpp), in every
//           build, before the two checks below -- one reading, not a second copy of it here.
//   Tier    the two checks above (effect, order) are asked by the edit the draft used, not by what
//           the build is. The table
//           of `docs/design/evaluation/effect-facts.cn.md` 4 is the rule, and it is why the tier
//           has two halves: the nodes the draft made (`made`) and the nodes it changed in place
//           through the low-level interface (`GraphDraft::lowLevelEdits`) -- that table's last row,
//           "add an edge, change an operator", owes all six checks and makes no node. A draft that
//           did neither owes no answer about either, in any build: the named edits keep both
//           promises, and `commitAddsAccess` reads the first half alone.

enum class CommitCheck : uint8_t {
    Effect = 0, // the body reaches past the type
    Order  = 1, // two conflicting accesses of one region no path orders
    // The two questions asked against the signature an `edit` block declares (the block is a
    // declaration position, and the proof of it is the commit's). The first says the committed
    // graph is another function than the one the block declares; the second that it touches a
    // resource the declaration does not name, and the violation names that resource.
    DeclaredSignature = 2,
    DeclaredEffect    = 3,
    // an `Atomic` region that does not stand in the body of an each-family node (design
    // concurrency, layer 4: the region holds the locks of those rounds, and a region anywhere else
    // holds locks no round takes)
    AtomicPlacement = 5,
};

std::string_view commitCheckName(CommitCheck check);

/// One region one edit changed, with its kind and the position it was written at: the draft's
/// record (`camel::runtime::EditNote`), defined once in `camel/runtime/draft.h` and included by
/// this header. The include is what puts the definition before `commitViolation`'s declaration: a
/// parameter of type `std::span<const EditNote>` instantiates the span where the declaration is
/// written, and MSVC's `<span>` builds its iterator there -- `const_reverse_iterator` is
/// `const_iterator<reverse_iterator>`, whose concept check reaches `_Span_iterator::operator--`,
/// pointer arithmetic that needs the complete element type. libstdc++'s `<span>` does that
/// construction later, if at all, so an implementation that does not needs only the name.
///
/// The parameter that carries the record (`commitViolation` below) is a pointer and a count rather
/// than a `std::span<const EditNote>`, so the declaration stands on the name alone: a pointer to an
/// incomplete type carries no arithmetic, and `const EditNote *edits = nullptr` is a default
/// argument this header can write without the record's definition.
struct EditNote;

/// A commit that must be refused: which of the two checks, the graph, the nodes the reading names,
/// and the one line the diagnostic carries. `origin` is the source position to report against (0
/// when the program does not name one), so that a caller with a diagnostic can attach it.
struct CommitViolation {
    CommitCheck check    = CommitCheck::Effect;
    const GCGraph *graph = nullptr;
    gc_node_ref_t first  = kInvalidNodeRef;
    gc_node_ref_t second = kInvalidNodeRef;
    /// The source position of the node the reading names: what to report the diagnostic against.
    uint64_t origin = 0;
    /// The source position of the edit that made the node -- the position the draft's record holds
    /// for the edit that changed the region the node is in (`EditNote::origin`), 0 when no entry of
    /// the record names one. The node a check refuses usually came from an edit and not from the
    /// program's own text, so `origin` alone points at the line the node stands on; this is what
    /// lets the diagnostic also say which edit put it there (design 8.3).
    ///
    /// What a kernel can name is the statement it edited, not its own caller: an operator's call
    /// site is lowered away before the kernel runs, so an edit records the position of the node it
    /// stood at (the `at` of a splice, the node a `replace` removed, the `before` of an `order`)
    /// and the diagnostic points there. That is the statement the edit stands at, and it is the
    /// closest reading there is; a caller that knows its own position passes it to `NamedEdit`
    /// instead.
    uint64_t editOrigin = 0;
    std::string text;
};

/// The reads one commit owes every graph it changed, built once and asked for each of them: the
/// footprint fixpoint of the program it publishes and the one of the program it started from. A
/// commit that changed several graphs asks `commitViolation` once per graph, and a walk built
/// inside that call is per graph -- the same callees' fixpoints, collected once per graph of the
/// commit. A caller that asks for several graphs of one commit builds this once and hands it to
/// each call; the answers do not change, because a walk is a pure reading of (program,
/// declaration epoch) and every graph of one commit is read against the same two programs.
/// `beforeProgram` is `commitViolation`'s argument of the same name: the program the `before`
/// graphs belong to, or null when the commit has no before side.
class CommitCheckWalks;

/// The questions a commit answers, asked of one graph: does its body stay inside the effect its own
/// type declares, and do two conflicting accesses in one region have a path that orders them? Asked
/// when the draft's edit can break either -- see the tier below -- in every build.
///
/// `made` is what the commit made here, and `changed` the existing nodes the draft changed in place
/// through the low-level interface (an operand or an operator; `GraphDraft::lowLevelEdits`). The
/// two together are the tier, and they scope both questions twice over:
///
///   * whether they are asked at all -- the table of `docs/design/evaluation/effect-facts.cn.md` 4
///   is
///     the rule, and its last row is why `made` cannot be the whole of it: "add an edge, change an
///     operator" owes all six checks and makes no node. A commit whose draft made nothing and
///     changed nothing owes no answer about either, in any build; one that made a node carrying an
///     access, or that changed a node in place, is asked both. (Reading the tier off what the draft
///     *added* alone sees only the first half: a draft that emptied a statement's chain and
///     spliced nothing would be published without a question being asked.)
///   * which regions of the graph it answers for -- the region each such node is in, and every
///     region around it up to the body (`touchedRegions`). Judging only the pairs that name one of
///     them is not enough: an owner node stands in the region it sits in for all the accesses under
///     it, so a write spliced deep inside a branch changes what the branch node carries in the
///     region outside while neither node of a pair there is one this commit touched.
///
/// The order question is asked of the graph the commit publishes: a program never carries a
/// conflicting pair of accesses with no path between them (the front end orders every such pair it
/// builds, and the edit kinds whose cells in `docs/design/evaluation/effect-facts.cn.md` 4's table
/// are empty are theorems that they cannot break that order), so an unordered pair in a commit's
/// regions is the commit's own doing and no pair a graph started from is passed over.
///
/// A *body* that already reached past its declaration is not answered that way and is not passed
/// over. The graph a commit starts from is the compiler's own product: the
/// front end built it, or a commit published it after answering for it. One whose body reaches past
/// the type its own signature declares is a graph the front end accepted beyond its type, and no
/// program writes that -- so the reading reports it as the compiler's defect
/// (`GraphBeforeEditBeyondType`, thrown from here) instead of answering the edit's effect question
/// out of a graph nobody vouches for. Asking the edited graph anyway is not the answer either: what
/// the edit added would be measured against a declaration already known to be wrong.
///
/// `beforeProgram` is the program `before` belongs to -- the one that published it -- and the
/// reading of `before` is taken there. One reading, one program version: a call's footprint is read
/// through the callee's *declared* clause, so an old graph read against the program this commit is
/// publishing measures a callee that grew in this very commit and reports a body the graph never
/// had. A draft plus the program as it is now, read together, answers about a program nobody
/// has, and the one commit that states a widened type is exactly where that bites: `tiles` widens
/// `chain` and its caller in the same commit, and the caller's old version is lawful in the old
/// program and beyond in the new one. A caller whose two programs are the same object passes
/// nothing, which is the whole answer there.
/// AsksEffects and AsksOrder are the tier (GraphDraft::editTier): which of the two questions
/// the edit record says this draft owes. Both true is the reading a caller that has no record gets
/// -- it asks both, as the commit always has; a draft whose record names only the kinds that keep
/// both promises passes both false and this reading returns nothing, in every build. The record is
/// the rule (docs/design/evaluation/effect-facts.cn.md 4's table), and the two flags are that
/// table's right-hand columns.
///
/// The tier is not the whole of the effect question. Containment compares two sides -- what the
/// body reaches and what the signature declares -- and a commit that republishes a graph under
/// another type moves the second one without making a node or adding an access. So the effect
/// question is also asked whenever the graph's declared clause differs from the clause of the graph
/// the commit started from (`before`), and a clause that narrowed is refused where the body already
/// stands outside it; the refusal names the access and both clauses. The order question has no such
/// other side: a clause says nothing about who goes first.
///
/// `walks` is the commit's shareable reads, when the caller asks about several graphs of one
/// commit: pass the same instance to every call and the walks under the two questions are built
/// once. Left null, this call builds its own, which is the reading a caller with one graph gets --
/// the answer is the same either way.
///
/// `declaration` is the type the caller wants the effect question asked against, when the caller
/// states one: a block's commit answers for the type the block declares, which is not always the
/// type the graph itself carries (`Draft<F>` opened from the head, the declaration written at the
/// position). Left null, the graph's own type is the declaration -- the reading a program's
/// `commit` and every pass take.
///
std::optional<CommitViolation> commitViolation(
    const ResourceOwner &program, const GCGraph &graph, std::span<const gc_node_ref_t> made = {},
    std::span<const gc_node_ref_t> changed = {}, const GCGraph *before = nullptr,
    const ResourceOwner *beforeProgram = nullptr, bool asksEffects = true, bool asksOrder = true,
    const EditNote *edits = nullptr, std::size_t editCount = 0, CommitCheckWalks *walks = nullptr,
    const camel::core::type::FunctionType *declaration = nullptr, bool declarationStated = false);

/// The implementation of `CommitCheckWalks`: one walk per program (the one the commit publishes
/// and, when there is one, the one it started from), each with the resolver that reads a callee's
/// footprint through it.
class CommitCheckWalks {
  public:
    explicit CommitCheckWalks(
        const ResourceOwner &program, const ResourceOwner *beforeProgram = nullptr);
    ~CommitCheckWalks();
    CommitCheckWalks(const CommitCheckWalks &)            = delete;
    CommitCheckWalks &operator=(const CommitCheckWalks &) = delete;

  private:
    friend std::optional<CommitViolation> commitViolation(
        const ResourceOwner &, const GCGraph &, std::span<const gc_node_ref_t>,
        std::span<const gc_node_ref_t>, const GCGraph *, const ResourceOwner *, bool, bool,
        const EditNote *, std::size_t, CommitCheckWalks *, const camel::core::type::FunctionType *,
        bool);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Which part of an each-family node a region stands in.
enum class EachFamilyPart {
    /// No each-family node around the region, or another control region between them.
    None,
    /// The body of an EACH: where its rounds run.
    Body,
    /// The condition of an EACH: runs in every round too, before the round.
    Condition,
};

/// Where `region` stands, looked for through the regions around it: the nearest each-family node
/// and the part of it the region is in. A region that only records where nodes came from (`Inline`,
/// `Block`) is looked through; another control region ends the walk.
///
/// The part is the place, not a yes-or-no answer: an `atomic` block is a property of the EACH and
/// is written after its `do`, which puts it in the body alone. Source text cannot spell a block in
/// a condition, so one there is a rewrite that moved it, and the placement rule takes `Body` only.
struct EachFamilyPlacement {
    uint32_t region     = 0;
    EachFamilyPart part = EachFamilyPart::None;
};
EachFamilyPlacement eachFamilyPlacement(const GCGraph &graph, uint32_t region);

/// The place of an `Atomic` region (docs/design/evaluation/concurrency.cn.md 4: "`Atomic`
/// 区域只出现在 `EACH` 的 体里"): the first one that does not stand in the body of an each-family
/// node, naming the region. `do atomic` is a property of the rounds of such a body, and the region
/// carries the locks those rounds take, so a region anywhere else carries locks no round takes --
/// no back end would ever release them.
///
/// A reading, not a refusal: the commit does not ask it. A pass that inlines a function whose round
/// is `each ... do atomic` publishes a copy of the region outside the body it came from (the
/// inliner flattens the region tree it copies), so asking this at every commit would fail a program
/// for inlining a round -- a defect of the inliner, named here rather than reported against the
/// program. Every graph the front end builds holds its regions in that body (the parser writes
/// `atomic` only after the `do`), which is the reading a run takes: `test::atomic` prints it for
/// the program it is given and for two drafts that differ in the place alone.
std::optional<CommitViolation> atomicPlacementViolation(const GCGraph &graph);

/// Whether a commit of `graph` added an access: some node `made` names carries an access (or an
/// effect outside the program). This is the first half of the tier; the
/// second half -- the nodes the commit changed in place -- is `GraphDraft::lowLevelEdits`, and
/// `commitViolation` is where the two are read together (the table of
/// `docs/design/evaluation/effect-facts.cn.md` 4). It takes no build: what a run asks is decided by
/// what the run did to the graph, and a build that answered differently would be a second answer to
/// one question.
bool commitAddsAccess(
    const ResourceOwner &program, const GCGraph &graph, std::span<const gc_node_ref_t> made);

/// A commit that would publish a graph breaking one of the two promises above: the body stays
/// inside the effect its own type declares, and two conflicting accesses in one region have a path
/// ordering them. The refusal is carried whole so that a caller which catches it reports the same
/// diagnostic the reading named, with the same graph, nodes and source position; `what()` is that
/// line. It is thrown where the graphs of a commit are read (draft_session.cpp), which is the one
/// place a graph becomes a graph either commit path can publish.
class GraphCommitRefused : public std::runtime_error {
  public:
    explicit GraphCommitRefused(CommitViolation violation)
        : std::runtime_error(violation.text), violation_(std::move(violation)) {}

    const CommitViolation &violation() const { return violation_; }

  private:
    CommitViolation violation_;
};

/// A graph a commit was asked to edit reached past the type its own signature declares, before the
/// edit: the compiler handed over a graph that is outside its own declaration.
///
/// This is not one of the two checks a commit owes the program, and it is not the program's error.
/// A graph whose own signature does not cover its body was built by the front end (or published by
/// a commit that did not answer for it) and accepted past its type, which is a defect of the
/// compiler: no program can write it. So it travels as itself and is reported as the internal error
/// of the run that asked (`RuntimeDiag::PassInternalError`), by the one receiver that already
/// reports every other exception a pass gives up with (src/kernel/execute/pass.cpp,
/// `reportPassFailure`). `what()` names the graph, the node that makes the uncovered access and the
/// clause the declaration does not cover, and says the front end is where the defect is -- a report
/// about the program would send its writer looking for a mistake they cannot make.
///
/// Thrown by `commitViolation` (src/kernel/runtime/resources.cpp), where the commit still holds the
/// graph as it started from; nothing has been published at that point, so the throw is the stop.
class GraphBeforeEditBeyondType : public std::runtime_error {
  public:
    explicit GraphBeforeEditBeyondType(std::string what) : std::runtime_error(std::move(what)) {}
};

/// The clause of the function value that arrives at a node's operand, found the way the graph
/// stores it: the value is read through the gates the graph puts between an operand and the value
/// the program handed over, and the operand is picked by the declaration's `Norm`/`With` kind and
/// index. The one lookup the runtime and the effect summary share, so a call through a value
/// (`clauseOfCall`) and a higher-order operator's operand (`clauseOfOperand`) read the same place.
core::FunctionValueClause
clauseOfOperand(const GCGraph &graph, gc_node_ref_t node, const core::sem::ResourceBinding &where);

/// The same reading for a call through a function value: the callee is the call's first `with`
/// input.
core::FunctionValueClause clauseOfCall(const GCGraph &graph, gc_node_ref_t node);

/// The same two readings over a graph of either representation, through its view.
core::FunctionValueClause clauseOfOperand(
    const camel::graph::Graph &graph, gc_node_ref_t node, const core::sem::ResourceBinding &where);
core::FunctionValueClause clauseOfCall(const camel::graph::Graph &graph, gc_node_ref_t node);

/// The diagnostic a refusal is reported as: the one `reportCommitViolation` records, and the one a
/// caller that catches `GraphCommitRefused` reports itself. The rule that made the refusal answers
/// with its `CommitViolation` carrying the check (`CommitCheck`), and this names the pair the
/// refusal travels as: `commitCheckName` the check, this the code, `commitViolationMessage` the
/// wording. Reading the code here rather than from the diagnostic channel is what lets a caller
/// that never recorded the refusal pin the same reading a run would print.
core::error::RuntimeDiag commitViolationDiag(const CommitViolation &violation);

/// The refusal worded as the diagnostic words it (`site` is the pass's name, or `graph::commit`),
/// without recording anything. A commit that answers a value reports through that value: the graph
/// module's `commit` answers the block's error value (design `graph-editing` 6.4), and a run-time
/// diagnostic stored in a run's sink ends the run, which would take away the very value the block
/// owes its program. The text is the report's own, because the report and the value must not word
/// one refusal two ways.
std::string commitViolationMessage(const std::string &site, const CommitViolation &violation);

/// Records a refusal as the diagnostic both commit paths carry, and says who asked: `site` is the
/// pass's name, or `graph::commit` for the graph module. The diagnostic is the report; the caller
/// still has to stop, which is why this answers nothing. A commit that answers an error value uses
/// `commitViolationMessage` instead: there the value is the report, and a recorded one would end
/// the run before any program read it.
void reportCommitViolation(
    const std::shared_ptr<camel::core::context::Context> &ctx, const std::string &site,
    const CommitViolation &violation);

/// Whether a pass written in Camel is asked the call-site containment check of the pass boundary
/// (`camel::execute::passBoundaryViolation`, src/kernel/execute/pass.cpp). It is not asked
/// of a pass whose only rewriting interface is the graph module, because such a pass cannot make
/// a node that carries an access; that theorem is read where a build can afford it -- a shipped
/// build (`NDEBUG`) does not ask, a debug build asks, and a test asks through
/// `setCommitChecksEnabled` -- and the two paths read one cell so they cannot drift.
///
/// This cell is the pass boundary's answer and not the commit's: the commit checks are asked
/// by what the draft added (`commitAddsAccess`), in every build. A cell
/// that decided both would be one setting with two meanings, because the tier of the commit is a
/// fact about the draft and not a build's answer.
bool commitChecksEnabled();
void setCommitChecksEnabled(bool enabled);

} // namespace camel::runtime