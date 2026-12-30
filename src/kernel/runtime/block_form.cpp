// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/block_form.h"

#include "camel/graph/graph_view.h"

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"

#include "fnv.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::runtime {
namespace {

/// How much of the naming work was computed and how much came out of the cache, for
/// blockFormHashWork: a reading, not an input.
uint64_t gGraphHashesComputed = 0;
uint64_t gGraphHashesCached   = 0;

/// One walk of one body. `stack` holds the graphs being hashed, outermost first: a call back into
/// one of them contributes its distance instead of recursing, which is what makes a recursive body
/// finite while still telling two different recursive shapes apart.
class Walker {
  public:
    explicit Walker(const Program &program, bool useCache = true)
        : program_(program), useCache_(useCache) {}

    uint64_t hashGraph(const GCGraph *graph) {
        for (size_t i = 0; i < stack_.size(); ++i) {
            if (stack_[i] == graph) {
                ++cycleHits_;
                Fnv1a h;
                h.str("called-again");
                h.u64(stack_.size() - i);
                return h.h;
            }
        }
        // A graph's form is the same every time it is asked for, so a callee reached from many
        // constants is hashed once. The cache is keyed by the graph and is used only for answers
        // that did not depend on where the walk stood: a graph that reached back into one of its
        // callers answered with a "called-again" marker, and that answer is a fact about the
        // caller, so it is never stored. What is stored is the form a reader would get asking for
        // that graph alone.
        if (useCache_) {
            if (auto cached = formCache_.find(graph); cached != formCache_.end()) {
                ++gGraphHashesCached;
                return cached->second;
            }
        }
        const uint64_t cyclesBefore = cycleHits_;
        ++gGraphHashesComputed;
        Fnv1a h;
        h.str("graph");
        // The function type mangled: the mangling keeps the parameters' types and drops their
        // names. The type function application is not part of the structure, so its identity is
        // hashed beside the mangling.
        h.str(graph->funcType() != nullptr ? graph->funcType()->mangle() : std::string_view{});
        h.str(camel::core::type::functionTypeNominalKey(graph->funcType()));
        h.u64(graph->normPorts().size());
        h.u64(graph->withPorts().size());
        h.u64(static_cast<uint64_t>(graph->returnKind()));
        stack_.push_back(graph);
        regions_.push_back(regionsOf(*graph));
        // The canonical position of each constant that has no text: a counter per graph, advanced
        // by the walk, so the position is the walk's order and not the order the static area
        // allocated in: a constant's identity is its content and its place in the canonical form,
        // and the slot an allocator chose is part of neither.
        dataOrdinals_.push_back(0);
        // Which node is which parameter: the graph's port lists, by position, and each region's
        // form ports, by position in that region. A parameter node's payload is not its identity --
        // two parameters can carry the same payload -- while a position in the signature it belongs
        // to is spelling-free and a name is not. A call inside the body hashes the callee against
        // the callee's own ports, so this map is put back when that walk returns: a node of this
        // graph read after the call is read against this graph's signature.
        std::unordered_map<gc_node_ref_t, uint64_t> outer = std::move(ports_);
        ports_                                            = positionsOf(*graph);
        std::unordered_map<gc_node_ref_t, uint64_t> memo;
        h.u64(hashNode(*graph, graph->exitNodeRef(), memo));
        ports_ = std::move(outer);
        dataOrdinals_.pop_back();
        regions_.pop_back();
        stack_.pop_back();
        if (useCache_ && cycleHits_ == cyclesBefore) {
            formCache_.emplace(graph, h.h);
        }
        return h.h;
    }

    /// Hashes what a function value holds: the canonical form of the callee it names, then each
    /// value it captured, by the rules this walk reads a constant by -- a scalar by its bits, a
    /// value with text by its text, a function by its own callee and captures. Answers false when a
    /// capture's content cannot be read, and the caller then stops claiming the block is comparable
    /// by content.
    bool hashFunctionContent(Fnv1a &h, slot_t bits) {
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(bits);
        if (object == nullptr) {
            h.str("null");
            return true;
        }
        const auto *function = dynamic_cast<const Function *>(object);
        if (function == nullptr) {
            // A function-typed constant whose value is not a function value this walk can read: its
            // content is an identity, and two of them must not be called equal.
            h.str("opaque");
            return false;
        }
        // A closure can reach itself: the capture of a self-recursive function can hold the value
        // being hashed. Each value is read once and a value met again is answered "cycle" -- the
        // content of such a value has no finite form, and a finite stand-in would be a guess.
        for (const void *seen : valueStack_) {
            if (seen == function) {
                h.str("cycle");
                return false;
            }
        }
        valueStack_.push_back(function);
        if (const GCGraph *callee = function->graph()) {
            h.u64(hashGraph(callee));
        } else {
            h.str("no-callee");
        }
        const Tuple *closure                            = function->tuple();
        const camel::core::type::TupleType *closureType = function->closureType();
        h.u64(closure != nullptr ? closure->size() : 0);
        bool comparable = true;
        if (closure != nullptr && closureType != nullptr) {
            const size_t fields = std::min(closure->size(), closureType->size());
            for (size_t i = 0; i < fields; ++i) {
                if (!hashCapture(h, closureType->typeAt(i), closure->slotAt(i))) {
                    comparable = false;
                }
            }
        } else if (closure != nullptr && closure->size() != 0) {
            // A closure with slots and no layout to read them by: the values are there and their
            // types are not, which is a content this walk cannot name.
            h.str("no-closure-type");
            comparable = false;
        }
        valueStack_.pop_back();
        return comparable;
    }

