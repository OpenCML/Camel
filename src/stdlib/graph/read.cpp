// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The read operators of the graph module. They read the frozen graphs of a Program directly and
 * are pure: a Program never changes.
 */

#include "read.h"
#include "camel/facts/arrangeable.h"
#include "facts.h"

#include "camel/passes/opt/constant_bytes.h"

#include "camel/graph/nodekind.h"
#include "handle.h"
#include "regionkind.h"
#include "resolve.h"
#include "txn.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/runtime.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "camel/ops/operator_record.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::core::OperatorTable;
using camel::runtime::DraftNodeHeader;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::GCRegion;
using camel::runtime::GraphId;
using camel::runtime::kInvalidGraphId;
using camel::runtime::kInvalidNodeRef;
using camel::runtime::Program;

namespace camel::graphmod {

/// Whether `constant` reads values of this type: the scalars and the string, whose slot is the
/// value (or a reference the graph keeps alive).
bool constantType(const Type *type) {
    switch (type->code()) {
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::String:
        return true;
    default:
        return false;
    }
}

namespace {

namespace mm  = camel::core::mm;
namespace err = camel::core::error;

// ---- the arguments ----
//
// `graphOf`, `nodeOfFrozen`, `nodeOf`, `NodeView` and `viewOf` are in resolve.h: the fact operators
// of this module resolve the same handles, and one resolution is what keeps a draft node from
// being read as a published one in one file and correctly in the other.

Handle *graphHandle(const ::Function *function, const Program *closure, GraphId graph) {
    return Handle::create(HandleKind::Graph, function, closure, graph, 0, nullptr, mm::autoSpace());
}

Handle *
nodeHandle(const ::Function *function, const Program *closure, GraphId graph, uint32_t node) {
    return Handle::create(
        HandleKind::Node,
        function,
        closure,
        graph,
        node,
        nullptr,
        mm::autoSpace());
}

/// The handle of a node read from `from`: the same draft when `from` names one, otherwise the
/// same function value and closure and graph. A draft is named by the transaction that owns it,
/// and the value that holds the session is carried along, so an edit reaches the draft through
/// the node it is given.
Handle *nodeHandle(const Handle *from, gc_node_ref_t node) {
    if (const auto *transaction = from->transaction()) {
        return Handle::createInTransaction(*transaction, node, from->draft(), mm::autoSpace());
    }
    return Handle::create(
        HandleKind::Node,
        from->function(),
        from->closure(),
        from->graph(),
        node,
        nullptr,
        mm::autoSpace());
}

/// An array of the handles in `items`, of the array type of `kind`. The array adds its own hold
/// on each element, so the hold the making of each handle left is given back here: the answer is
/// the array, and the handles are counted by the array alone (values-memory: a container's write
/// adds one, the maker's one is handed back).
slot_t handleArray(HandleKind kind, const std::vector<Handle *> &items) {
    ArrayType *arrayType = ArrayType::create(HandleType::get(kind));
    Array *array         = Array::create(mm::autoSpace(), items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        array->set<Object *>(i, items[i], arrayType);
        items[i]->releaseCount();
    }
    return toSlot(array);
}

slot_t stringSlot(std::string_view text) {
    return toSlot(String::from(std::string(text), mm::autoSpace()));
}

/// An array of the strings in `items`, of the string array type. As in `handleArray`, the array's
/// hold is the one the answer keeps and the maker's hold on each string is given back.
slot_t stringArraySlot(const std::vector<std::string> &items) {
    static const ArrayType *arrayType = ArrayType::create(Type::String());
    Array *array                      = Array::create(mm::autoSpace(), items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        String *text = String::from(std::string(items[i]), mm::autoSpace());
        array->set<slot_t>(i, toSlot(text), arrayType);
        text->releaseCount();
    }
    return toSlot(array);
}
/// The result type `T?` for a handle type or a scalar.
TupleType *nullableOf(Type *payload) { return TupleType::nullable(payload); }

// ---- a function ----

// ---- a graph ----

/// The canonical numbering of one Program, solved once and remembered: `nodes` asks for a whole
/// graph's order and `id` asks for one node's number, and a pass asks for a number once per node
/// (a sweep that compares every pair asks for it n^2 times), so the solve cannot be repeated per
/// call. Keyed by the Program's root graph and that graph's revision, the way `is_written_slot`
/// below keys its copy: a Program is an immutable snapshot, and a rewrite publishes a new one whose
/// graphs are new versions.
class CanonicalSolve {
  public:
    static CanonicalSolve &instance() {
        static CanonicalSolve solve;
        return solve;
    }

    std::shared_ptr<const camel::runtime::CanonicalProgram>
    of(const Program *program, const GCGraph *root) {
        if (program == nullptr || root == nullptr) {
            return nullptr;
        }
        std::lock_guard lock(mutex_);
        const auto found = byRoot_.find(root);
        if (found != byRoot_.end() && found->second.revision == root->revision()) {
            return found->second.solve;
        }
        if (byRoot_.size() > 16) {
            byRoot_.clear();
        }
        auto solve    = std::make_shared<const camel::runtime::CanonicalProgram>(*program, *root);
        byRoot_[root] = Entry{root->revision(), solve};
        return solve;
    }

  private:
    struct Entry {
        uint64_t revision = 0;
        std::shared_ptr<const camel::runtime::CanonicalProgram> solve;
    };
    std::mutex mutex_;
    std::unordered_map<const GCGraph *, Entry> byRoot_;
};

/// The canonical number one node of the graph a handle names carries: the Program's own solve when
/// the Program still has that graph as its root, and a solve rooted at the graph itself when it
/// does not (a program a rewrite published is rooted at the function it rewrote, so this is the
/// ordinary case only for a graph the solve did not reach).
///
/// The number is picked out of the solve the table already holds, not copied out of it: a pass asks
/// for a number once per node per neighbour (`cse` compares every node's every input), so a reading
/// that returned the whole graph's table would copy it n^2 times and turn the pass quadratic on a
/// cost the answer never needed.
uint32_t canonicalNumberOf(const Handle *handle) {
    const Program *program = handle->closure();
    const GCGraph &graph   = graphOf(handle, "graph.id");
    const uint32_t ref     = handle->index();
    const auto pick        = [ref](const std::vector<uint32_t> &numbers) {
        return ref < numbers.size() ? numbers[ref] : camel::runtime::kNoCanonicalNumber;
    };
    if (const auto solve = CanonicalSolve::instance().of(program, program->root());
        solve != nullptr) {
        const std::vector<uint32_t> &numbers = solve->numbers(graph);
        if (!numbers.empty() || graph.nodeCount() == 0) {
            return pick(numbers);
        }
    }
    return pick(camel::runtime::canonicalNodeNumbers(*program, graph));
}

slot_t nameKernel(ArgsView &, ArgsView &norm, Context &) {
    if (norm.type(0)->code() == TypeCode::Function) {
        return stringSlot(graphOfFunction(norm.get<::Function *>(0), "graph.name").name());
    }
    return stringSlot(graphOf(norm.get<Handle *>(0), "graph.name").name());
}

/// The number of nodes of the graph a function value is, asked without making the graph a handle.
slot_t functionSizeKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *function = norm.get<::Function *>(0);
    return toSlot<Int64>(static_cast<Int64>(graphOfFunction(function, "graph.size").nodeCount()));
}

slot_t nodesKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    std::vector<Handle *> items;
    // A draft has no canonical order to give: its places are the order its nodes were made in, and
    // the commit numbers them by the walk a published graph gets. So a draft answers its own nodes
    // in that order -- the order of the slots it holds, removed ones skipped -- and `id` of one of
    // them is what is refused (design principles 10.4).
    if (const auto *transaction = handle->transaction()) {
        // The nodes of a session that is over: refused like every other read of a closed draft,
        // not answered from a graph the commit freed.
        requireOpenDraft(handle, "graph.nodes");
        const auto &draft = transaction->graph();
        for (size_t slot = 0; slot < draft.nodeSlotCount(); ++slot) {
            const auto ref     = static_cast<gc_node_ref_t>(slot);
            const auto *header = draft.header(ref);
            if (!draft.alive(ref) || header == nullptr || header->kind == GCNodeKind::Dead) {
                continue;
            }
            items.push_back(nodeHandle(handle, ref));
        }
        return handleArray(HandleKind::Node, items);
    }
    // The nodes in *canonical* order, not in NodeId order (design principles 10.4): the order the
    // graph's own structure decides, which `src/kernel/runtime/canonical.cpp` already computes for
    // the block naming and for `same_graph`. Two writings that differ only in what the source
    // spelled
    // -- two statements swapped, a variable renamed -- give one order here, so a pass that pairs
    // neighbours in it gives one answer for both.
    for (uint32_t ref : canonicalNodeRefs(handle)) {
        items.push_back(nodeHandle(handle->function(), handle->closure(), handle->graph(), ref));
    }
    return handleArray(HandleKind::Node, items);
}

/// The order the graph a draft was opened on has, answered with nodes of the draft: the canonical
/// order of the *published* graph (design principles 10.4), which the draft's places are a copy of
/// until an edit moves them. This is not the draft's own order -- a draft answers that from
/// `nodes`, and has no canonical order of its own -- it is the order of the program the draft is a
/// draft of, so a node an edit added is not in it and a node an edit removed leaves none to answer:
/// the reading refuses rather than hand a pass half an order to pair neighbours in.
slot_t nodesBeforeEditsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    if (handle->transaction() == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.nodes_before_edits",
            "the graph is a published one, and the order it had before a draft opened is the order "
            "it has: read `nodes`");
    }
    requireOpenDraft(handle, "graph.nodes_before_edits");
    const auto &draft = handle->mutableTransaction()->graph();
    std::vector<Handle *> items;
    for (const uint32_t ref : canonicalNodeRefs(handle)) {
        const auto *header = draft.header(ref);
        if (!draft.alive(ref) || header == nullptr || header->kind == GCNodeKind::Dead) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.nodes_before_edits",
                "the draft no longer has a node the graph it was opened on had, so the order that "
                "graph had is not the order of this draft: an edit removed one of its nodes");
        }
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

/// The parameter ports of the graph, in the order the declaration states them: the nodes the body
/// takes its parameters as (design 15.2's root query, next to `nodes` and `exit`).
slot_t paramsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    std::vector<Handle *> items;
    std::vector<gc_node_ref_t> refs;
    if (const auto *transaction = handle->transaction()) {
        requireOpenDraft(handle, "graph.params");
        const auto &draft = transaction->graph();
        const auto ports  = draft.normPorts();
        refs.assign(ports.begin(), ports.end());
    } else {
        const GCGraph &graph = graphOf(handle, "graph.params");
        const auto ports     = graph.normPorts();
        refs.assign(ports.begin(), ports.end());
    }
    for (const auto ref : refs) {
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

/// The graphs of the draft, `d` included: the function's own graph and every graph it calls, each
/// as a draft of its own, so a node read through one of them is a node an edit changes.
slot_t graphsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    if (handle->transaction() != nullptr) {
        return handleArray(HandleKind::Graph, draftGraphHandles(handle, "graph.graphs"));
    }
    // A published graph answers the graphs it reaches the same way a draft does for a
    // function: its own and every graph it calls, once each, in the order of their ids.
    const Program *program = handle->closure();
    const GCGraph *reached = handle->publishedGraph();
    if (program == nullptr || reached == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.graphs",
            "the graph does not exist");
    }
    auto graphs = camel::runtime::collectReachableGraphs(*program, const_cast<GCGraph *>(reached));
    std::sort(graphs.begin(), graphs.end(), [](const auto *a, const auto *b) {
        return toValue(a->id()) < toValue(b->id());
    });
    std::vector<Handle *> items;
    for (const auto *graph : graphs) {
        items.push_back(graphHandle(handle->function(), program, graph->id()));
    }
    return handleArray(HandleKind::Graph, items);
}

