// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * GraphView: the one read-only face of a graph (docs/internals/graph-store.cn.md: "a frozen graph
 * and the graph being edited are the same read-only view, and every predicate is written once").
 *
 * A frozen graph (`GCGraph`, camel/runtime/graph.h) and the graph a session is editing
 * (`GraphDraft`, camel/runtime/draft.h) each answer this face through an adapter --
 * `FrozenGraphAdapter` (gc_graph_view.h) and `DraftGraphAdapter` (draft_view.h) -- so a reader asks
 * the graph one API instead of learning two. Stage 3 replaces the two representations with one and
 * deletes the adapters and this class together with them.
 *
 * What it is not: a second model of a graph, a place to decide or cache anything, or a way to make
 * a graph say something it does not store. Everything derivable -- liveness, may-fault, whether a
 * node is a macro, whether it is a constant, a node's position in a chain, a branch's join, an
 * aggregate's arity, which slot a value sits in -- is a fact derived from this face and cached by
 * the fact layer (section 4), never a member here. The adapter computes such an answer at the call,
 * or hands back the cache it already keeps; it does not learn a new one.
 *
 * Four readings left this face in the interface review, and each says where it went
 * so that a reader does not look for it here: a macro is read from the record of the callee or of
 * the operator (2.2 keeps macros in the records only), a constant is the node's kind and its
 * inputs, which slot a value sits in belongs to the execution plan (section 13) for the runtime
 * half of the field and to the graph for the static half (`staticIndexOf`), and the static area's
 * slots are not handed out -- a reader asks the DATA node for its value, and asks how many slots
 * the area has (`staticSlotCount`) without the array itself.
 *
 * The vocabulary is nine kinds, four kinds of edge and "which region a node is in" (section 1); the
 * fourth kind is the wait, which is the sync predecessors now that control inputs are gone (the
 * wait paragraph below).
 * Four readings differ from today's graph, and every reader still using the old reading is what the
 * first migration deletes:
 *  - FILL and ACCS are not kinds: they are operators, declared in `lib/std` like any other (plan
 *    2.3). Until the front end and the passes stop building those two node kinds, an adapter folds
 *    each of them into `NodeKind::Oper` -- the graph's shape is already the target's -- and
 *    `operatorOf` answers `kNoOper` for one of them. That answer is the literal one and it is not
 *    the same statement as "this node is not an operator": a FILL or an ACCS carries its own kind
 *    and a place, so no operator identity sits on the node to hand out, and this face answers what
 *    the graph stores and never a name for what it does not (the file comment above). Answering
 *    the operator that replaces one of them instead -- `:op/fill`, `:op/access`, which `lib/std`
 *    does declare -- would also invite reading the kind's body as that operator's record, which
 *    `camel/graph/oper_shape.h` records as a real misread. So the two-step reading is the one a
 * caller writes: `NodeKind::Oper` with a `kNoOper` is one of the two. What a node *does* is
 *    `runtime::shapeOfOperation`, which answers for both forms; this face answers the same question
 *    as `shapeOf` below, so a reader on it asks once instead of taking the two steps itself. A CAST
 *    and a COPY were the other two of the
 *    four; they are stored OPER records now (`operatorOf` answers), so nothing asks twice for them.
 *  - there is no node for the merge of a branch: a PICK owns one region per arm and its value is
 *    the selected arm's result.
 *  - DEAD does not appear: a dead place is a tombstone of the numbering, not a node.
 *  - there is no control-input edge group. "This node belongs to that arm" is said by the region a
 *    node belongs to. "This one runs after that one" is a sync edge (the statement written before
 *    it in its `sync` block, which carries "used") or an order edge (orders two nodes where both
 *    run, and carries no "used"). The control inputs are gone, so a wait is the sync predecessors:
 *    `GCGraph::waitInputsOf` and `GraphDraft::waitInputsOf` answer that list, and this face answers
 *    it as `EdgeKind::Wait`; `predecessors(Sync)` is the same list and `predecessors(Order)` is the
 *    order predecessors (docs/design/evaluation/evaluation.cn.md 2). What the face does answer is
 * the other half of the old reading: a GATE's value is its single data input, so nothing counts
 * "the first input is the value" any more.
 *
 * A fifth one was added by the interface review: a callee is the graph it names, by
 * name (an entry of the environment table) or by value, where the stored graph names it by a
 * `GraphId` (`CalleeRef`).
 *
 * Node numbers: a NodeRef is stable on one version line (section 2), and the adapters answer
 * today's numbers unchanged, so a reader moved onto this face prints the ids it printed before.
 * Gaps are expected, because the hidden kinds leave holes: nothing may index an array by a NodeRef,
 * and the number a *program* sees is the canonical one, not this.
 */

#pragma once

#include "camel/core/loop_kind.h"
#include "camel/core/node_attrs.h"
#include "camel/core/oper_shape.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/slot.h"
#include "camel/core/symbol.h"
#include "camel/core/type/base.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace camel::core::type {

// Declared, not included: this face names a type and hands the pointer the graph stores, and it
// must not make a reader compile the type system to read a node's kind.
class FunctionType;
class TupleType;

} // namespace camel::core::type