    /// One captured value, read by the same rules a constant at a `Data` node is read by.
    bool hashCapture(Fnv1a &h, const camel::core::type::Type *type, slot_t bits) {
        if (type == nullptr) {
            h.str("no-type");
            return false;
        }
        if (!type->isGCTraced()) {
            // A value that fits in a slot is its bits: the value, not a coordinate.
            h.u64(bits);
            return true;
        }
        if (type->code() == camel::core::type::TypeCode::Function) {
            return hashFunctionContent(h, bits);
        }
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(bits);
        if (object == nullptr) {
            h.str("null");
            return true;
        }
        std::ostringstream text;
        object->print(text, type);
        h.str(text.str());
        return true;
    }

  private:
    /// The regions of one graph being hashed, each roster by the node that owns it, in the order
    /// the region table names them.
    using RegionTable = std::unordered_map<gc_node_ref_t, std::vector<uint32_t>>;

    /// A region is named by what the graph says it is: its kind, its number among the regions of
    /// its owner (an arm's arm number; a loop's condition and body are told apart by kind), and the
    /// signature of its form ports. The order of a roster is structural, so the walk enters a
    /// control node's regions in the same order however the graph was built; a region's own node
    /// list is never read, since that list is in creation order.
    static RegionTable regionsOf(const GCGraph &graph) {
        RegionTable regions;
        for (uint32_t id = 1; id < graph.regionCount(); ++id) {
            const GCRegion *region = graph.region(id);
            if (region == nullptr || region->kind == GCRegionKind::Dead) {
                continue;
            }
            regions[region->owner].push_back(id);
        }
        for (auto &roster : regions) {
            std::sort(
                roster.second.begin(),
                roster.second.end(),
                [&graph](uint32_t one, uint32_t other) {
                    const GCRegion *left  = graph.region(one);
                    const GCRegion *right = graph.region(other);
                    // An arm by its arm number, a loop's condition before the body it guards.
                    return left->kind != right->kind ? left->kind < right->kind
                                                     : left->index < right->index;
                });
        }
        return regions;
    }

    /// The position of every parameter node of `graph`: its own ports, then each region's form
    /// ports in the order that region writes them.
    static std::unordered_map<gc_node_ref_t, uint64_t> positionsOf(const GCGraph &graph) {
        std::unordered_map<gc_node_ref_t, uint64_t> positions;
        uint64_t index = 0;
        for (gc_node_ref_t port : graph.normPorts()) {
            positions.emplace(port, index++);
        }
        for (gc_node_ref_t port : graph.withPorts()) {
            positions.emplace(port, index++);
        }
        for (uint32_t id = 1; id < graph.regionCount(); ++id) {
            const GCRegion *region = graph.region(id);
            if (region == nullptr || region->kind == GCRegionKind::Dead) {
                continue;
            }
            uint64_t position = 0;
            for (gc_node_ref_t port : graph.regionPorts(id)) {
                positions.emplace(port, position++);
            }
        }
        return positions;
    }

    /// The canonical form of one region: what it is, the signature of its form ports, each form
    /// port by its position in the region, and the value the region yields. The statements of a
    /// region are reached through that value -- a region's exit reads the value it hands out and
    /// keeps the writes it must not drop -- so a difference that lives only inside a branch arm or
    /// a loop body is a difference in the hash. A pure computation of the region that nothing reads
    /// is not part of the body's visible structure and is hashed nowhere else either.
    uint64_t hashRegion(
        const GCGraph &graph, uint32_t id, std::unordered_map<gc_node_ref_t, uint64_t> &memo) {
        const GCRegion *region = graph.region(id);
        Fnv1a h;
        h.str("region");
        h.u64(static_cast<uint64_t>(region->kind));
        h.u64(region->index);
        if (region->params != nullptr) {
            h.str(region->params->mangle());
        } else {
            h.str(std::string_view{});
        }
        const std::span<const gc_node_ref_t> formPorts = graph.regionPorts(id);
        h.u64(formPorts.size());
        for (gc_node_ref_t port : formPorts) {
            h.u64(hashNode(graph, port, memo));
        }
        if (region->result != kInvalidNodeRef) {
            h.u64(hashNode(graph, region->result, memo));
        }
        return h.h;
    }