/// The node the graph hands its value out of: the node a graph returns, a port for a function that
/// returns a parameter, the `merge` a body's branches end at. A graph that hands nothing out (a
/// function of `void`) has no node to put anything in the place of, so its exit is `null`; every
/// other graph gives its exit node. A non-`void` graph without an exit node is an invariant the
/// graph builder keeps, not a value a caller can meet, so it stays a fault.
slot_t exitKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    const auto noNode  = [](const std::string &graph) {
        return std::format("the graph '{}' has no exit node", graph);
    };
    // A node that anchors a draft is the same node the published graph anchors, so a draft answers
    // its own exit: the draft's, which the commit publishes. A draft that is over answers with the
    // fault every other read of it gives, not with the graph the commit freed.
    if (const auto *transaction = handle->transaction()) {
        requireOpenDraft(handle, "graph.exit");
        const auto out = transaction->graph().exitNode();
        const auto *declared = transaction->graph().funcType();
        const auto *yield    = declared != nullptr ? declared->exitType() : nullptr;
        if (yield != nullptr && yield->code() == camel::core::type::TypeCode::Void) {
            return NullSlot;
        }
        if (out == kInvalidNodeRef || !transaction->graph().alive(out) || yield == nullptr) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.exit",
                noNode(graphOf(handle, "graph.exit").name()));
        }
        Handle *node        = nodeHandle(handle, out);
        const slot_t answer = makeSomeAt(
            std::source_location::current(),
            toSlot(node),
            TupleType::nullable(HandleType::get(HandleKind::Node)));
        node->releaseCount();
        return answer;
    }
    const GCGraph &graph    = graphOf(handle, "graph.exit");
    const gc_node_ref_t out = graph.exitNodeRef();
    const auto *declared    = graph.funcType();
    const auto *yield       = declared != nullptr ? declared->exitType() : nullptr;
    if (yield != nullptr && yield->code() == camel::core::type::TypeCode::Void) {
        return NullSlot;
    }
    if (out == kInvalidNodeRef || graph.node(out) == nullptr || yield == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.exit",
            noNode(graph.name()));
    }
    Handle *node        = nodeHandle(handle->function(), handle->closure(), handle->graph(), out);
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(node),
        TupleType::nullable(HandleType::get(HandleKind::Node)));
    node->releaseCount();
    return answer;
}

/// The draft a field operator reads: the handle it is handed names a draft (`Draft<F>`, and not the
/// published graph it commits to), and that draft is open. Whether a handle is a draft is the
/// type's own answer (`OtherType::isGraphDraft`, through `isGraphDraftType`), the one question the
/// checker, the graph builder and these field operators ask: a published graph has no field an edit
/// reads.
camel::runtime::GraphTransaction &draftFieldTransaction(ArgsView &norm, const char *site) {
    if (!camel::core::type::isGraphDraftType(norm.type(0))) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the handle is no draft: the exit and the parameter ports are a draft's fields");
    }
    const auto *handle = norm.get<Handle *>(0);
    if (handle->transaction() == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph is a published one, and its fields are a draft's");
    }
    requireOpenDraft(handle, site);
    return *handle->mutableTransaction();
}

/// The draft's exit node as its own field: `d.exit` is a `Node`, not the `Node?` `exit(d)`
/// answers, so a draft that hands nothing out (a function of `void`) faults here instead of
/// answering null. The read is the draft's, as `exit(d)`'s is: a draft that is committed or
/// aborted already faults, and the field belongs to a draft only.
slot_t draftExitKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.draft_exit";
    const auto *handle      = norm.get<Handle *>(0);
    auto &transaction       = draftFieldTransaction(norm, site);
    auto &draft             = transaction.graph();
    const auto *declared    = draft.funcType();
    if (declared == nullptr || declared->exitType() == nullptr ||
        declared->exitType()->code() == camel::core::type::TypeCode::Void) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            std::format(
                "the graph '{}' hands nothing out, so it has no exit node to read",
                graphOf(handle, site).name()));
    }
    const auto out = draft.exitNode();
    if (out == kInvalidNodeRef || !draft.alive(out)) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            std::format("the graph '{}' has no exit node", graphOf(handle, site).name()));
    }
    return toSlot(nodeHandle(handle, out));
}

/// The draft's ordinary parameter ports as its own field: the list `params(d)` answers, read as
/// `d.ports` of a draft only.
slot_t draftPortsKernel(ArgsView &, ArgsView &norm, Context &) {
    static const char *site = "graph.draft_ports";
    const auto *handle      = norm.get<Handle *>(0);
    auto &transaction       = draftFieldTransaction(norm, site);
    const auto ports        = transaction.graph().normPorts();
    std::vector<Handle *> items;
    items.reserve(ports.size());
    for (const auto ref : ports) {
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

// ---- a node ----

slot_t inputsOf(ArgsView &norm, const char *site, int group) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView view = viewOf(handle, site);
    std::vector<gc_node_ref_t> refs;
    const auto take = [&](std::span<const gc_node_ref_t> run) {
        refs.insert(refs.end(), run.begin(), run.end());
    };
    if (view.isDraft()) {
        switch (group) {
        case 0:
            take(view.draft().normInputsOf(view.ref));
            break;
        case 1:
            take(view.draft().withInputsOf(view.ref));
            break;
        case 2:
            for (const auto pred :
                 view.draft().view().predecessors(view.ref, camel::graph::EdgeKind::Sync)) {
                refs.push_back(pred);
            }
            break;
        default:
            for (const auto pred :
                 view.draft().view().predecessors(view.ref, camel::graph::EdgeKind::Order)) {
                refs.push_back(pred);
            }
            break;
        }
    } else {
        const GCGraph &graph = graphOf(handle, site);
        switch (group) {
        case 0:
            take(graph.normInputsOf(handle->index()));
            break;
        case 1:
            take(graph.withInputsOf(handle->index()));
            break;
        case 2:
            for (const auto pred :
                 graph.view().predecessors(handle->index(), camel::graph::EdgeKind::Sync)) {
                refs.push_back(pred);
            }
            break;
        default:
            for (const auto pred :
                 graph.view().predecessors(handle->index(), camel::graph::EdgeKind::Order)) {
                refs.push_back(pred);
            }
            break;
        }
    }
    std::vector<Handle *> items;
    for (auto ref : refs) {
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

slot_t inputsKernel(ArgsView &, ArgsView &norm, Context &) {
    return inputsOf(norm, "graph.inputs", 0);
}
slot_t withInputsKernel(ArgsView &, ArgsView &norm, Context &) {
    return inputsOf(norm, "graph.with_inputs", 1);
}
/// The statements written before the node in the same `sync` block, whose "used" reaches it.
slot_t syncInputsKernel(ArgsView &, ArgsView &norm, Context &) {
    return inputsOf(norm, "graph.sync_inputs", 2);
}
/// The nodes that must run before it when both run, along an edge that carries no "used".
slot_t orderInputsKernel(ArgsView &, ArgsView &norm, Context &) {
    return inputsOf(norm, "graph.order_inputs", 3);
}

/// The nodes that read node `n` as an input of any of the three groups, once each, in NodeId
/// order.
/// The nodes that read the value of node `n` (as an ordinary or a with input), once each, in
/// NodeId order.
slot_t valueUsersKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView view = viewOf(handle, "graph.value_users");
    std::vector<gc_node_ref_t> users;
    if (view.isDraft()) {
        for (auto refs :
             {view.draft().view().users(view.ref, camel::graph::PortGroup::Normal),
              view.draft().view().users(view.ref, camel::graph::PortGroup::Context)}) {
            users.insert(users.end(), refs.begin(), refs.end());
        }
    } else {
        const GCGraph &graph = graphOf(handle, "graph.value_users");
        for (auto refs :
             {graph.view().users(handle->index(), camel::graph::PortGroup::Normal),
              graph.view().users(handle->index(), camel::graph::PortGroup::Context)}) {
            users.insert(users.end(), refs.begin(), refs.end());
        }
    }
    std::sort(users.begin(), users.end());
    users.erase(std::unique(users.begin(), users.end()), users.end());
    std::vector<Handle *> items;
    for (auto ref : users) {
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

/// Whether the node is a constant: a DATA node whose value is a static slot of the graph.
slot_t isConstantKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.is_constant");
    return toSlot<Bool>(node.kind() == GCNodeKind::Data && node.dataIndex() < 0);
}

/// The value a constant keeps in the graph's static area: a DATA node whose `dataIndex` is the
/// negative half of the one field, read from the area its own representation keeps (`isDraft()`),
/// with that area's bound checked. `std::nullopt` for a node that is no constant and for an index
/// its area does not have; what a missing value means is the caller's -- `graph.constant_bytes`
/// answers 0 there and `graph.bit_pattern` null -- so this answers no value, not a fallback one.
std::optional<slot_t> staticSlotOf(const Handle *handle, const NodeView &node, const char *op) {
    if (node.kind() != GCNodeKind::Data || node.dataIndex() >= 0) {
        return std::nullopt;
    }
    const auto index = static_cast<size_t>(-static_cast<int64_t>(node.dataIndex()));
    if (node.isDraft()) {
        const auto slots = node.draft().staticSlots();
        return index < slots.size() ? std::optional<slot_t>(slots[index]) : std::nullopt;
    }
    const GCGraph &graph = graphOf(handle, op);
    return index < graph.staticSlots().size() ? std::optional<slot_t>(graph.staticSlots()[index])
                                              : std::nullopt;
}

/// The bytes a constant node's value occupies: the same measure `std::opt` and `std::cxx::fold`
/// clamp with `constant_budget`, answered here so a Camel pass can ask the same question. A node
/// that is no constant -- or whose value is not in the graph's static values -- occupies nothing:
/// 0.
slot_t constantBytesKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle                  = norm.get<Handle *>(0);
    const NodeView node                 = viewOf(handle, "graph.constant_bytes");
    const camel::core::type::Type *type = node.dataType();
    const std::optional<slot_t> value   = staticSlotOf(handle, node, "graph.constant_bytes");
    if (type == nullptr || !value) {
        return toSlot<Int64>(static_cast<Int64>(0));
    }
    const size_t bytes =
        camel::passes::opt::constantBytesOf(*value, type, std::numeric_limits<size_t>::max());
    return toSlot<Int64>(static_cast<Int64>(bytes));
}
namespace {

/// Whether a graph is recursive: a call in it reaches the graph itself through the graphs its
/// calls name, where `calleeOf(graph, ref)` answers the graph a call node names. The facts of the
/// graph module (`recursive`), used by the inline rule's condition. The walk compares the callees
/// by the id they name, the way it always has: a graph call graph that runs a different version
/// of the start graph is a recursion of the same declaration.
template <typename CalleeOf> bool graphIsRecursiveWith(const GCGraph &graph, CalleeOf &&calleeOf) {
    if (graph.id() == kInvalidGraphId) {
        return false;
    }
    const GraphId start = graph.id();
    std::unordered_set<uint32_t> seen;
    std::function<bool(const GCGraph *)> reachesStart;
    reachesStart = [&](const GCGraph *at) -> bool {
        if (at == nullptr) {
            return false;
        }
        if (at->id() == start) {
            return true;
        }
        if (!seen.insert(camel::runtime::toValue(at->id())).second) {
            return false;
        }
        for (gc_node_ref_t ref = 0; ref < at->nodeCount(); ++ref) {
            const GCNode *node = at->node(ref);
            if (node == nullptr) {
                continue;
            }
            const GCGraph *callee = nullptr;
            if (node->kind == GCNodeKind::Func || node->kind == GCNodeKind::Bind) {
                callee = calleeOf(*at, ref);
            } else if (node->kind == GCNodeKind::Call) {
                const auto with = at->withInputsOf(ref);
                if (!with.empty()) {
                    const GCNode *target = at->node(with[0]);
                    if (target != nullptr &&
                        (target->kind == GCNodeKind::Func || target->kind == GCNodeKind::Bind)) {
                        callee = calleeOf(*at, with[0]);
                    }
                }
            }
            if (callee != nullptr && reachesStart(callee)) {
                return true;
            }
        }
        return false;
    };
    // A direct callee equal to the graph is a self call; every other path asks whether it reaches
    // the start. Walking from the start itself would answer true immediately and say nothing.
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr) {
            continue;
        }
        const GCGraph *callee = nullptr;
        if (node->kind == GCNodeKind::Func || node->kind == GCNodeKind::Bind) {
            callee = calleeOf(graph, ref);
        } else if (node->kind == GCNodeKind::Call) {
            const auto with = graph.withInputsOf(ref);
            if (!with.empty()) {
                const GCNode *target = graph.node(with[0]);
                if (target != nullptr &&
                    (target->kind == GCNodeKind::Func || target->kind == GCNodeKind::Bind)) {
                    callee = calleeOf(graph, with[0]);
                }
            }
        }
        if (callee != nullptr && reachesStart(callee)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool graphIsRecursive(const Program *program, const GCGraph &graph) {
    if (program == nullptr) {
        return false;
    }
    // Every callee is the graph value the program holds for the call: a by-value reference holds
    // its target, and a by-name one is answered by the program's environment table.
    return graphIsRecursiveWith(graph, [&](const GCGraph &at, gc_node_ref_t ref) {
        return program->calleeOf(program->enclosingTable(at), at, ref);
    });
}

/// The same question about a function value, answered from the tables the value carries, with the
/// program its graph belongs to named by `owner` where the caller knows it: a name is resolved the
/// way the value's own calls resolve it.
bool graphIsRecursive(const Function &function, const Program *owner, const GCGraph &graph) {
    return graphIsRecursiveWith(graph, [&](const GCGraph &at, gc_node_ref_t ref) {
        return camel::runtime::calleeOf(function, owner, at, ref);
    });
}

slot_t recursiveGraphKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    return toSlot<Bool>(graphIsRecursive(handle->closure(), graphOf(handle, "graph.recursive")));
}

/// `recursive` of a function value, asked without making the graph a handle.
slot_t recursiveKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const auto *function = norm.get<::Function *>(0);
    const camel::runtime::Program *owner =
        function != nullptr && function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
                  *function->graph(),
                  function->envTable())
            : nullptr;
    return toSlot<Bool>(
        graphIsRecursive(*function, owner, graphOfFunction(function, "graph.recursive")));
}

/// The bit pattern of a scalar float constant, as an integer: `f64` read as its 64 bits, `f32` as
/// its 32, `f16` and `bf16` as their 16. Two constants of one type with one pattern are one value
/// of the graph, whatever their spelling -- `1.0` and `1e0` are one pattern -- while `0.0` and
/// `-0.0` are two, which `==` in Camel cannot tell apart. Null for a node that is no constant,
/// and for a constant that is not a scalar float (a `c64`/`c128`, an array, an `int`): the
/// pattern of a value that does not fit in a slot is not one word, and a caller that needs one
/// has to say which part it means.
slot_t bitPatternKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle      = norm.get<Handle *>(0);
    const NodeView node     = viewOf(handle, "graph.bit_pattern");
    const TupleType *answer = asNullable(norm.resultType());
    ASSERT(answer != nullptr, "bit_pattern answers an int?");
    const camel::core::type::Type *type = node.dataType();
    const std::optional<slot_t> slot    = staticSlotOf(handle, node, "graph.bit_pattern");
    if (type == nullptr || !slot) {
        return NullSlot;
    }
    const camel::core::type::TypeCode code = type->code();
    if (code != camel::core::type::TypeCode::Float64 &&
        code != camel::core::type::TypeCode::Float32 &&
        code != camel::core::type::TypeCode::Float16 &&
        code != camel::core::type::TypeCode::BFloat16) {
        return NullSlot;
    }
    // A slot holds the value itself: `f64` takes the whole word, `f32` its low four bytes and
    // `f16`/`bf16` its low two (camel/core/rtdata/base.h, toSlot).
    slot_t bits = *slot;
    if (code == camel::core::type::TypeCode::Float32) {
        bits &= 0xFFFFFFFFULL;
    } else if (
        code == camel::core::type::TypeCode::Float16 ||
        code == camel::core::type::TypeCode::BFloat16) {
        bits &= 0xFFFFULL;
    }
    return makeSomeAt(
        std::source_location::current(),
        toSlot<Int64>(static_cast<Int64>(bits)),
        nullableOf(answer->payloadType()));
}