namespace camel::graph {

/**
 * The graph, as a value (design principles 2.3: in the process a graph's identity is the value
 * itself, not a number; graph data model 4.4). The frozen graph this stage's programs hold and the
 * graph an editing session is building are its two representations, each version of a graph is one
 * such value, and everything that names a graph -- a callee referred to by value, the anchor of a
 * fact (`kernel/facts`) -- names one of these.
 *
 * Declared here, by the lane that owns the graph, and only declared: this stage has two
 * representations and answers both through the two adapters, so nothing here may name either of
 * them (`GCGraph`, `GraphDraft`). When `Graph` gets members it moves to a header of its own; this
 * is where its name and meaning live until then. A reader that wants to read one asks its owner
 * for a `GraphView` -- the face below is how a graph is read, and the identity is the value.
 */
class Graph;

/// A node of the graph, as the face numbers it. The same integer `gc_node_ref_t` is today; spelled
/// here so that a reader of the view does not include a representation's header to name a node.
/// Replaces `gc_node_ref_t` for readers of the view; `camel/graph/node_kind.h` keeps the name for
/// the two adapters and for the backends, which read the frozen payload directly and are not moved.
using NodeRef = std::uint32_t;

/// "no node": the answer of a query that names none (an absent exit, an absent owner).
inline constexpr NodeRef kNoNode = static_cast<NodeRef>(-1);

/// A region of the graph. Region 0 is the function's own body.
using RegionId = std::uint32_t;

/// "no region": a LOOP with no condition, a node that owns nothing.
inline constexpr RegionId kNoRegion = static_cast<RegionId>(-1);

/**
 * The ten kinds of node (section 1; graph model 3.4.1). Replaces `GCNodeKind` for readers of the
 * view: every `switch` over the seventeen today kinds collapses onto these, and the kinds named
 * in the margin are what it collapses *from*, by the rule in the file comment.
 *
 *   Data, Port                 unchanged: a value, and a port of the graph's own body.
 *   Oper       <- CAST, COPY, FILL, ACCS, OPER
 *   Func, Call, Bind           unchanged.
 *   Pick       <- PICK
 *   Loop                       unchanged.
 *   Each                       a repetition whose rounds have no order against each other.
 *   Gate                       unchanged, but its value is its only data input.
 *
 * Who migrates: every reader of a node's kind -- the graph-faces self-test, the ~37 `switch`es
 * section 1 counts, and the two backends once they read the view instead of the payload.
 */
enum class NodeKind : std::uint8_t {
    Data = 0,
    Port = 1,
    Oper = 2,
    Func = 3,
    Call = 4,
    Bind = 5,
    Pick = 6,
    Loop = 7,
    Gate = 8,
    Each = 9,
    Join = 10,
};

/// The four kinds of edge (section 1; design principles 3.1). One notion asked one way, over the
/// four groups of a node's input run (norm, with, sync, order) and the `DraftEdgeKind`/
/// `DraftEdgeSlot` pair a draft keeps: which group an edge lives in is the adapter's problem. Who
/// migrates: the frozen graph's `orderInputsOf`/`syncInputsOf`/`waitInputsOf` and the draft's five
/// user lists.
enum class EdgeKind : std::uint8_t {
    /// A value consumed by a node -- the same edges `inputs` answers, without the groups.
    Data = 0,
    /// The statement written before this one in one `sync` block. Carries "used".
    Sync = 1,
    /// Orders the two nodes where both run, and carries no "used".
    Order = 2,
    /// The sync predecessors: what makes `ref` run after another node and be used with it. The
    /// control inputs are gone, so this answers the same list as `Sync`; it stays as the reader's
    /// question "does this node wait for that one" (file comment).
    Wait = 3,
};

/// One edge of the graph, as a whole table hands it out: `pred` runs before `user` and is the one
/// the edge starts from. Which end is the "from" is the kind's business -- for a `Data` edge `pred`
/// is the value read and `user` the node reading it -- and the two are the same words every kind
/// uses, so a reader of a table does not learn a second order per kind.
struct Edge {
    NodeRef pred = kNoNode;
    NodeRef user = kNoNode;