    /// The canonical form of one node: what it is, then the canonical forms of what it takes, in
    /// the order its ports are written, then its regions. Memoised within one graph, since a node
    /// reached twice is one node -- the memo is a walk of this hash and never enters the value.
    uint64_t hashNode(
        const GCGraph &graph, gc_node_ref_t ref,
        std::unordered_map<gc_node_ref_t, uint64_t> &memo) {
        if (const auto found = memo.find(ref); found != memo.end()) {
            return found->second;
        }
        const GCNode *node = graph.node(ref);
        if (node == nullptr) {
            return 0;
        }
        Fnv1a h;
        h.str("node");
        h.u64(static_cast<uint64_t>(node->kind));
        h.u64(node->flags);
        h.str(node->dataType() != nullptr ? node->dataType()->mangle() : std::string_view{});
        h.u64(graph.nodePermissions(ref));
        if (const uint32_t attrs = graph.nodeAttrs(ref); attrs != 0) {
            h.str("attrs:" + camel::core::attr::identityText(attrs));
        }
        // A port node is a parameter, whatever kind the builder gave it: its identity is its
        // position in the signature it belongs to. Its payload does not say which parameter it is
        // (two parameters of one body can carry the same payload), and a name would be spelling.
        if (const auto port = ports_.find(ref); port != ports_.end()) {
            h.str("param");
            h.u64(port->second);
            memo.emplace(ref, h.h);
            return h.h;
        }
        // `viewKindOf(Dead)` answers `Data`: a place the graph removed holds no kind in the view,
        // so it is turned away here rather than read as a constant by the `Data` arm below.
        if (graph.view().contains(ref)) {
            switch (graph.view().kindOf(ref)) {
            case camel::graph::NodeKind::Oper: {
                const camel::core::OperId oper = graph.nodeBodyAs<GCOperBody>(ref)->oper;
                const auto &table              = camel::core::OperatorTable::instance();
                h.str(table.uri(oper));
                const std::optional<camel::core::OperatorTraits> traits = table.find(oper);
                h.u64(camel::core::operatorTraitBits(traits));
                break;
            }
            case camel::graph::NodeKind::Bind:
                // The target graph is named by an id of the program, which is not part of a block's
                // content; the number of captures is.
                h.u64(graph.withInputsOf(ref).size());
                break;
            case camel::graph::NodeKind::Data: {
                if (node->dataIndex < 0 && graph.staticArea() != nullptr) {
                    const camel::core::type::Type *type = node->dataType();
                    // The bits of the slot, read as the value: for a constant the static area holds
                    // the value itself, and this reads it, it does not name where it was put.
                    const slot_t bits = graph.staticArea()->get<slot_t>(size_t(-node->dataIndex));
                    if (type != nullptr && type->isGCTraced() &&
                        type->code() == camel::core::type::TypeCode::Function) {
                        // A constant that is a function value has no text, so its content is read
                        // as what it holds: the canonical form of the callee, and then its
                        // captures, each by the rules this walk reads a constant by -- a block's
                        // identity is its content and its place in the canonical form, and the
                        // captures are part of what a function value is.
                        h.str("function");
                        const bool comparable = hashFunctionContent(h, bits);
                        // Where in the canonical walk this constant sits: a constant's identity is
                        // the structure's, and a position in the walk the structure fixes is part
                        // of it, while the slot it was allocated in is not.
                        h.u64(static_cast<uint64_t>(dataOrdinals_.back()++));
                        if (!comparable) {
                            // Content that cannot be read -- a capture that is an identity, or a
                            // closure that reaches itself -- is not compared with anything: the
                            // name keeps the position and says so, so two such blocks are never
                            // merged on a claim that their contents are equal. That is what "not in
                            // the content dedup" means here, and it is a decision, not a fallback:
                            // a wrong merge is worse than a missed one.
                            h.str("not-comparable");
                        }
                    } else if (type != nullptr && type->isGCTraced()) {
                        if (auto *object =
                                camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(
                                    bits)) {
                            std::ostringstream text;
                            object->print(text, type);
                            h.str(text.str());
                        } else {
                            h.str("null");
                        }
                    } else {
                        h.u64(static_cast<uint64_t>(bits));
                    }
                }
                break;
            }
            case camel::graph::NodeKind::Func:
            case camel::graph::NodeKind::Call: {
                if (GCGraph *callee =
                        program_.calleeOf(program_.enclosingTable(graph), graph, ref)) {
                    // By the callee's form and never by its name: a function's name is spelling.
                    h.u64(hashGraph(callee));
                }
                break;
            }
            case camel::graph::NodeKind::Loop: {
                // All three fields of the payload are the loop: its form, where its elements come
                // from, and how many values it collects. Its body and condition are regions of this
                // graph and their nodes are hashed with it; these three are the loop's own bytes,
                // and leaving two of them out is half a fingerprint.
                const auto *body = graph.nodeBodyAs<GCLoopRef>(ref);
                h.u64(static_cast<uint64_t>(body->kind));
                h.u64(static_cast<uint64_t>(body->iterableForm));
                h.u64(body->collectionCount);
                break;
            }
            case camel::graph::NodeKind::Pick:
                h.u64(graph.nodeBodyAs<GCPickBody>(ref)->armCount);
                break;
            default:
                break;
            }
        }
        memo.emplace(ref, 0);
        std::vector<gc_node_ref_t> children;
        for (gc_node_ref_t in : graph.normInputsOf(ref)) {
            children.push_back(in);
        }
        for (gc_node_ref_t in : graph.withInputsOf(ref)) {
            children.push_back(in);
        }
        h.u64(children.size());
        for (gc_node_ref_t child : children) {
            h.u64(hashNode(graph, child, memo));
        }
        // The writes a GATE waits for are part of what the node is (a region's exit reads its value
        // and keeps its writes alive, design principles 3.1), and they are a set: nothing orders
        // them among themselves, so the order they were written in is spelling and the hashes are
        // mixed in sorted.
        if (node->kind == GCNodeKind::Gate) {
            std::vector<uint64_t> waited;
            for (const auto pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                waited.push_back(hashNode(graph, pred, memo));
            }
            std::sort(waited.begin(), waited.end());
            h.u64(waited.size());
            for (uint64_t each : waited) {
                h.u64(each);
            }
        }
        // The regions this node owns, after its ports: a branch's arms in arm order, a loop's
        // condition before the body it guards. The roster is copied first, because hashing a region
        // can hash another graph, and that walk lays its own regions down on top of these.
        std::vector<uint32_t> owned;
        if (const auto roster = regions_.back().find(ref); roster != regions_.back().end()) {
            owned = roster->second;
        }
        h.u64(owned.size());
        for (uint32_t id : owned) {
            h.u64(hashRegion(graph, id, memo));
        }
        memo[ref] = h.h;
        return h.h;
    }