slot_t usersKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView view = viewOf(handle, "graph.users");
    std::vector<gc_node_ref_t> users;
    if (view.isDraft()) {
        for (auto refs :
             {view.draft().view().users(view.ref, camel::graph::PortGroup::Normal),
              view.draft().view().users(view.ref, camel::graph::PortGroup::Context)}) {
            users.insert(users.end(), refs.begin(), refs.end());
        }
    } else {
        const GCGraph &graph = graphOf(handle, "graph.users");
        for (auto refs :
             {graph.view().users(handle->index(), camel::graph::PortGroup::Normal),
              graph.view().users(handle->index(), camel::graph::PortGroup::Context)}) {
            users.insert(users.end(), refs.begin(), refs.end());
        }
    }
    std::sort(users.begin(), users.end());
    users.erase(std::unique(users.begin(), users.end()), users.end());
    std::vector<Handle *> items;
    for (auto ref : users) {
        items.push_back(nodeHandle(handle, ref));
    }
    return handleArray(HandleKind::Node, items);
}

/// Whether the node is still in its graph. A node a draft erased is gone from it, and every other
/// question about it is refused (`graph.kind`, `graph.inputs`, `graph.users` all answer "the node
/// is not in its graph"): this is the one question that can be asked about such a node, and the
/// answer is false. A published graph is frozen, so its nodes stand.
slot_t aliveKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    if (handle->transaction() == nullptr) {
        return toSlot<Bool>(true);
    }
    const auto &draft = handle->transaction()->graph();
    return toSlot<Bool>(draft.header(handle->index()) != nullptr && draft.alive(handle->index()));
}

slot_t kindKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.kind");
    const auto tag      = nodeKindTag(node.kind());
    if (!tag) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.kind",
            "the node has no kind a program shows");
    }
    return toSlot(Variant::create(*tag, 0, mm::autoSpace()));
}

/// The operator of an OPER node, null for any other node.
slot_t opKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.op");
    if (node.kind() != GCNodeKind::Oper || !node.hasPayload()) {
        return NullSlot;
    }
    camel::core::OperId oper = camel::core::kNoOper;
    if (node.isDraft()) {
        const auto bytes = node.draft().payloadOf(node.ref);
        if (bytes.size() < sizeof(GCOperBody)) {
            return NullSlot;
        }
        oper = reinterpret_cast<const GCOperBody *>(bytes.data())->oper;
    } else {
        oper = graphOf(handle, "graph.op").nodeBodyAs<GCOperBody>(handle->index())->oper;
    }
    Handle *op = Handle::create(
        HandleKind::Op,
        nullptr,
        nullptr,
        GraphId::Invalid,
        oper,
        nullptr,
        mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(op),
        nullableOf(HandleType::get(HandleKind::Op)));
    op->releaseCount();
    return answer;
}

slot_t opNameKernel(ArgsView &, ArgsView &norm, Context &) {
    return stringSlot(OperatorTable::instance().uri(norm.get<Handle *>(0)->index()));
}

/// The operator an OPER node of a graph or of the draft being rewritten runs, `kNoOper` for
/// every other node.
camel::core::OperId operOf(const NodeView &node, const Handle *handle, const char *site) {
    if (node.kind() != GCNodeKind::Oper || !node.hasPayload()) {
        return camel::core::kNoOper;
    }
    if (node.isDraft()) {
        const auto bytes = node.draft().payloadOf(node.ref);
        if (bytes.size() < sizeof(GCOperBody)) {
            return camel::core::kNoOper;
        }
        return reinterpret_cast<const GCOperBody *>(bytes.data())->oper;
    }
    return graphOf(handle, site).nodeBodyAs<GCOperBody>(handle->index())->oper;
}

/// The ordinary operand types of a node, in input order, for a price formula. The formula reads
/// the shapes from these types through the same core shape fact as `graph.shape_dims`; angle-
/// bracketed (with) arguments are not ordinary operands and are left to the result type.
std::vector<const Type *>
costOperandTypes(const Handle *handle, const NodeView &node, const char *site) {
    std::vector<const Type *> types;
    if (node.isDraft()) {
        const auto &draft = node.draft();
        for (const gc_node_ref_t input : draft.normInputsOf(node.ref)) {
            const DraftNodeHeader *header = draft.header(input);
            if (header != nullptr && header->kind != GCNodeKind::Dead) {
                types.push_back(header->dataType);
            }
        }
    } else {
        const GCGraph &graph = graphOf(handle, site);
        for (const gc_node_ref_t input : graph.normInputsOf(handle->index())) {
            const GCNode *inputNode = graph.containsNodeRef(input) ? graph.node(input) : nullptr;
            if (inputNode != nullptr && inputNode->kind != GCNodeKind::Dead) {
                types.push_back(inputNode->dataType());
            }
        }
    }
    return types;
}

/// How dear one run of the node is: the relative cost its operator states in its record, and 1.0
/// for a node whose operator states nothing or that runs no operator (a datum, a port).
/// The reading is the node's price, not a total of what it reads; the engine sums the prices of
/// the selected nodes once each. It is the reading a cost function makes instead of comparing the
/// operator's name (design principles 11.2, "the cost of an extraction"): the operator's owner says
/// the number once, in the record, and every cost function that reads it agrees on which of two
/// writings is dearer. A record may state the price as a formula over the call's types; the node
/// supplies its ordinary operand types and its result type, in the draft and in a published graph
/// alike.
slot_t relativeCostKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle             = norm.get<Handle *>(0);
    const NodeView node            = viewOf(handle, "graph.relative_cost");
    const camel::core::OperId oper = operOf(node, handle, "graph.relative_cost");
    if (oper == camel::core::kNoOper) {
        return toSlot<Float64>(1.0);
    }
    const camel::ops::Record *record = OperatorTable::instance().recordOf(oper);
    // `1.0` here is *this* reading's policy for an operator that states no cost -- a cost function
    // needs a number and picks one -- and not the record's answer, which is "not stated". The two
    // are kept apart in the record (`Record::relativeCostAt`), so a caller that must know the
    // difference can ask it.
    if (record == nullptr) {
        return toSlot<Float64>(1.0);
    }
    if (!record->relativeCostIsFormula()) {
        return toSlot<Float64>(record->relativeCostStated().value_or(1.0));
    }
    const std::vector<const Type *> operandTypes =
        costOperandTypes(handle, node, "graph.relative_cost");
    const camel::ops::CostInputs inputs{
        .operands = operandTypes,
        .result   = node.dataType(),
    };
    return toSlot<Float64>(record->relativeCostAt(inputs).value_or(1.0));
}