    bool operator==(const Edge &) const = default;
};

/// The role of a data port (section 1: a port carries a role; there is one data edge kind).
/// Replaces `PortRole` unchanged, and the first two of the four groups (`inBegin`, `withOff`,
/// `syncOff`, `orderOff`) a node's input run is cut into: `with` is a role here, and the sync and
/// order groups are not ports at all. `Capture` is
/// the third role a port has (interface review): the values a graph's body captured are
/// the graph's own ports, and not a list beside them.
/// Who migrates: `normInputsOf`/`withInputsOf`, every `portRoleOf`, and `closureNodes`.
enum class PortGroup : std::uint8_t {
    /// The ordinary argument of the callee's signature.
    Normal = 0,
    /// The context (`with`) argument.
    Context = 1,
    /// A value the body captured from where its function value was made, in the order it captured
    /// it. Nothing at a call site names a capture -- it is bound from the closure tuple -- and it
    /// is a port of the graph all the same: a reader that walks a graph's ports asks one query
    /// three times instead of two plus a list of its own. The tuple those ports are read out of is
    /// their types.
    Capture = 2,
};

/// What a region is, as far as a reader of the view cares. Replaces `GCRegionKind`: the kinds
/// a structural node *owns* are answered by `regionsOwnedBy`, and `Inline`, `Block` and `Dead` do
/// not appear -- an inlined body is an ordinary region of this graph, a block is a tag set and not
/// a place, and a removed region is a tombstone. Who migrates: `ControlRegions`,
/// `NodeRoleRegistry`, `decidingRegionOf`, `loopRegionOf`, `armRegionOf` and `armCountOf`.
enum class RegionKind : std::uint8_t {
    /// The function's own body (region 0).
    Root = 0,
    /// One arm of a PICK; `RegionRecord::index` is which arm.
    Arm = 1,
    /// The condition of a LOOP.
    LoopCond = 2,
    /// The body of a LOOP.
    LoopBody = 3,
    /// The `if` filter of a LOOP: which rounds run their body and hand out a value.
    LoopFilter = 8,
    /// The body of an EACH: one round of a repetition whose rounds have no order between them.
    EachBody = 4,
    /// The condition of an EACH: which rounds the value keeps (`[e for x in xs if c]`).
    EachCond = 5,
    /// The key of one source of a keyed EACH (`each … by`): the value a round is grouped under.
    EachKey = 9,
    /// Code that came from another function's body, which a splice put in a region of its own
    /// inside the region of the call: it runs with the region around it, and a reader that asks
    /// which block a statement belongs to looks through it (docs/design/evaluation/evaluation.cn.md
    /// 4).
    Inline = 6,
    /// One segment of a JOIN: its `RegionRecord::index` is the segment's position in the join.
    JoinSegment = 7,
};

/**
 * One region, as the graph stores it: what it is, who owns it and what it yields.
 *
 * Replaces `GCRegion` minus the one field that is an answer to another question -- its form ports
 * (a separate query, `regionParameters`). A value, not an interface, because every field here is
 * stored once in the representation and copying six words cannot disagree with itself the way a
 * lazily built flyweight can. The tag set is one of those six: it is an interned id
 * (`attr::AttrSetId`), so handing it out is not a second truth, and a reader that walks a region's
 * parent chain to find the nearest tagged one must see it without a second call per step.
 *
 * A region's ports are its parameters: the state of a loop, the values an arm is given. An arm that
 * only calls another graph is a region holding one FUNC node -- there is no second "subgraph form"
 * of an arm to handle. Who migrates: everything that walks `regionCount()`/`region()` today, and
 * `ControlRegions` first, because it is the one the other three build on.
 */
/// What a region's exit hands out, as the record's own field (`GCRegion::exit`, the same one, not a
/// second copy): one value, or a run whose elements the delivery hands out (`...` where a
/// repetition's body value goes; `docs/design/structures/join.cn.md` rule 1 and section 4).
enum class RegionExit : std::uint8_t {
    Value  = 0,
    Spread = 1,
};

struct RegionRecord {
    RegionKind kind = RegionKind::Root;
    /// Whether the exit yields one value or a run of elements (`GCRegion::exit`).
    RegionExit exit = RegionExit::Value;
    /// The PICK, LOOP or EACH node that owns this region; `kNoNode` for the body.
    NodeRef owner = kNoNode;
    /// Which arm, for `RegionKind::Arm`; 0 otherwise.
    std::uint32_t index = 0;
    /// The region this one sits in; `kNoRegion` for the body, which is in nothing.
    RegionId parent = kNoRegion;
    /// The node whose value the region yields, `kNoNode` when it yields none. Replaces
    /// `GCRegion::result`; it is also the whole of "which arm the PICK hands on".
    NodeRef result = kNoNode;
    /// The tag set of the region (`GCRegion::attrs`; camel/core/node_attrs.h), `attr::kNoAttrs`
    /// when it carries none. The facts a tag written on a function, a block, an arm or a loop body
    /// puts on the region, which is where a pass reads a lexical fact from (`on` is
    /// the one a pass reads today). It is here rather than behind a query because it is a field of
    /// the record the graph stores, and a reader that walks a region's parent chain to find the
    /// nearest tagged one (`tiles/src/placement.cpp`) needs it on the record it already holds.
    camel::core::attr::AttrSetId attrs = camel::core::attr::kNoAttrs;
};

/// What a LOOP is, as values: its form, where its elements come from, and how many values it
/// collects into arrays. Replaces `GCLoopRef` (the frozen payload), `GCLoopBody`, the three
/// `loopKindOf`/`loopIterableFormOf`/`loopCollectionCountOf` accessors and `loopBodyOf`, which are
/// four spellings of one record. Who migrates: `camel/runtime/loop.h` (`LoopView`),
/// `LoopView`, and the loop readers in `lib/transforms` and `modules`.
struct LoopForm {
    camel::core::LoopKind kind                 = camel::core::LoopKind::While;
    camel::core::LoopIterableForm iterableForm = camel::core::LoopIterableForm::Array;
    /// The values the loop collects into arrays each round; 0 for a loop the source wrote.
    std::uint32_t collectionCount = 0;
};

/**
 * The callee a FUNC node names (docs/design/graph-model/model.cn.md 2). A graph refers to
 * another graph only by a call, and there are exactly two ways to write that reference:
 *
 *  - by name, for a top-level function and its generic instances: the entry of the environment
 *    table of the function value the call is made from (2.3: a function value is its graph, its
 *    captured values, and an environment table that binds each name it refers to);
 *  - by value, for everything else -- a lambda, a graph a pass built, a graph the run made.
 *
 * Neither is a number. `GraphId` is the label a debugger and a dump name a graph by (data model
 * 4.4: a graph's identity in the process is the value itself), so it does not say how a call refers
 * to its callee and is not what this face answers. Replaces `calleeIdOf` and the `GCFuncRef`
 * payload a reader decodes to reach it. Both adapters answer either form from what the graph
 * stores: a by-name reference is `Kind::Name` with its interned entry key, a by-value reference is
 * `Kind::Value` with the graph the owner's resolver names. Resolving a name to a graph is the
 * program's `calleeOf`, which owns the environment tables, not the adapter's.
 */
struct CalleeRef {
    /// How the reference names its callee.
    enum class Kind : std::uint8_t {
        /// This node calls nothing: it is not a FUNC node, or it names no callee yet.
        None = 0,
        /// `name`: an entry of the function value's environment table.
        Name = 1,
        /// `graph`: the graph itself.
        Value = 2,
    };