    // program-holder-exempt: borrow-or-foreign-type -- the program the form walk reads, held by
    // the caller for the whole walk.
    const Program &program_;
    std::vector<const GCGraph *> stack_;
    /// The regions of each graph being hashed, outermost first, beside `stack_`.
    std::vector<RegionTable> regions_;
    /// How many constants without text the walk of each graph has reached, outermost first: the
    /// canonical position of the next one. Beside `stack_`, and restored with it, because a
    /// callee's walk counts in its own graph.
    std::vector<uint64_t> dataOrdinals_;
    /// Whether a graph's form is looked up in `formCache_` and stored there. A walk with this off
    /// is what `blockFormHashUncached` asks for: the same answer computed the slow way, so a caller
    /// can compare the two instead of trusting the reasoning that the cached answer is
    /// context-free.
    bool useCache_ = true;
    /// The function values the current content walk is inside, outermost first: a value met twice
    /// is a cycle, and its content is answered "not comparable" instead of walked forever.
    std::vector<const void *> valueStack_;
    /// A graph's canonical form, once computed: a callee reached from many constants is hashed
    /// once, so naming a body is linear in the graphs it names rather than quadratic in the
    /// constants.
    std::unordered_map<const GCGraph *, uint64_t> formCache_;
    /// How many answers the walk gave as called-again: a graph's form is only cached when the walk
    /// that computed it hit none of them, because those answers depend on the caller.
    uint64_t cycleHits_ = 0;
    /// The graph being hashed, port refs to their position in the signature they belong to.
    std::unordered_map<gc_node_ref_t, uint64_t> ports_;
};

} // namespace

uint64_t blockFormHash(const Program &program, const GCGraph *graph) {
    if (graph == nullptr) {
        return 0;
    }
    return Walker(program).hashGraph(graph);
}

uint64_t blockFormHashUncached(const Program &program, const GCGraph *graph) {
    if (graph == nullptr) {
        return 0;
    }
    return Walker(program, /*useCache=*/false).hashGraph(graph);
}

BlockFormHashWork blockFormHashWork() {
    return BlockFormHashWork{gGraphHashesComputed, gGraphHashesCached};
}

} // namespace camel::runtime