/// Whether the node's operator is pure: it writes nothing, neither state of the program nor
/// anything outside it. The answer is the operator's clause as the fact layer holds it
/// (`core.operatorEffects`; design principles 3.1, 3.3: an effect is a write, and a read is a
/// dependency), which is the statement the compiler's own judgement of a node starts from -- so
/// this query and that judgement are one answer read in one place instead of a purity column of
/// their own.
slot_t isPureKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.is_pure");
    bool pure           = false;
    if (node.kind() == GCNodeKind::Oper && node.hasPayload()) {
        if (handle->transaction() == nullptr) {
            const camel::runtime::GCGraph &graph = graphOf(handle, "graph.is_pure");
            pure = camel::runtime::fact::operatorEffectsOf(ctx.factsStore(), graph, handle->index())
                       .pure();
        } else {
            // A node of a draft: a draft is not a frozen graph, so there is no answer a fact can be
            // kept at, and no node to read a function operand's clause off either. The declaration
            // is what is asked (`declaredEffectsOfOperator`), which is the same reading the walk
            // starts a node from (effects.h) with the operand's half taken conservatively -- never
            // narrower than the answer a frozen graph gives.
            pure = camel::runtime::declaredEffectsOfOperator(operOf(node, handle, "graph.is_pure"))
                       .pure();
        }
    }
    return toSlot<Bool>(pure);
}

/// Whether the node's operator may be computed by a pass itself and its result treated as a
/// value: pure and foldable (`OperatorTable::mayBeRecomputed`). The C++ fold, cse and dce ask
/// this of every node before they evaluate, merge or drop it; a pure operator that must run
/// where the program writes it (a rule's value, a `fact`) answers false.
slot_t mayRecomputeKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.may_be_recomputed");
    if (node.kind() != GCNodeKind::Oper || !node.hasPayload()) {
        return toSlot<Bool>(false);
    }
    const camel::core::OperId oper = operOf(node, handle, "graph.may_be_recomputed");
    return toSlot<Bool>(
        oper != camel::core::kNoOper && OperatorTable::instance().mayBeRecomputed(oper));
}

/// Whether the node's operator hands its result to its holder alone, as storage the program may
/// write (`OperatorTable::freshResult`): `:struct/copy_arr`, the private copy a loop state starts
/// from, is the operator that states it. A pass that put a constant in the place of such a call
/// would give every run of the graph the one value, and the write that follows would carry one
/// run's state into the next (design principles 14.5). The Camel fold asks this of every node it
/// would evaluate, and the C++ fold asks the same fact, so neither knows the operator by name.
slot_t freshResultKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.fresh_result");
    if (node.kind() != GCNodeKind::Oper || !node.hasPayload()) {
        return toSlot<Bool>(false);
    }
    const camel::core::OperId oper = operOf(node, handle, "graph.fresh_result");
    return toSlot<Bool>(
        oper != camel::core::kNoOper && OperatorTable::instance().freshResult(oper));
}

/// Whether running the node can raise a fault where it is written (`nodeMayFault`,
/// camel/graph/graph_placement.h): the fact that decides whether a statement nobody reads may
/// still be dropped. It is asked with the shapes the types state, the way the C++ sweep asks it, so
/// an elementwise operator over fully fixed shapes is one that cannot fail.
slot_t mayFaultKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.may_fault");
    if (node.isDraft()) {
        return toSlot<Bool>(camel::runtime::nodeMayFault(node.draft(), node.ref, true));
    }
    return toSlot<Bool>(
        camel::runtime::nodeMayFault(graphOf(handle, "graph.may_fault"), handle->index()));
}

/// Whether running the node is a run observed for its effect (`nodeRunsForItsEffect`,
/// camel/facts/arrangeable.h), the same answer the C++ sweep reads. The view is the one the
/// node's own representation holds, so a branch, a loop or an each answers by what its regions
/// hold and the two representations cannot answer differently.
slot_t runsForItsEffectKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle             = norm.get<Handle *>(0);
    const NodeView node            = viewOf(handle, "graph.runs_for_its_effect");
    const camel::core::OperId oper = operOf(node, handle, "graph.runs_for_its_effect");
    if (node.isDraft()) {
        return toSlot<Bool>(
            camel::facts::nodeRunsForItsEffect(node.draft().view(), node.ref, oper));
    }
    const GCGraph &graph = graphOf(handle, "graph.runs_for_its_effect");
    return toSlot<Bool>(camel::facts::nodeRunsForItsEffect(graph.view(), handle->index(), oper));
}

/// Whether a pass may arrange the node anywhere -- drop it, move it, merge it with an identical
/// call, or leave it with no order edge after an inline: the four terms of design principles 3.4,
/// which is `core.arrangeable` (`camel/facts/arrangeable.h`) and not a predicate of its own. A pass
/// on either side of the boundary reads this name and the C++ passes read the fact, so the two
/// cannot answer differently.
slot_t mayBeRearrangedKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.may_be_rearranged");
    if (node.isDraft()) {
        return toSlot<Bool>(camel::facts::nodeIsFreelyArrangeable(node.draft(), node.ref));
    }
    return toSlot<Bool>(camel::facts::nodeIsFreelyArrangeable(
        graphOf(handle, "graph.may_be_rearranged"),
        handle->index()));
}

slot_t typeOfKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    Type *type         = viewOf(handle, "graph.type_of").dataType();
    if (type == nullptr) {
        return NullSlot;
    }
    Handle *ref = Handle::create(
        HandleKind::TypeRef,
        nullptr,
        nullptr,
        GraphId::Invalid,
        0,
        type,
        mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(ref),
        nullableOf(HandleType::get(HandleKind::TypeRef)));
    ref->releaseCount();
    return answer;
}

slot_t typeNameKernel(ArgsView &, ArgsView &norm, Context &) {
    return stringSlot(norm.get<Handle *>(0)->typeRef()->toString());
}

/// The graph a CALL node runs: the function value it reads first, which is its first `With` input.
/// A call written by name reads a FUNC node, and a call through a value reads a DATA node holding
/// a static function; both are answered by the entries that already resolve a callee
/// (`GCGraph::calleeIdOf`, `GCGraph::staticFunctionGraphOf`), so this adds no rule of its own. A
/// call whose function value is neither -- a parameter of function type, a closure being filled --
/// names no graph here: which graph runs is decided when the call runs, and
/// `staticFunctionGraphOf` refuses a half-built function for the same reason.
const GCGraph *calledGraphOf(const Program &program, const GCGraph &graph, gc_node_ref_t call) {
    const std::span<const gc_node_ref_t> with = graph.withInputsOf(call);
    if (with.empty()) {
        return nullptr;
    }
    const gc_node_ref_t target = with.front();
    // The view answers both halves of this read -- whether the place is a node of the graph at all
    // (a removed record is not: `contains`) and, when it is, which kind it is -- so the record
    // itself is not read here. The eleven kinds are written out and no `default:` follows: a kind
    // added later is a compile error (`-Wswitch`) rather than a silent "not a callee".
    if (!graph.view().contains(target)) {
        return nullptr;
    }
    switch (graph.view().kindOf(target)) {
    case camel::graph::NodeKind::Func:
        return program.calleeOf(program.enclosingTable(graph), graph, target);
    case camel::graph::NodeKind::Data:
        return graph.staticFunctionGraphOf(target).graph;
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Oper:
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Gate:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
        return nullptr;
    }
    return nullptr;
}

/// The graph a CALL or FUNC node names, null for any other node. A node of the draft being
/// rewritten answers the graph the program has, because the callee of a call the draft holds is a
/// published graph: the draft names it by `GraphId` and the program resolves it (design 15.1 -- the
/// draft is the graph it edits, so a query about one of its nodes is answered from the draft). A
/// CALL node of a draft is not answered: it carries its callee as a function value, and the value's
/// graph is not a record the draft stores.
slot_t calleeKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    if (handle->transaction() != nullptr) {
        const NodeView node = viewOf(handle, "graph.callee");
        if (node.kind() != GCNodeKind::Func) {
            return NullSlot;
        }
        // The draft keeps the callee as a `GraphId`, and the program holds the graph it names: the
        // handle is the published one, so `name(g)` and the other graph reads answer the function
        // the call names. The program is the draft's, not the handle's: a handle that names a
        // transaction keeps no program of its own.
        const Program *program = node.draft().program();
        if (program == nullptr) {
            return NullSlot;
        }
        // The draft answers the graph the call names: its by-name entry through the program's
        // environment table, a by-value entry through the program version the draft was read from.
        const GCGraph *callee = node.draft().calleeGraphOf(handle->index());
        if (callee == nullptr || !program->holds(*callee)) {
            return NullSlot;
        }
        Handle *named       = graphHandle(handle->function(), program, callee->id());
        const slot_t answer = makeSomeAt(
            std::source_location::current(),
            toSlot(named),
            nullableOf(HandleType::get(HandleKind::Graph)));
        named->releaseCount();
        return answer;
    }
    const GCNode &node   = nodeOfFrozen(handle, "graph.callee");
    const GCGraph &graph = graphOf(handle, "graph.callee");
    if (node.kind != GCNodeKind::Call && node.kind != GCNodeKind::Func) {
        return NullSlot;
    }
    const Program *program = handle->closure();
    if (program == nullptr) {
        return NullSlot;
    }
    const GCGraph *callee = nullptr;
    if (node.kind == GCNodeKind::Call) {
        callee = calledGraphOf(*program, graph, handle->index());
    } else {
        callee = program->calleeOf(program->enclosingTable(graph), graph, handle->index());
    }
    if (callee == nullptr || !program->holds(*callee)) {
        return NullSlot;
    }
    Handle *named       = graphHandle(handle->function(), program, callee->id());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(named),
        nullableOf(HandleType::get(HandleKind::Graph)));
    named->releaseCount();
    return answer;
}

/// What the graph of a function asks of its first ordinary sequence parameter: the program fact
/// `core.sequenceUse`, solved for the program the value belongs to, or for the graph alone when no
/// program reaches it. A function the scope does not cover still answers from its own graph.
camel::core::SequenceUse
sequenceUseOfGraph(Context &ctx, const Program *program, const GCGraph &graph) {
    camel::facts::ProgramScope scope;
    if (program != nullptr && program->root() != nullptr) {
        scope = ctx.factsStore().beginProgramScope(*program->root());
    }
    if (scope && scope.covers(graph)) {
        if (const auto use = scope.sequenceUseOf(graph)) {
            return *use;
        }
    }
    camel::facts::ProgramScope own = ctx.factsStore().beginProgramScope(graph);
    if (const auto use = own.sequenceUseOf(graph)) {
        return *use;
    }
    return camel::core::SequenceUse::None;
}

/// What a reader asks of a sequence: the declared question of a body-less operator, or the
/// `core.sequenceUse` fact for a function value and for a call node's callee. `none` for a node
/// that is neither and for a sequence a reader takes whole.
slot_t sequenceUseKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    camel::core::SequenceUse use = camel::core::SequenceUse::None;
    if (norm.type(0)->code() == TypeCode::Function) {
        const auto *function = norm.get<::Function *>(0);
        if (function != nullptr && function->graph() != nullptr) {
            const GCGraph &graph = graphOfFunction(function, "graph.sequence_use");
            const Program *owner =
                camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
                    graph,
                    function->envTable());
            use                  = sequenceUseOfGraph(ctx, owner, graph);
        }
        return stringSlot(camel::core::sequenceUseName(use));
    }
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.sequence_use");
    const auto &table   = camel::core::OperatorTable::instance();
    if (node.kind() == GCNodeKind::Oper) {
        use = table.sequenceUseOf(operOf(node, handle, "graph.sequence_use"));
        return stringSlot(camel::core::sequenceUseName(use));
    }
    if (node.kind() != GCNodeKind::Call && node.kind() != GCNodeKind::Func) {
        return stringSlot(camel::core::sequenceUseName(use));
    }
    if (node.isDraft()) {
        // A draft's function node names its graph by id, held by the draft's program; a call node
        // is not resolved here (the rule engine folds through the operator declarations).
        const Program *program = node.draft().program();
        const GCGraph *callee =
            node.kind() == GCNodeKind::Func ? node.draft().calleeGraphOf(handle->index()) : nullptr;
        if (program != nullptr && callee != nullptr && program->holds(*callee)) {
            use = sequenceUseOfGraph(ctx, program, *callee);
        }
        return stringSlot(camel::core::sequenceUseName(use));
    }
    const Program *program = handle->closure();
    if (program != nullptr && program->root() != nullptr) {
        const GCGraph &graph  = graphOf(handle, "graph.sequence_use");
        const GCGraph *callee = nullptr;
        if (node.kind() == GCNodeKind::Call) {
            callee = calledGraphOf(*program, graph, handle->index());
        } else {
            callee = program->calleeOf(program->enclosingTable(graph), graph, handle->index());
        }
        if (callee != nullptr && program->holds(*callee)) {
            use = sequenceUseOfGraph(ctx, program, *callee);
        }
    }
    return stringSlot(camel::core::sequenceUseName(use));
}