    Kind kind = Kind::None;
    /// `Kind::Name`: the entry's name, interned (`camel/core/symbol.h`); `kEmptySym` otherwise.
    camel::core::SymId name = camel::core::kEmptySym;
    /// `Kind::Value`: the callee itself; nullptr otherwise. A reader that wants to read it asks its
    /// owner for a `GraphView` -- the value is the identity, the view is only how it is read.
    const Graph *graph = nullptr;
};

/// The arguments of an OPER node as its kernel reads them (`GraphView::kernelArgumentsOf`). The
/// shape is declared here, on the face, and `runtime/operator_instance.h` names it again as
/// `camel::runtime::KernelArguments`: one definition, two spellings, so that the answer read off a
/// representation and the answer read off the face cannot order a kernel's arguments differently.
struct KernelArguments {
    /// The ordinary arguments, and the `with` ones after them when the operator declares
    /// `withAfterNorm`.
    std::vector<NodeRef> norm;
    /// The `with` arguments, empty when the operator takes them behind the ordinary ones.
    std::vector<NodeRef> with;
};

/**
 * The graph a reader holds, whatever it is made of. Replaces, together, `GCGraph` and `GraphDraft`
 * as *read* by anything but an adapter.
 *
 * A view is a way of reading a graph, not the graph's identity: the graph is a value (`Graph`
 * above), an adapter is made on demand, and the same graph read through another adapter is still
 * the same graph. So whatever has to name a graph past the call -- a callee referred to by value,
 * the anchor of a fact (`kernel/facts`) -- names the value, and the anchor survives the view.
 *
 * Every method answers what the graph stores. None of them decides anything: a reader that finds
 * `mayFault` here, or a node's macro-ness or constant-ness, is looking in the wrong layer (section
 * 4, and the paragraph above that says where each of the three went).
 *
 * The parameters are a virtual interface on purpose. The readers on it -- the encoder's self-check,
 * `LoopView`, `decidingRegionOf`, `ControlRegions`, `NodeRoleRegistry` --
 * are not inner loops, and there are two representations behind this interface: a seam that costs
 * a virtual call is worth less than a template that would put both representations' types into
 * every reader this interface exists to shrink. When one representation is left, the virtual
 * dispatch goes with the adapters and the predicates stay.
 */
class GraphView {
  public:
    virtual ~GraphView() = default;

    // -- the graph's own facts ---------------------------------------------------------------
    /// The graph's type: its parameters and what it answers. Replaces `GCGraph::funcType`.
    virtual camel::core::type::FunctionType *funcType() const = 0;
    /// The graph's own ports, by group: the parameters of its body, and at `Capture` the values it
    /// captured, in the order it captured them. Replaces `normPorts`, `withPorts` and
    /// `closureNodes`: a capture is not a port at a call site, but it is a port of the graph, and
    /// answering it as one group of the same query is what keeps a reader from learning a second
    /// list. The tuple the captures are read out of is the types of these ports, so `captureType()`
    /// is not a query either (interface review).
    virtual std::vector<NodeRef> ports(PortGroup group) const = 0;
    /// How many of the graph's `with` ports are captures rather than declared parameters: the
    /// capture table the graph keeps beside the ports. Empty zero. A graph whose captures are
    /// closure ports answers zero for this count and names them in `ports(Capture)`.
    virtual std::size_t captureCount() const = 0;
    // The graph's static area is not a query of this face (interface review): a span of
    // raw slots hands a reader the representation of values and makes it index one, which is the
    // execution plan's business and not the graph's content. A constant is asked of the DATA node
    // that stands for it (`constantOf`), and the adapter reads the static area it keeps.
    /// The node the graph's value comes from, `kNoNode` when it has none. Replaces
    /// `exitNodeRef`/`exitRefOf`; a frozen graph stores it, a draft names the node it holds, and
    /// which of the two is a field is the adapter's business and not a reader's.
    virtual NodeRef exit() const = 0;
    /// The value the graph returns, `kNoNode` when it returns none. Unlike `exit`, which names
    /// the node execution leaves through, this is the value of the `return` the graph wrote; a
    /// graph that returns nothing answers none even when its exit node holds a statement's value.
    virtual NodeRef returnValue() const = 0;
    /// The graph's name: the label a debugger, a dump and a diagnostic print, empty when it has
    /// none. Compile and debug metadata, not content -- the same kind of reading as `originOf` --
    /// and not the `GraphId` a callee is stored as (see `CalleeRef`; that one is a number this
    /// face does not answer). A draft answers empty: a draft is not named until it is encoded, and
    /// the name is `encode`'s argument (`runtime/draft.h`), so "empty" is what the draft stores.
    virtual std::string_view name() const = 0;
    /// Whether that name can be traced to one place in the source. The name a declaration wrote,
    /// and an instance name derived from it (`mod::map<Int>` from `map<Int>`), can be; a name the
    /// compiler made up because no source named the code (`__g_7__`), and a name a transform made
    /// by building on such a name, cannot. This is a fact set where the name is set, not a reading
    /// of the name's shape: a source may write `f__g_1__`, and no search of the text can tell that
    /// from `__g_1__`.
    ///
    /// A draft answers true: `name` above is empty until the draft is encoded, and an absent name
    /// is no name the compiler made up. A graph with no name at all (`name` empty) answers true for
    /// the same reason.
    virtual bool nameComesFromSource() const = 0;