/// Which subscript form the node's operator is: the declared property of the operator
/// (`camel/core/subscript_form.h`), read from its record and not from the operator's name. `index`
/// for `t[i]`, `slice` for `t[a..b:s]`, `range` for `range(a, b, s)`, and `none` for anything else
/// (a node that is no operator, and an operator that stated no form).
slot_t subscriptFormKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.subscript_form");
    if (node.kind() != GCNodeKind::Oper || !node.hasPayload()) {
        return stringSlot("none");
    }
    const auto form = camel::core::OperatorTable::instance().subscriptFormOf(
        operOf(node, handle, "graph.subscript_form"));
    switch (form) {
    case camel::ops::SubscriptForm::Index:
        return stringSlot("index");
    case camel::ops::SubscriptForm::Slice:
        return stringSlot("slice");
    case camel::ops::SubscriptForm::Range:
        return stringSlot("range");
    case camel::ops::SubscriptForm::None:
        break;
    }
    return stringSlot("none");
}

slot_t tagsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.tags");
    // The one query for the facts of a node (camel/core/tags.h): the attributes of a node are its
    // tags.
    const auto facts =
        node.isDraft() ? camel::core::tag::factsOf(node.draft(), node.ref)
                       : camel::core::tag::factsOf(graphOf(handle, "graph.tags"), handle->index());
    std::vector<std::string> tags;
    for (const camel::core::attr::Attr &entry : camel::core::attr::entries(facts.tags)) {
        tags.push_back(camel::core::attr::text(camel::core::attr::single(entry.key, entry.value)));
    }
    return stringArraySlot(tags);
}

// ---- the rules a declaration writes ----

namespace attr = camel::core::attr;

/// Whether a fact's value names a function: a graph reference, or a tuple with one in it. Only a
/// tag whose parameter is a function makes such a value, so this is what tells a rule tag from
/// every other fact (`#strict`, a numeric permission, `#impl(kernel)`).
bool namesAFunction(attr::AttrValueId id) {
    const attr::Value value = attr::value(id);
    if (value.kind == attr::ValueKind::Graph) {
        return true;
    }
    if (value.kind != attr::ValueKind::Tuple) {
        return false;
    }
    for (const attr::AttrValueId item : value.items) {
        if (namesAFunction(item)) {
            return true;
        }
    }
    return false;
}

/// The facts of the declaration the function of this graph is whose value names a function
/// (`#jvp(rule)`, `#transpose(rule)`, `#vjp(rule)`), ordered by the tag's qualified name as
/// attr::entries orders them. The declaration's facts are cold metadata of the graph
/// (GCGraph::declarationFacts): a declaration fact is on no node (`attr::fateOf`), so a pass reads
/// it through the function. A graph that is no declaration, and a declaration that writes none,
/// have none.
std::vector<attr::Attr> ruleFactsOf(const GCGraph &graph) {
    std::vector<attr::Attr> facts;
    for (const attr::Attr &entry : attr::entries(graph.declarationFacts())) {
        if (namesAFunction(entry.value)) {
            facts.push_back(entry);
        }
    }
    return facts;
}

/// The tag a fact belongs to: the fact's attribute key is the tag's own key, and that is how
/// the declaration is found back (the name a program writes, `jvp`, is `Decl::ident`).
const camel::core::tag::Decl *tagOf(const attr::Attr &fact) {
    const auto id = camel::core::tag::findByAttrKey(fact.key);
    return id.has_value() ? camel::core::tag::get(*id) : nullptr;
}

/// The graphs a fact's value names, in the order the tag's arguments were written. A value that is
/// not a graph reference names none.
std::vector<GraphId> graphsOf(attr::AttrValueId id) {
    std::vector<GraphId> graphs;
    const attr::Value value = attr::value(id);
    if (value.kind == attr::ValueKind::Graph) {
        // The value is the graph's id as text (attr::graphRef); a text that is not a number names
        // no graph this program has.
        try {
            graphs.push_back(static_cast<GraphId>(std::stoul(value.text)));
        } catch (const std::exception &) {
        }
    } else if (value.kind == attr::ValueKind::Tuple) {
        for (const attr::AttrValueId item : value.items) {
            for (const GraphId graph : graphsOf(item)) {
                graphs.push_back(graph);
            }
        }
    }
    return graphs;
}

/// The fact a Tag handle names: the entry at the handle's index of its graph's declaration facts.
std::optional<attr::Attr> factOf(const Handle *handle, const char *site) {
    const std::vector<attr::Attr> facts = ruleFactsOf(graphOf(handle, site));
    if (handle->index() >= facts.size()) {
        return std::nullopt;
    }
    return facts[handle->index()];
}

slot_t declarationTagsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    const auto facts   = ruleFactsOf(graphOf(handle, "graph.declaration_tags"));
    std::vector<Handle *> tags;
    for (size_t i = 0; i < facts.size(); ++i) {
        tags.push_back(
            Handle::create(
                HandleKind::Tag,
                handle->function(),
                handle->closure(),
                handle->graph(),
                static_cast<uint32_t>(i),
                nullptr,
                mm::autoSpace()));
    }
    return handleArray(HandleKind::Tag, tags);
}

slot_t declarationTagNamesKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle   = norm.get<Handle *>(0);
    const GCGraph &graph = graphOf(handle, "graph.declaration_tag_names");
    std::vector<std::string> names;
    for (const attr::Attr &entry : attr::entries(graph.declarationFacts())) {
        if (const auto decl = tagOf(entry); decl != nullptr) {
            names.push_back(decl->ident);
        } else {
            names.push_back(std::string(attr::keyName(entry.key)));
        }
    }
    return stringArraySlot(names);
}

slot_t tagNameKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    const auto fact    = factOf(handle, "graph.tag_name");
    if (!fact.has_value()) {
        return stringSlot(std::string_view{});
    }
    if (const auto decl = tagOf(*fact); decl != nullptr) {
        return stringSlot(decl->ident);
    }
    return stringSlot(attr::keyName(fact->key));
}

slot_t tagGraphsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    const auto fact    = factOf(handle, "graph.tag_graphs");
    std::vector<Handle *> graphs;
    if (fact.has_value() && handle->closure() != nullptr) {
        for (const GraphId id : graphsOf(fact->value)) {
            if (handle->closure()->graph(id) != nullptr) {
                graphs.push_back(graphHandle(handle->function(), handle->closure(), id));
            }
        }
    }
    return handleArray(HandleKind::Graph, graphs);
}

/// The rule the declaration of `g` writes for the transformation `name`: `#jvp(rule)` is the rule
/// of forward mode, `#transpose(rule)` the rule of a linear function, `#vjp(rule)` the rule that
/// gives the pullback directly. Null when the declaration writes none, when it writes that tag
/// more than once, and when the tag's argument is not a function.
slot_t ruleOfKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle   = norm.get<Handle *>(0);
    const auto *name     = norm.get<String *>(1);
    const GCGraph &graph = graphOf(handle, "graph.rule_of");
    const std::optional<GraphId> found = graph.declaredRule(name->view());
    if (!found.has_value() || handle->closure() == nullptr ||
        handle->closure()->graph(*found) == nullptr) {
        return NullSlot;
    }
    Handle *rule        = graphHandle(handle->function(), handle->closure(), *found);
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(rule),
        nullableOf(HandleType::get(HandleKind::Graph)));
    rule->releaseCount();
    return answer;
}

/// Whether the node anchors its graph: its exit, output or return node. A rewrite keeps such a
/// node; a transaction does not replace or erase it.
slot_t isAnchorKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.is_anchor");
    const auto ref      = handle->index();
    if (node.isDraft()) {
        const auto &draft = node.draft();
        return toSlot<Bool>(
            ref == draft.exitNode() || ref == draft.outputNode() || ref == draft.returnNode());
    }
    const GCGraph &graph = graphOf(handle, "graph.is_anchor");
    bool anchor =
        ref == graph.exitNodeRef() || ref == graph.outputNodeRef() || ref == graph.returnNodeRef();
    return toSlot<Bool>(anchor);
}

/// The written slots of the graph the handle names: `isWrittenInPlace` for every node at once
/// (`camel/runtime/draft_writes.h#WrittenSlots`), which is the one answer `is_written_slot` and
/// `reads_written_slot` both read. A published graph's answer is computed once and kept while the
/// graph revision is the same; an open draft keeps its own index as it changes
/// (`GraphDraft::writtenSlots`), so a pass that asks once per node per round does not walk the
/// graph once per question.
std::shared_ptr<const camel::runtime::WrittenSlots>
writtenSlotsOf(const Handle *handle, const NodeView &node, const char *site) {
    if (node.isDraft()) {
        // The index keeps the draft's answer; nothing is snapshot here.
        return nullptr;
    }
    static std::mutex mutex;
    static std::map<
        std::pair<const GCGraph *, uint64_t>,
        std::shared_ptr<const camel::runtime::WrittenSlots>>
        cache;
    const GCGraph &graph = graphOf(handle, site);
    std::lock_guard lock(mutex);
    const auto key = std::make_pair(&graph, graph.revision());
    auto found     = cache.find(key);
    if (found == cache.end()) {
        if (cache.size() > 64) {
            cache.clear();
        }
        // The copy is opened by a transaction, which is the only owner a draft has; it is never
        // committed, because the answer is computed from the copy and nothing is handed back.
        const auto copy = camel::runtime::GraphTransaction::decode(*handle->closure(), &graph);
        found =
            cache.emplace(key, std::make_shared<const camel::runtime::WrittenSlots>(*copy)).first;
    }
    return found->second;
}

/// Whether the value `ref` of the graph the handle names may be written in place. A draft answers
/// from the index it keeps (`GraphDraft::writtenSlots`, `draft_writes.h`), so the question costs a
/// lookup; a frozen graph answers from the answer kept for its revision.
bool writtenInPlace(
    const Handle *handle, const NodeView &node, gc_node_ref_t ref, const char *site) {
    if (node.isDraft()) {
        const auto &draft = node.draft();
        return draft.writtenSlots().isWritten(draft, ref);
    }
    return (*writtenSlotsOf(handle, node, site))(ref);
}

/// Whether the value of the node may be written in place: it is passed to a `var` parameter or
/// to an operator that changes its operand, directly or through gates. A rewrite must not treat
/// such a node as one value.
slot_t isWrittenSlotKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.is_written_slot");
    const gc_node_ref_t at = node.isDraft() ? node.ref : handle->index();
    return toSlot<Bool>(writtenInPlace(handle, node, at, "graph.is_written_slot"));
}

/// Whether reading the node twice may read two values: one of its inputs is a value a write may
/// land in. It is what makes two textually equal expressions two values -- `len(xs)`, an in-place
/// update of `xs`, then `len(xs)` again -- and the second read may answer something else.
slot_t readsWrittenSlotKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle     = norm.get<Handle *>(0);
    const NodeView node    = viewOf(handle, "graph.reads_written_slot");
    const GCGraph *frozen = node.isDraft() ? nullptr : &graphOf(handle, "graph.reads_written_slot");
    const gc_node_ref_t at = node.isDraft() ? node.ref : handle->index();
    std::vector<gc_node_ref_t> inputs;
    const auto take = [&](std::span<const gc_node_ref_t> run) {
        inputs.insert(inputs.end(), run.begin(), run.end());
    };
    if (frozen == nullptr) {
        take(node.draft().normInputsOf(at));
        take(node.draft().withInputsOf(at));
    } else {
        take(frozen->normInputsOf(at));
        take(frozen->withInputsOf(at));
    }
    for (const gc_node_ref_t in : inputs) {
        if (writtenInPlace(handle, node, in, "graph.reads_written_slot")) {
            return toSlot<Bool>(true);
        }
    }
    return toSlot<Bool>(false);
}

/// Whether the attributes of two nodes may become one: each attribute's key says whether two nodes
/// that differ in it may be merged and what the one keeps (`attr::merge`,
/// camel/core/node_attrs.h), and nullopt means they must not be. A read, so a plan may ask it
/// before a draft is opened; the merged set is `merge_attributes`'s to write when the sweep
/// replaces one node with the other.
slot_t attributesMergeKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *a       = norm.get<Handle *>(0);
    const auto *b       = norm.get<Handle *>(1);
    const NodeView from = viewOf(a, "graph.attributes_merge");
    const NodeView to   = viewOf(b, "graph.attributes_merge");
    if (from.isDraft() != to.isDraft() || a->graph() != b->graph() ||
        (from.isDraft() && a->transaction() != b->transaction())) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.attributes_merge",
            "the two nodes are not in the same graph");
    }
    const uint32_t left  = from.isDraft()
                               ? from.draft().nodeAttrs(from.ref)
                               : graphOf(a, "graph.attributes_merge").nodeAttrs(a->index());
    const uint32_t right = to.isDraft()
                               ? to.draft().nodeAttrs(to.ref)
                               : graphOf(b, "graph.attributes_merge").nodeAttrs(b->index());
    return toSlot<Bool>(camel::core::attr::merge(left, right).has_value());
}

/// The value a chain of GATEs passes on: a gate orders the value it reads after other nodes and
/// changes nothing else (`camel/runtime/draft.h#ungated`, docs/design/graph-model/model.cn.md 5.2
/// and 5.3), so the value behind a gate is what its first ordinary input carries. A gate is a gate
/// in a draft and in a published graph alike, so both answer through the same walk.
slot_t ungatedKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.ungated");
    if (node.isDraft()) {
        return toSlot(nodeHandle(handle, camel::runtime::ungated(node.draft(), node.ref)));
    }
    const GCGraph &graph = graphOf(handle, "graph.ungated");
    gc_node_ref_t ref    = handle->index();
    while (graph.containsNodeRef(ref)) {
        const auto *frozen = graph.node(ref);
        if (frozen == nullptr || frozen->kind != GCNodeKind::Gate) {
            break;
        }
        const auto inputs = graph.normInputsOf(ref);
        if (inputs.empty() || inputs.front() == ref) {
            break;
        }
        ref = inputs.front();
    }
    return toSlot(nodeHandle(handle->function(), handle->closure(), handle->graph(), ref));
}

/// Whether the second node is computed from the first: a path runs from the first to the second
/// over the edges a value and an order travel (the value edges, and the control and sync edges that
/// order it). The relation is `passes::generic::reaches`'s; the walk here goes up the inputs of the
/// second node because that is the cheap side of a graph a sweep asks about while it keeps the
/// candidate a later node would be merged into -- a sweep keeps the node that was written first, so
/// the second node is the one whose inputs are near. Both answer one relation.
slot_t reachesKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *a       = norm.get<Handle *>(0);
    const auto *b       = norm.get<Handle *>(1);
    const NodeView from = viewOf(a, "graph.reaches");
    const NodeView to   = viewOf(b, "graph.reaches");
    if (from.isDraft() != to.isDraft() || a->graph() != b->graph() ||
        (from.isDraft() && a->transaction() != b->transaction())) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.reaches",
            "the two nodes are not in the same graph");
    }
    const gc_node_ref_t goal = from.isDraft() ? from.ref : a->index();
    const size_t slots       = from.isDraft()
                                   ? from.draft().nodeSlotCount()
                                   : static_cast<size_t>(graphOf(a, "graph.reaches").nodeCount());
    std::vector<bool> seen(slots, false);
    std::vector<gc_node_ref_t> work{to.isDraft() ? to.ref : b->index()};
    while (!work.empty()) {
        const gc_node_ref_t at = work.back();
        work.pop_back();
        if (at == goal) {
            return toSlot<Bool>(true);
        }
        if (at >= seen.size() || seen[at]) {
            continue;
        }
        seen[at] = true;
        if (from.isDraft()) {
            const auto &draft = from.draft();
            draft.forEachDependency(at, [&](gc_node_ref_t in) { work.push_back(in); });
        } else {
            const GCGraph &graph = graphOf(a, "graph.reaches");
            for (auto run : {graph.normInputsOf(at), graph.withInputsOf(at)}) {
                work.insert(work.end(), run.begin(), run.end());
            }
            for (const camel::graph::NodeRef pred :
                 graph.view().predecessors(at, camel::graph::EdgeKind::Sync)) {
                work.push_back(pred);
            }
        }
    }
    return toSlot<Bool>(false);
}

/// The control regions the node lies in, as their ids in ascending order: the arms, loop conditions
/// and loop bodies around it. Two nodes may only be merged when they lie in exactly the same ones,
/// so the survivor runs whenever the replaced node would have -- the key the C++ cse compares
/// (`armRegions`, std/cxx/opt/generic/generic.cpp). An `inline` body, a block and a dead region are
/// not control regions: they do not decide when the node runs.
slot_t controlRegionsKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.control_regions");
    std::vector<uint32_t> ids;
    const auto keepKind = [&](camel::runtime::GCRegionKind kind) {
        return camel::runtime::isControlRegionKind(kind);
    };
    if (node.isDraft()) {
        const auto &draft = node.draft();
        for (uint32_t r = draft.nodeRegion(node.ref); r != 0; r = draft.region(r).parent) {
            if (keepKind(draft.region(r).kind)) {
                ids.push_back(r);
            }
        }
    } else {
        const GCGraph &graph = graphOf(handle, "graph.control_regions");
        for (uint32_t r = graph.nodeRegion(handle->index()); r != 0;) {
            const GCRegion *region = graph.region(r);
            if (region == nullptr) {
                break;
            }
            if (keepKind(region->kind)) {
                ids.push_back(r);
            }
            r = region->parent;
        }
    }
    std::sort(ids.begin(), ids.end());
    auto *arrayType = ArrayType::create(Type::Int64());
    Array *array    = Array::create(mm::autoSpace(), arrayType, ids.size());
    for (size_t i = 0; i < ids.size(); ++i) {
        array->set<Int64>(i, static_cast<Int64>(ids[i]), arrayType);
    }
    return toSlot(array);
}

slot_t originKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle    = norm.get<Handle *>(0);
    const NodeView node   = viewOf(handle, "graph.origin");
    const uint64_t origin = node.isDraft()
                                ? node.draft().nodeOrigin(node.ref)
                                : graphOf(handle, "graph.origin").nodeOrigin(handle->index());
    return toSlot<Int64>(static_cast<int64_t>(origin));
}

/// The value of a node that holds a constant of the type `T` the call names (`constant::<int>(n)`),
/// null for any other node. `T` is the payload of the result type `T?` the call was built with.
slot_t constantKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle      = norm.get<Handle *>(0);
    const NodeView node     = viewOf(handle, "graph.constant");
    const TupleType *answer = asNullable(norm.resultType());
    ASSERT(answer != nullptr, "constant answers a T?");
    Type *wanted     = answer->payloadType();
    const Type *type = node.dataType();
    const auto index = static_cast<int64_t>(-node.dataIndex());
    if (node.kind() != GCNodeKind::Data || type == nullptr || type->code() != wanted->code() ||
        node.dataIndex() >= 0 ||
        !(node.isDraft()
              ? node.draft().normInputsOf(node.ref).empty()
              : graphOf(handle, "graph.constant").normInputsOf(handle->index()).empty()) ||
        !(node.isDraft()
              ? node.draft().withInputsOf(node.ref).empty()
              : graphOf(handle, "graph.constant").withInputsOf(handle->index()).empty())) {
        return NullSlot;
    }
    if (node.isDraft()) {
        const auto slots = node.draft().staticSlots();
        if (static_cast<size_t>(index) >= slots.size()) {
            return NullSlot;
        }
        return makeSomeAt(std::source_location::current(), slots[index], nullableOf(wanted));
    }
    const GCGraph &graph = graphOf(handle, "graph.constant");
    if (static_cast<size_t>(index) >= graph.staticSlots().size()) {
        return NullSlot;
    }
    return makeSomeAt(
        std::source_location::current(),
        graph.staticSlots()[index],
        nullableOf(wanted));
}

// ---- regions ----

/// The region a node is in (the innermost). Every node is in one: region 0 is the body, also in
/// a graph whose region table is empty. A node of the draft answers with a region of the draft:
/// the draft holds the table the published graph had and the regions its edits add, so the answer
/// comes from the draft's own record (a region `inline` made has none in the published graph).
slot_t regionOfKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.region_of");
    if (node.isDraft()) {
        const uint32_t id = node.draftHeader->region;
        if (id >= node.draft().regionCount()) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.region_of",
                "the draft has no such region");
        }
        Handle *region = Handle::createRegionInTransaction(
            *node.transaction,
            handle->draft(),
            id,
            mm::autoSpace());
        return toSlot(region);
    }
    const GCGraph &graph = graphOf(handle, "graph.region_of");
    Handle *region       = Handle::create(
        HandleKind::Region,
        handle->function(),
        handle->closure(),
        handle->graph(),
        graph.nodeRegion(handle->index()),
        nullptr,
        mm::autoSpace());
    return toSlot(region);
}

/// The body of a graph whose region table is empty: the same record the encoder writes for the
/// body of every other graph, made here because that graph has no table to point into.
///
/// What it holds is not a guess. A body region never carries a result -- `setRegionResult` takes
/// only ids above 0, because it is an arm, a part of a loop or an inlined body that yields a value
/// -- and it has no owner, no ports and no parameters. A graph whose table is empty is also one
/// whose body carried no tag: a tag on the body writes the record, and a draft is made with its
/// body, so an empty table means the body says nothing. The body of such a graph is therefore
/// exactly a default `GCRegion`.
///
/// It is returned by value rather than as a shared static: the answer belongs to the graph that
/// was asked about, and a caller that compares two answers must not get one object.
GCRegion bodyRegion() { return GCRegion{}; }

/// The region `handle` names. By value: the body of a graph with no region table is not in that
/// table, so there is nothing to return a reference to.
GCRegion regionOf(const Handle *handle, const char *site) {
    if (const auto *transaction = handle->transaction()) {
        requireOpenDraft(handle, site);
        const auto &draft = transaction->graph();
        if (handle->index() >= draft.regionCount()) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                site,
                "the draft has no such region");
        }
        return draft.region(handle->index());
    }
    const GCGraph &graph = graphOf(handle, site);
    if (handle->index() == 0) {
        return graph.region(0) != nullptr ? *graph.region(0) : bodyRegion();
    }
    const GCRegion *region = graph.region(handle->index());
    if (region == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            site,
            "the graph has no such region");
    }
    return *region;
}