    // -- nodes -------------------------------------------------------------------------------
    /// How many node places the numbering has: NodeRefs are `0 .. nodeSlotCount() - 1`, gaps
    /// included. Replaces `nodeCount()` (frozen) and `nodeSlotCount()` (draft), which are the same
    /// number under two names.
    virtual std::uint32_t nodeSlotCount() const = 0;
    /// True when `ref` is a node of this view. Replaces `alive()` plus `containsNodeRef()`/
    /// `containsNode()`; a tombstone and a placeholder are both false here.
    ///
    /// This is **not** the question "can this ref be asked about at all", and the difference is
    /// deliberate: a placeholder and a dead place hold a record and answer false here. A port list
    /// is a fact about the graph's edges. A kind is one of the nine, and `kindOf` still answers for
    /// these places -- with the nearest kind, not with "no kind": a dead place is `Data`. That
    /// answer is not a fact about a node -- nothing in this face reads it as one -- because there
    /// is no tenth kind for a place the vocabulary does not carry. A dead place is where the two
    /// representations part: a frozen graph keeps its record, so its port lists are the graph's
    /// (empty once it has none), while a draft keeps only the number, so `inputs` answers nothing
    /// there. `test::view_ports` pins the port answer node by node against the graph's own.
    virtual bool contains(NodeRef ref) const = 0;

    virtual NodeKind kindOf(NodeRef ref) const = 0;
    /// The kind of the node at `ref`, and `std::nullopt` for a place that holds none: the draft's
    /// placeholder and a removed place are not nodes here (the paragraph above `contains` says so),
    /// and `kindOf` answers the nearest kind for them because there is no tenth kind. A reader that
    /// has to tell such a place from a DATA node asks this once -- asking `contains` and then
    /// `kindOf` is the same lookup made twice -- and the place it answers nothing for is where that
    /// reader's own default belongs.
    virtual std::optional<NodeKind> kindOfNode(NodeRef ref) const = 0;
    /// The node's predecessor in its block's chain (docs/design/graph-model/model.cn.md 5.2), or
    /// `kNoNode` when it has none. Only a non-GATE node records one: a GATE's sync predecessors are
    /// waits. The answer is graph content, not a reading computed from the sync edges, so both
    /// adapters hand back the record they store.
    virtual NodeRef chainPrevOf(NodeRef ref) const = 0;
    /// The type of the node's value, nullptr when it has none. Types are interned, so both adapters
    /// answer the same pointer for the same type.
    virtual const camel::core::type::Type *typeOf(NodeRef ref) const = 0;
    /// The value of a DATA node that is a constant, `std::nullopt` for every other node. Replaces
    /// `staticArea()`: a reader asks the node it already has for its value, and where that value is
    /// kept -- one word of the static area -- stays the representation's, read by the adapter. The
    /// word is a value of the representation the graph and the back ends share (`slot_t`), so a
    /// reader decodes it through the node's `typeOf`.
    virtual std::optional<::slot_t> constantOf(NodeRef ref) const = 0;
    /// The static-area index the node's constant sits at, `std::nullopt` when it has none: not a
    /// node, not a DATA node, or a DATA node on a runtime slot (a non-negative `dataIndex`, which
    /// belongs to the execution plan, section 13). The index is the graph's own content -- the
    /// negative half of the one field -- and the value at it is what `constantOf` answers.
    /// Replaces the three-step read every caller writes out by hand (`dataIndex >= 0`,
    /// `-dataIndex`, `staticSlots()`): today it is written twice, once in each of the two adapters.
    virtual std::optional<std::uint32_t> staticIndexOf(NodeRef ref) const = 0;
    /// How many slots the graph's static area has, so that an index `staticIndexOf` answers can be
    /// told from one the graph does not have: the encoder refuses such an index on a frozen graph
    /// (`graph.cpp`), so a reader that sees one is looking at a draft that broke the invariant.
    /// The array itself is not a query of this face (file comment).
    virtual std::uint32_t staticSlotCount() const = 0;
    // Three more readings are not here (interface review), and a reader that wants one
    // asks where it is derived rather than this face:
    //
    //   isMacro      the record of the callee, or of the operator the node names (macros live
    //                in the records only, so a copy of the answer on a node would be a second
    //                truth).
    //   isConstant   the node's kind and its inputs: a DATA node whose value the graph was given,
    //                which is what `constantOf` answers.
    //   dataIndexOf  the field carries two things and the answer above is only the second: a
    //                negative value is the static area's index, which is the graph's content and
    //                is what `staticIndexOf` answers, and a non-negative one is the runtime slot,
    //                which is the execution plan's (section 13) and stays on the representation
    //                where the back ends read it.
    /// Where the node was written, 0 when unknown. Compile and debug metadata, not content.
    virtual std::uint64_t originOf(NodeRef ref) const = 0;