slot_t regionKindKernel(ArgsView &, ArgsView &norm, Context &) {
    const GCRegion &region = regionOf(norm.get<Handle *>(0), "graph.region_kind");
    const auto tag         = regionKindTag(region.kind);
    if (!tag) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.region_kind",
            "the region has no kind a program shows");
    }
    return toSlot(Variant::create(*tag, 0, mm::autoSpace()));
}

/// The region this one is in; null for the body, whose region id is 0.
slot_t regionParentKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<Handle *>(0);
    if (handle->index() == 0) {
        return NullSlot;
    }
    const GCRegion &region = regionOf(handle, "graph.region_parent");
    if (const auto *transaction = handle->transaction()) {
        if (region.parent >= transaction->graph().regionCount()) {
            return NullSlot;
        }
        Handle *parent = Handle::createRegionInTransaction(
            *transaction,
            handle->draft(),
            region.parent,
            mm::autoSpace());
        const slot_t answer = makeSomeAt(
            std::source_location::current(),
            toSlot(parent),
            nullableOf(HandleType::get(HandleKind::Region)));
        parent->releaseCount();
        return answer;
    }
    const GCGraph &graph = graphOf(handle, "graph.region_parent");
    if (graph.region(region.parent) == nullptr) {
        return NullSlot;
    }
    Handle *parent = Handle::create(
        HandleKind::Region,
        handle->function(),
        handle->closure(),
        handle->graph(),
        region.parent,
        nullptr,
        mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(parent),
        nullableOf(HandleType::get(HandleKind::Region)));
    parent->releaseCount();
    return answer;
}

slot_t showKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle  = norm.get<Handle *>(0);
    const NodeView node = viewOf(handle, "graph.show");
    std::string text    = "%" + std::to_string(handle->index()) + " ";
    const auto tag      = nodeKindTag(node.kind());
    text += tag ? nodeKindName(*tag) : "?";
    if (node.kind() == GCNodeKind::Oper && node.hasPayload()) {
        if (node.isDraft()) {
            const auto bytes = node.draft().payloadOf(node.ref);
            if (bytes.size() >= sizeof(GCOperBody)) {
                text +=
                    " " + std::string(reinterpret_cast<const GCOperBody *>(bytes.data())->uri());
            }
        } else {
            text +=
                " " +
                std::string(
                    graphOf(handle, "graph.show").nodeBodyAs<GCOperBody>(handle->index())->uri());
        }
    }
    if (const Type *type = node.dataType()) {
        text += " : " + type->toString();
    }
    return stringSlot(text);
}

// ---- whole graphs as plain data ----

StructType *decodeRegionFactType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("owner", TupleType::nullable(Type::Int64()));
        factory.add("role", Type::String());
        return factory.build();
    }();
    return type;
}

StructType *decodeNodeFactType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("kind", nodeKindType());
        factory.add("op", TupleType::nullable(Type::String()));
        factory.add("value_type", Type::String());
        factory.add("region", Type::Int64());
        factory.add("value", TupleType::nullable(Type::String()));
        factory.add("inputs", ArrayType::create(Type::Int64()));
        factory.add("with_inputs", ArrayType::create(Type::Int64()));
        factory.add("waits", ArrayType::create(Type::Int64()));
        factory.add("order", ArrayType::create(Type::Int64()));
        factory.add("callee", TupleType::nullable(Type::Int64()));
        factory.add("effects", effectsType());
        factory.add("movable", Type::Bool());
        factory.add("may_fault", Type::Bool());
        factory.add("tags", ArrayType::create(Type::String()));
        return factory.build();
    }();
    return type;
}

StructType *decodeGraphFactType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("params", ArrayType::create(Type::Int64()));
        factory.add("exit", TupleType::nullable(Type::Int64()));
        factory.add("regions", ArrayType::create(decodeRegionFactType()));
        factory.add("nodes", ArrayType::create(decodeNodeFactType()));
        return factory.build();
    }();
    return type;
}

StructType *decodeGraphFactsType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("tags", ArrayType::create(Type::String()));
        factory.add("graphs", ArrayType::create(decodeGraphFactType()));
        return factory.build();
    }();
    return type;
}

slot_t intArraySlot(const std::vector<int64_t> &values) {
    static ArrayType *arrayType = ArrayType::create(Type::Int64());
    Array *array                = Array::create(mm::autoSpace(), arrayType, values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        array->set<Int64>(i, static_cast<Int64>(values[i]), arrayType);
    }
    return toSlot(array);
}

void putIntArray(Struct *out, size_t field, StructType *type, const std::vector<int64_t> &values) {
    const slot_t array = intArraySlot(values);
    out->set<slot_t>(field, array, type);
    fromSlot<Array *>(array)->releaseCount();
}

void putStringArray(
    Struct *out, size_t field, StructType *type, const std::vector<std::string> &values) {
    const slot_t array = stringArraySlot(values);
    out->set<slot_t>(field, array, type);
    fromSlot<Array *>(array)->releaseCount();
}

void putString(Struct *out, size_t field, StructType *type, const std::string &value) {
    String *text = String::from(value, mm::autoSpace());
    out->set<slot_t>(field, toSlot(text), type);
    text->releaseCount();
}

void putOptionalInt(Struct *out, size_t field, StructType *type, std::optional<int64_t> value) {
    if (!value) {
        out->set<slot_t>(field, NullSlot, type);
        return;
    }
    const auto *nullable = static_cast<const TupleType *>(type->typeAt(field));
    const slot_t box     = makeSomeAt(
        std::source_location::current(),
        toSlot<Int64>(static_cast<Int64>(*value)),
        nullable);
    out->set<slot_t>(field, box, type);
    fromSlot<::Tuple *>(box)->releaseCount();
}

void putOptionalString(
    Struct *out, size_t field, StructType *type, const std::optional<std::string> &value) {
    if (!value) {
        out->set<slot_t>(field, NullSlot, type);
        return;
    }
    const auto *nullable = static_cast<const TupleType *>(type->typeAt(field));
    String *text         = String::from(*value, mm::autoSpace());
    const slot_t box     = makeSomeAt(std::source_location::current(), toSlot(text), nullable);
    text->releaseCount();
    out->set<slot_t>(field, box, type);
    fromSlot<::Tuple *>(box)->releaseCount();
}

void putNodeKind(Struct *out, size_t field, StructType *type, GCNodeKind kind) {
    const auto tag = nodeKindTag(kind);
    if (!tag) {
        out->set<slot_t>(field, NullSlot, type);
        return;
    }
    Variant *variant = Variant::create(*tag, 0, mm::autoSpace());
    out->set<slot_t>(field, toSlot(variant), type);
    variant->releaseCount();
}

void putEffects(
    Struct *out, size_t field, StructType *type, const camel::runtime::EffectSummary &summary) {
    StructType *effects = effectsType();
    ::Struct *record    = ::Struct::create(effects->size(), mm::autoSpace());
    record->set<bool>(0, summary.external, effects);
    record->set<bool>(1, summary.writesVariables, effects);
    record->set<bool>(2, summary.mayFault, effects);
    record->set<bool>(3, summary.mayNotTerminate, effects);
    out->set<slot_t>(field, toSlot(record), type);
    record->releaseCount();
}

std::vector<int64_t> nodeIndices(
    std::span<const gc_node_ref_t> refs, const std::unordered_map<uint32_t, int64_t> &indices) {
    std::vector<int64_t> answer;
    answer.reserve(refs.size());
    for (const gc_node_ref_t ref : refs) {
        const auto found = indices.find(static_cast<uint32_t>(ref));
        if (found != indices.end()) {
            answer.push_back(found->second);
        }
    }
    return answer;
}

std::vector<std::string> declarationTagsOf(const GCGraph &graph) {
    std::vector<std::string> names;
    for (const attr::Attr &entry : attr::entries(graph.declarationFacts())) {
        if (const auto decl = tagOf(entry); decl != nullptr) {
            names.push_back(decl->ident);
        } else {
            names.push_back(std::string(attr::keyName(entry.key)));
        }
    }
    return names;
}

std::vector<std::string> nodeTagsOf(const GCGraph &graph, gc_node_ref_t ref) {
    std::vector<std::string> tags;
    const auto facts = camel::core::tag::factsOf(graph, ref);
    for (const camel::core::attr::Attr &entry : camel::core::attr::entries(facts.tags)) {
        tags.push_back(camel::core::attr::text(camel::core::attr::single(entry.key, entry.value)));
    }
    return tags;
}

/// The graph of a function and every graph its calls reach, as records. The walk is the
/// function-value used closure: the root and the graphs its calls and function values reach, not
/// every graph a module table names. Every node is read once: its kind, type, operator, edges,
/// region, callee, value and facts all come from that one record. The answer holds no handle, so
/// nothing in it names an identity.
::Struct *describeGraph(
    const ::Function *function, const Program *program, const GCGraph &graph,
    const std::unordered_map<const GCGraph *, int64_t> &graphIndices, Context &ctx) {
    StructType *graphType  = decodeGraphFactType();
    StructType *nodeType   = decodeNodeFactType();
    StructType *regionType = decodeRegionFactType();
    ::Struct *out          = ::Struct::create(graphType->size(), mm::autoSpace());

    Handle *handle = Handle::create(
        HandleKind::Graph,
        function,
        program,
        graph.id(),
        0,
        nullptr,
        mm::autoSpace());
    const std::vector<uint32_t> refs = canonicalNodeRefs(handle);
    handle->releaseCount();
    std::unordered_map<uint32_t, int64_t> indexOf;
    indexOf.reserve(refs.size());
    for (size_t i = 0; i < refs.size(); ++i) {
        indexOf.emplace(refs[i], static_cast<int64_t>(i));
    }

    std::vector<int64_t> params;
    for (const gc_node_ref_t ref : graph.normPorts()) {
        const auto found = indexOf.find(static_cast<uint32_t>(ref));
        if (found != indexOf.end()) {
            params.push_back(found->second);
        }
    }
    putIntArray(out, 0, graphType, params);

    std::optional<int64_t> exitIndex;
    if (const auto *functionType = graph.funcType(); functionType != nullptr) {
        const Type *yield        = functionType->exitType();
        const gc_node_ref_t exit = graph.exitNodeRef();
        if (yield != nullptr && yield->code() != TypeCode::Void && exit != kInvalidNodeRef) {
            const auto found = indexOf.find(static_cast<uint32_t>(exit));
            if (found != indexOf.end()) {
                exitIndex = found->second;
            }
        }
    }
    putOptionalInt(out, 1, graphType, exitIndex);

    // Regions are ordered by their ids (0 is the body); a graph with no region table still has its
    // body, which is the one default record.
    std::vector<std::pair<std::optional<int64_t>, std::string>> regions;
    if (graph.regionCount() == 0) {
        regions.emplace_back(std::nullopt, std::string("Root"));
    } else {
        for (uint32_t id = 0; id < graph.regionCount(); ++id) {
            const GCRegion *region = graph.region(id);
            if (region == nullptr) {
                regions.emplace_back(std::nullopt, std::string("Root"));
                continue;
            }
            std::optional<int64_t> owner;
            if (region->owner != kInvalidNodeRef) {
                const auto found = indexOf.find(static_cast<uint32_t>(region->owner));
                if (found != indexOf.end()) {
                    owner = found->second;
                }
            }
            const auto tag   = regionKindTag(region->kind);
            const char *name = tag ? regionKindName(*tag) : "Root";
            regions.emplace_back(owner, std::string(name != nullptr ? name : "Root"));
        }
    }
    ArrayType *regionArrayType = ArrayType::create(regionType);
    Array *regionArray         = Array::create(mm::autoSpace(), regionArrayType, regions.size());
    for (size_t i = 0; i < regions.size(); ++i) {
        ::Struct *record = ::Struct::create(regionType->size(), mm::autoSpace());
        putOptionalInt(record, 0, regionType, regions[i].first);
        putString(record, 1, regionType, regions[i].second);
        regionArray->set<slot_t>(i, toSlot(record), regionArrayType);
        record->releaseCount();
    }
    out->set<slot_t>(2, toSlot(regionArray), graphType);
    regionArray->releaseCount();

    ArrayType *nodeArrayType = ArrayType::create(nodeType);
    Array *nodeArray         = Array::create(mm::autoSpace(), nodeArrayType, refs.size());
    for (size_t i = 0; i < refs.size(); ++i) {
        const gc_node_ref_t ref = refs[i];
        const GCNode *node      = graph.node(ref);
        ::Struct *fact          = ::Struct::create(nodeType->size(), mm::autoSpace());
        putNodeKind(fact, 0, nodeType, node->kind);

        std::optional<std::string> operatorName;
        if (node->kind == GCNodeKind::Oper && node->hasPayload()) {
            const GCOperBody *body = graph.nodeBodyAs<GCOperBody>(ref);
            operatorName           = std::string(OperatorTable::instance().uri(body->oper));
        }
        putOptionalString(fact, 1, nodeType, operatorName);

        const Type *nodeTypeValue = node->dataType();
        putString(
            fact,
            2,
            nodeType,
            nodeTypeValue != nullptr ? nodeTypeValue->toString() : std::string());

        uint32_t region = graph.nodeRegion(ref);
        if (region >= regions.size()) {
            region = 0;
        }
        fact->set<Int64>(3, static_cast<Int64>(region), nodeType);

        std::optional<std::string> value;
        if (nodeTypeValue != nullptr && constantType(nodeTypeValue) &&
            node->kind == GCNodeKind::Data && node->dataIndex < 0 &&
            graph.normInputsOf(ref).empty() && graph.withInputsOf(ref).empty()) {
            const auto index = static_cast<size_t>(-static_cast<int64_t>(node->dataIndex));
            if (index < graph.staticSlots().size()) {
                std::ostringstream text;
                camel::core::rtdata::printValue(
                    text,
                    graph.staticSlots()[index],
                    const_cast<Type *>(nodeTypeValue));
                value = text.str();
            }
        }
        putOptionalString(fact, 4, nodeType, value);

        putIntArray(fact, 5, nodeType, nodeIndices(graph.normInputsOf(ref), indexOf));
        putIntArray(fact, 6, nodeType, nodeIndices(graph.withInputsOf(ref), indexOf));
        putIntArray(
            fact,
            7,
            nodeType,
            nodeIndices(graph.view().predecessors(ref, camel::graph::EdgeKind::Sync), indexOf));
        putIntArray(
            fact,
            8,
            nodeType,
            nodeIndices(graph.view().predecessors(ref, camel::graph::EdgeKind::Order), indexOf));

        std::optional<int64_t> callee;
        if (node->kind == GCNodeKind::Call || node->kind == GCNodeKind::Func) {
            const GCGraph *called =
                node->kind == GCNodeKind::Call
                    ? calledGraphOf(*program, graph, ref)
                    : program->calleeOf(program->enclosingTable(graph), graph, ref);
            if (called != nullptr) {
                const auto found = graphIndices.find(called);
                if (found != graphIndices.end()) {
                    callee = found->second;
                }
            }
        }
        putOptionalInt(fact, 9, nodeType, callee);

        putEffects(
            fact,
            10,
            nodeType,
            camel::runtime::fact::nodeEffects(ctx.factsStore(), graph, ref));
        fact->set<bool>(11, camel::facts::nodeIsFreelyArrangeable(graph, ref), nodeType);
        fact->set<bool>(12, nodeMayFault(graph, ref), nodeType);
        putStringArray(fact, 13, nodeType, nodeTagsOf(graph, ref));

        nodeArray->set<slot_t>(i, toSlot(fact), nodeArrayType);
        fact->releaseCount();
    }
    out->set<slot_t>(3, toSlot(nodeArray), graphType);
    nodeArray->releaseCount();
    return out;
}

slot_t describeKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const auto *function   = norm.get<::Function *>(0);
    const GCGraph &root    = graphOfFunction(function, "graph.describe");
    const Program *program =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            root,
            function->envTable());
    if (program == nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.describe",
            "the function value is not a graph of a program");
    }
    std::vector<GCGraph *> graphs = camel::runtime::collectUsedGraphs(*function, program);
    if (graphs.empty() || graphs.front() != &root) {
        graphs.erase(std::remove(graphs.begin(), graphs.end(), &root), graphs.end());
        graphs.insert(graphs.begin(), const_cast<GCGraph *>(&root));
    }
    std::unordered_map<const GCGraph *, int64_t> graphIndices;
    graphIndices.reserve(graphs.size());
    for (size_t i = 0; i < graphs.size(); ++i) {
        graphIndices.emplace(graphs[i], static_cast<int64_t>(i));
    }

    StructType *factsType = decodeGraphFactsType();
    ::Struct *facts       = ::Struct::create(factsType->size(), mm::autoSpace());
    putStringArray(facts, 0, factsType, declarationTagsOf(root));

    ArrayType *graphArrayType = ArrayType::create(decodeGraphFactType());
    Array *graphArray         = Array::create(mm::autoSpace(), graphArrayType, graphs.size());
    for (size_t i = 0; i < graphs.size(); ++i) {
        ::Struct *graph = describeGraph(function, program, *graphs[i], graphIndices, ctx);
        graphArray->set<slot_t>(i, toSlot(graph), graphArrayType);
        graph->releaseCount();
    }
    facts->set<slot_t>(1, toSlot(graphArray), factsType);
    graphArray->releaseCount();
    return toSlot(facts);
}

slot_t sameKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const auto *a = norm.get<::Function *>(0);
    const auto *b = norm.get<::Function *>(1);
    if (a == nullptr || b == nullptr || a->graph() == nullptr || b->graph() == nullptr) {
        return toSlot<Bool>(false);
    }
    if (a->graph() != b->graph()) {
        return toSlot<Bool>(false);
    }
    if (a == b) {
        return toSlot<Bool>(true);
    }
    const Program *leftOwner =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            *a->graph(),
            a->envTable());
    const Program *rightOwner =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            *b->graph(),
            b->envTable());
    if (leftOwner != nullptr || rightOwner != nullptr) {
        return toSlot<Bool>(leftOwner != nullptr && leftOwner == rightOwner);
    }
    return toSlot<Bool>(a->envTable() == b->envTable());
}

// ---- the tables ----

// Every read but `constant`: its signature is in stdlib/graph.cml, so the table carries the
// kernel of each name and nothing else.
struct ReadOp {
    const char *name;
    operator_t kernel;
};

const std::vector<ReadOp> &readOps() {
    static const std::vector<ReadOp> ops = {
        {"name", nameKernel},
        {"size", functionSizeKernel},
        {"recursive", recursiveKernel},
        {"describe", describeKernel},
        {"same", sameKernel},
        {"sequence_use", sequenceUseKernel},
        {"subscript_form", subscriptFormKernel},
        {"nodes", nodesKernel},
        {"nodes_before_edits", nodesBeforeEditsKernel},
        {"graphs", graphsKernel},
        {"params", paramsKernel},
        {"exit", exitKernel},
        {"draft_exit", draftExitKernel},
        {"draft_ports", draftPortsKernel},
        {"inputs", inputsKernel},
        {"with_inputs", withInputsKernel},
        {"sync_inputs", syncInputsKernel},
        {"order_inputs", orderInputsKernel},
        {"users", usersKernel},
        {"alive", aliveKernel},
        {"value_users", valueUsersKernel},
        {"is_constant", isConstantKernel},
        {"constant_bytes", constantBytesKernel},
        {"bit_pattern", bitPatternKernel},
        {"kind", kindKernel},
        {"op", opKernel},
        {"op_name", opNameKernel},
        {"is_pure", isPureKernel},
        {"relative_cost", relativeCostKernel},
        {"may_be_recomputed", mayRecomputeKernel},
        {"fresh_result", freshResultKernel},
        {"may_fault", mayFaultKernel},
        {"runs_for_its_effect", runsForItsEffectKernel},
        {"may_be_rearranged", mayBeRearrangedKernel},
        {"type_of", typeOfKernel},
        {"type_name", typeNameKernel},
        {"callee", calleeKernel},
        {"tags", tagsKernel},
        {"declaration_tags", declarationTagsKernel},
        {"declaration_tag_names", declarationTagNamesKernel},
        {"tag_name", tagNameKernel},
        {"tag_graphs", tagGraphsKernel},
        {"rule_of", ruleOfKernel},
        {"is_anchor", isAnchorKernel},
        {"is_written_slot", isWrittenSlotKernel},
        {"reads_written_slot", readsWrittenSlotKernel},
        {"attributes_merge", attributesMergeKernel},
        {"ungated", ungatedKernel},
        {"reaches", reachesKernel},
        {"recursive_graph", recursiveGraphKernel},
        {"control_regions", controlRegionsKernel},
        {"origin", originKernel},
        {"show", showKernel},
        {"region_of", regionOfKernel},
        {"region_kind", regionKindKernel},
        {"region_parent", regionParentKernel},
    };
    return ops;
}

} // namespace

StructType *nodeFactType() { return decodeNodeFactType(); }

uint32_t nodeCanonicalNumber(const Handle *handle) {
    if (handle->transaction() != nullptr) {
        // A node of a draft has no canonical number, and this reading refuses rather than answer
        // the place the node holds in the draft (design principles 10.4). The draft is being
        // edited: that place is the order the nodes were made in while the draft is open, and the
        // commit is what turns it into a graph -- so an answer here would be a number of the right
        // shape that is wrong, which is the one thing a reading of the canonical order exists to
        // replace. A rule condition that wants the draft's own order reads `creation_id` and
        // declares the `spelling` capability, which is what it is doing.
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.id",
            "the node belongs to a draft, and a draft has no canonical number: its nodes' places "
            "are the order they were made in, which the commit replaces. Read `id` after the "
            "commit publishes the program, or read `creation_id` for the draft's own order");
    }
    return canonicalNumberOf(handle);
}

std::vector<uint32_t> canonicalNodeRefs(const Handle *handle) {
    const Program *program = handle->closure();
    const GCGraph &graph   = graphOf(handle, "graph.nodes");
    std::vector<uint32_t> refs;
    const auto take = [&](const std::vector<gc_node_ref_t> &order) {
        refs.reserve(order.size());
        for (gc_node_ref_t ref : order) {
            // A node the walk placed is live by construction; the guard keeps a removed place out
            // of the answer even if a graph is published mid-solve.
            if (graph.containsNodeRef(ref) && graph.node(ref) != nullptr &&
                graph.node(ref)->kind != GCNodeKind::Dead) {
                refs.push_back(ref);
            }
        }
    };
    if (const auto solve = CanonicalSolve::instance().of(program, program->root());
        solve != nullptr) {
        const std::vector<gc_node_ref_t> &order = solve->order(graph);
        if (!order.empty() || graph.nodeCount() == 0) {
            take(order);
            return refs;
        }
    }
    take(camel::runtime::canonicalNodeOrder(*program, graph));
    return refs;
}

const std::unordered_map<std::string, operator_t> &readKernels() {
    static const std::unordered_map<std::string, operator_t> kernels = [] {
        std::unordered_map<std::string, operator_t> out;
        for (const ReadOp &op : readOps()) {
            out.emplace(op.name, op.kernel);
        }
        out.emplace("constant", constantKernel);
        out.emplace("constant_bytes", constantBytesKernel);
        out.emplace("bit_pattern", bitPatternKernel);
        return out;
    }();
    return kernels;
}

} // namespace camel::graphmod