    // -- the choices a library attached to a node ----------------------------------------------
    /// The tag set the node carries (`GCGraph::nodeAttrs`, `GraphDraft::nodeAttrs`;
    /// camel/core/node_attrs.h), `attr::kNoAttrs` when it carries none. Graph content: a decorator
    /// or a tag written on a scope stamps every node written there, and a rewrite that moves a node
    /// keeps its attributes, so this is the choice the node had where it was written. A pass that
    /// reads a fact (`on`, `train.recompute`, `tensor.kernel`) reads it here and then
    /// decodes it with `attr::valueOf` -- the key is the pass's, the set is the graph's.
    virtual camel::core::attr::AttrSetId attrsOf(NodeRef ref) const = 0;
    /// The numeric permissions the program granted this node
    /// (`GCGraph::nodePermissions`; `sem::PermissionMask`), 0 when it carries none. The other
    /// column a node has: `#reassociate` and its siblings written on a scope, kept per node by the
    /// compiler. A pass that only reports what a node carries reads this; one that decides what it
    /// may do reads `effectivePermissionsOf`.
    virtual camel::core::sem::PermissionMask permissionsOf(NodeRef ref) const = 0;
    /// The permissions in effect on `ref` under `policy`: `permissionsOf` widened by the tags that
    /// grant one, and none at all when `#strict` is among `attrsOf`'s tags (design principles 8.4:
    /// `#strict` revokes every permission, including the policy's default grants). Defined in
    /// `core::tag::permissionsInEffect` and implemented by each adapter over its own two columns,
    /// so that "which permission is in effect" has one definition and `#strict` one meaning.
    virtual camel::core::sem::PermissionMask
    effectivePermissionsOf(NodeRef ref, const camel::core::sem::NumericPolicy &policy) const = 0;

    // -- ports, by group ---------------------------------------------------------------------
    /// The values the node takes in `group`, in port order. Replaces `normInputsOf`/`withInputsOf`.
    virtual std::span<const NodeRef> inputs(NodeRef ref, PortGroup group) const = 0;
    /// The nodes that read the node's value in `group`, in the order the adapter stores them.
    /// Replaces `normUsersOf`/`withUsersOf`/`normOutputsOf`/`withOutputsOf`, four names of one
    /// answer, and the draft's `normUsersOf`/`withUsersOf` beside them.
    virtual std::span<const NodeRef> users(NodeRef ref, PortGroup group) const = 0;

    // -- the edges that are not ports --------------------------------------------------------
    /// The predecessors of `ref` along one kind of edge, in the order the adapter stores them.
    ///
    /// One query for the three kinds, because section 1 makes an edge one notion: a liveness walk
    /// that follows a data port and a sync edge asks the same question twice rather than calling
    /// two APIs. `Sync` is the frozen graph's `syncInputsOf` and the draft's, and it
    /// is also what a node waits for -- the control inputs are gone (file comment), so `Wait`
    /// answers the same list. `Order` is the frozen graph's `orderInputsOf`, the one kind no reader
    /// of the old face could ask for at all.
    ///
    /// A vector, where a port list is a span: a draft keeps its lists in its own tail, so the list
    /// cannot be handed out where it lies.
    virtual std::vector<NodeRef> predecessors(NodeRef ref, EdgeKind kind) const = 0;
    /// The nodes `ref` must run before, along one kind of edge -- the same four kinds read the
    /// other way, and the answer `predecessors` does not give: the readers of this stage walk a
    /// graph forwards, and a scheduler, a chain membership test and "who follows this statement"
    /// all ask for the other end. `successors(ref, Data)` is `users(ref, Normal)` followed by
    /// `users(ref, Context)`; `Sync` and `Order` are the users the two groups name; `Wait` is
    /// the sync users, as `predecessors` answers it (file comment). A vector for the same reason
    /// `predecessors` is one.
    virtual std::vector<NodeRef> successors(NodeRef ref, EdgeKind kind) const = 0;
    /// Every edge of one kind, as (pred, user) pairs, in the order the representation stores them
    /// -- a `sync` block's chain read as one table, and the order edges beside it. Replaces the
    /// walk over every node's group a reader does to learn which nodes any chain reaches
    /// (`tiles/src/graph_regions.cpp`'s `chainMembers`). The kinds whose edges are ports (`Data`)
    /// or a union of two forms (`Wait`) have no stored table; the adapter builds one by walking the
    /// nodes, and the answer is the same list `predecessors` gives for each node, paired with it.
    virtual std::span<const Edge> edges(EdgeKind kind) const = 0;

    // -- regions -----------------------------------------------------------------------------
    /// How many regions the graph has, the body included. Replaces `regionCount`/`regionCountOf`.
    virtual std::uint32_t regionCount() const = 0;
    /// Region `id` as a value; a default record when the graph has no such region. Replaces
    /// `region()` and the `GCRegion` fields a reader picks out of it.
    virtual RegionRecord region(RegionId id) const = 0;
    /// The region's parameters, in port order: the values it is entered with (a loop's state, an
    /// arm's arguments). Replaces `GCGraph::regionPorts` and `GCRegion::portBegin/portCount`.
    virtual std::span<const NodeRef> regionParameters(RegionId id) const = 0;
    /// The nodes directly in the region, in node order. A vector rather than a span because a graph
    /// stores the region *of* a node, not the nodes of a region: an adapter answering a span would
    /// keep a list it does not store.
    virtual std::vector<NodeRef> regionNodes(RegionId id) const = 0;
    /// The innermost region a node is in. Replaces `nodeRegion`/`regionOfNode`; a node that is not
    /// in the graph has no region, and is not answered as being in the body.
    virtual RegionId regionOf(NodeRef ref) const = 0;
    /// True when `ancestor` is `region` itself or a region it sits in. Replaces `isAncestorOf`,
    /// which every reader of `nodeRegion` re-implements.
    virtual bool isAncestorOf(RegionId ancestor, RegionId region) const = 0;
    /// The regions a structural node owns, in order: a PICK's arms, a LOOP's condition then body.
    /// Empty for every other kind. Replaces `loopRegionOf(ref, part)` and the arm/join pairing, and
    /// `armCountOf` is this list's size -- a count is a query, not a second stored field.
    virtual std::vector<RegionId> regionsOwnedBy(NodeRef ref) const = 0;

    // -- a branch and the value it hands on ----------------------------------------------------
    /// The node that carries the value of the branch `pick`: the node a reader of the branch's
    /// value reads, and the one that holds its type. `kNoNode` for a ref that is not a PICK, and
    /// for a branch that has no value node yet.
    virtual NodeRef branchValueOf(NodeRef pick) const = 0;
    /// The PICK that `ref` is, or the PICK whose value `ref` carries; `kNoNode` for any other node.
    virtual NodeRef branchOf(NodeRef ref) const = 0;
    /// True when `ref` is the node that carries the value of a branch.
    virtual bool isBranchValue(NodeRef ref) const = 0;
    /// What each arm of the branch hands on when it is taken, in arm order: the values the branch
    /// chooses among. Empty when `ref` is neither a PICK nor the value node of one. Together with
    /// `branchValueOf`, `branchOf` and `isBranchValue` this is the only way to ask these questions:
    /// a reader does not look at how a branch's value is stored.
    std::span<const NodeRef> armResultsOf(NodeRef ref) const {
        const NodeRef pick = branchOf(ref);
        if (pick == kNoNode) {
            return {};
        }
        // The arms' values follow the selector in a branch's normal inputs.
        const std::span<const NodeRef> normal = inputs(pick, PortGroup::Normal);
        return normal.empty() ? normal : normal.subspan(1);
    }

    // -- the payloads that are typed, not bytes ----------------------------------------------
    /// The callee of a FUNC node, by name or by value; `Kind::None` for another kind, and for a
    /// function that names no callee yet. Replaces `calleeIdOf` and the `GCFuncRef` payload a
    /// reader decodes to reach it -- and `GraphId`, which labels a graph for a debugger and does
    /// not say how a call refers to one. See `CalleeRef`.
    virtual CalleeRef calleeOf(NodeRef ref) const = 0;
    /// The graph a call or Bind node's callee is, as far as the graph itself names it. Both
    /// representations answer a by-value reference: the draft through the program it was decoded
    /// from (`GraphDraft::calleeGraphOf`), the frozen graph from the version its reference table
    /// holds (`GCGraph::calleeGraphOf`). A draft also resolves a by-name reference through its
    /// own program's tables; a frozen graph stores only the name, and the table that turns a name
    /// into a graph is the program's (`CalleeRef` above, `Program::calleeOf`), so a reader that
    /// holds a frozen graph and its program asks this and, when it answers nullptr, asks the
    /// program's table. Unlike `calleeOf`, BIND nodes are answered too -- a Bind's target graph is
    /// a callee as well (`ResourceOwner::callee`, resources.h). nullptr when the node names no
    /// callee, when the graph resolves none, or for a frozen graph whose callee is by name.
    virtual const Graph *calleeGraphOf(NodeRef ref) const = 0;
    /// The operator an OPER node names, `kNoOper` for another kind. Replaces `operUriOf` and the
    /// `GCOperBody` payload; the URI, the traits and the implementation are read from
    /// `camel/core/operator_table.h`, where they are stored once per operator.
    virtual camel::core::OperId operatorOf(NodeRef ref) const = 0;
    /// True when the node holds an operator record: an OPER node whose payload names one.
    /// `NodeKind::Oper` alone is not this answer -- the view folds CAST, COPY, FILL and ACCS into
    /// that kind and they name no operator (file comment) -- so the two-step reading
    /// (`kindOf` then `operatorOf`) is what a caller writes out by hand today; this is that
    /// reading written once. Defined here rather than in an adapter: it is one definition over two
    /// answers the face already gives, and both representations fold the same four kinds.
    bool isOperRecord(NodeRef ref) const {
        return kindOf(ref) == NodeKind::Oper && operatorOf(ref) != camel::core::kNoOper;
    }
    /// Which of the operations the node performs (`camel/core/oper_shape.h`), or `None` for a node
    /// that performs none. The answer a reader needs when what a node *does* is what it must decide
    /// on and `operatorOf` cannot say it: a FILL and an ACCS fold into `NodeKind::Oper` and name no
    /// operator, and a node whose operation is not written down yet answers `None` rather than a
    /// guess. It reads the operator's record for an OPER node, so it is the shape of the operation
    /// and not of the kind -- `runtime::shapeOfOperation` says the same thing to a reader that
    /// holds the representation itself.
    virtual camel::ops::OperShape shapeOf(NodeRef ref) const = 0;
    /// The node's arguments as its kernel reads them: the two port groups, with the `with` ones
    /// moved behind the ordinary ones when the operator declares `withAfterNorm` (`OperatorTraits`,
    /// `camel/core/operator_table.h`) and `with` empty then. A node that is not a stored OPER
    /// record answers its own two groups unchanged. Replaces `runtime::kernelArgumentsOf`, which
    /// needs one of the two representations to answer; the concatenation is the one definition it
    /// and this share (`core::joinKernelArguments`), so the two cannot order a kernel's arguments
    /// differently. Defined here for the same reason as `isOperRecord`.
    KernelArguments kernelArgumentsOf(NodeRef ref) const {
        KernelArguments arguments;
        const std::span<const NodeRef> norm = inputs(ref, PortGroup::Normal);
        arguments.norm.assign(norm.begin(), norm.end());
        const std::span<const NodeRef> with = inputs(ref, PortGroup::Context);
        arguments.with.assign(with.begin(), with.end());
        if (isOperRecord(ref)) {
            camel::core::joinKernelArguments(
                camel::core::OperatorTable::instance().uri(operatorOf(ref)),
                arguments.norm,
                arguments.with);
        }
        return arguments;
    }
    /// The form of a LOOP node; a default `LoopForm` for another kind. Replaces three accessors and
    /// one free function (`loopBodyOf`).
    virtual LoopForm loopFormOf(NodeRef ref) const = 0;

    /// The nodes the view answers, in NodeRef order. Defined here rather than in an adapter: it is
    /// one loop over `contains`, and writing it once is the whole point of the face.
    class NodeRange {
      public:
        class Iterator {
          public:
            Iterator(const GraphView *view, NodeRef ref) : view_(view), ref_(ref) { skip(); }
            NodeRef operator*() const { return ref_; }
            Iterator &operator++() {
                ++ref_;
                skip();
                return *this;
            }
            bool operator!=(const Iterator &other) const { return ref_ != other.ref_; }
            bool operator==(const Iterator &other) const { return ref_ == other.ref_; }

          private:
            void skip() {
                while (view_ != nullptr && ref_ < view_->nodeSlotCount() &&
                       !view_->contains(ref_)) {
                    ++ref_;
                }
            }
            const GraphView *view_ = nullptr;
            NodeRef ref_           = 0;
        };

        explicit NodeRange(const GraphView *view) : view_(view) {}
        Iterator begin() const { return Iterator(view_, 0); }
        Iterator end() const { return Iterator(view_, view_ ? view_->nodeSlotCount() : 0); }

      private:
        const GraphView *view_ = nullptr;
    };

    NodeRange nodes() const { return NodeRange(this); }

    // Additions that arrived after the interface review (item 6): the successors of an edge (the
    // scheduler needs them, where `predecessors` answers the one direction the readers of this
    // stage ask for), the whole table of one edge kind (a chain membership test needs every edge,
    // not one node's), and the two columns a pass reads off a node -- its tag set and its numeric
    // permissions. They are part of the face now; nothing is reserved for them.
    //
    // Additions that have NOT arrived, and the one boundary this face keeps: a payload. A node's
    // payload is the representation's layout (`nodePayloadBytes`, `nodeBodyAs`, the raw
    // `GCNodeKind` a payload is tagged with), and no byte of it leaves this face -- the file
    // comment above says so, and the interface review left it there deliberately. What the face
    // does answer of it is the part that is graph content and not layout: a constant's value and
    // its static-area index (`constantOf`, `staticIndexOf`), how many slots the static area has,
    // and the typed records a payload holds (`calleeOf`, `operatorOf`, `loopFormOf`). A reader that
    // needs the bytes themselves -- a pass that copies a node body into a graph it builds, or a
    // dump that prints a payload field no record above names -- is doing an edit or a rendering of
    // the representation, and belongs to stage 3b's edit primitives or to the representation's own
    // dumpers. Handing the bytes out here would make every reader a reader of the layout, which is
    // the second model of a graph this face exists to prevent.
};

} // namespace camel::graph