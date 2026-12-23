// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The canonical JSON GIR document (version 2): the input of the equivalence checker
 * (test/tools/cml_roundtrip.py) and the ground every later step of the graph-to-source plan is
 * judged by (docs/design/graph-store/README.cn.md, canon(P) in section 2.2).
 *
 * What it keeps is what equivalence is defined on, and nothing else:
 *
 *  - the graphs reachable from the root, and only their live nodes (a removed node's record is
 *    not a node);
 *  - regions by kind, parent, owner, index, form ports, params, result and attributes, with the
 *    annotation regions (Inline, Block) dissolved: their nodes belong to the nearest control
 *    ancestor, because an inlined body is not a different program (design principles 2.5);
 *  - node kinds, ordered inputs by kind and target slot, operator identity (the semantics key,
 *    not the URI spelling), payloads, and sorted tag sets;
 *  - the ordering edges (`sync` and `order`) reduced to the part of the order that no data path or
 *    other ordering path already implies, because that is what equivalence is defined on: two
 *    programs are equivalent when no order one has can be derived in the other. The control waits
 *    are written as the graph holds them; they are the edges a document still reads whole.
 *  - types as a structural table, with every named declaration an atom of its own, so that two
 *    declarations with equal fields stay two types;
 *  - static values by value: a number by its bits, a string by its bytes, an array element by
 *    element, a function constant by the graph it names.
 *
 * What it drops is what a program does not have: graph and node names, node ids (the local
 * numbers below are this export's own), source origins and spans, parameter names, display
 * labels and mangled names.
 *
 * It does not normalise the entry: it marks the graph the root's entry call names and keeps
 * the root's entry chain, which is what the comparison of two dumps of one program needs. The
 * hoisting of an inlined entry  belongs with the printer that makes it
 * necessary.
 */

#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/tags.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/trans/gir_metadata.h"
#include "camel/passes/trans/json/gir.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/control.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/reachable.h"

#include <algorithm>
#include <bit>
#include <format>
#include <memory>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <vector>

using nlohmann::json;
using namespace camel::runtime;
namespace type = camel::core::type;
namespace attr = camel::core::attr;

namespace {

constexpr int kMaxValueDepth = 64;

std::string hex64(uint64_t value) { return std::format("0x{:016x}", value); }

/// FNV-1a, 32 bits of a string's bytes: the same number in every process, whatever was loaded
/// before it. The document needs it for a type the core does not know by structure, whose runtime
/// `TypeCode` is not an identity but a position in a registry (see `typeJson`'s `other` entry).
uint32_t stableCodeOf(std::string_view text) {
    uint32_t hash = 0x811c9dc5u;
    for (const unsigned char c : text) {
        hash = (hash ^ c) * 0x01000193u;
    }
    return hash;
}

std::string regionKindName(GCRegionKind kind) {
    switch (kind) {
    case GCRegionKind::Root:
        return "body";
    case GCRegionKind::Arm:
        return "arm";
    case GCRegionKind::LoopCond:
        return "loop_cond";
    case GCRegionKind::LoopBody:
        return "loop_body";
    case GCRegionKind::LoopFilter:
        return "loop_filter";
    case GCRegionKind::EachCond:
        return "each_cond";
    case GCRegionKind::EachKey:
        return "each_key";
    case GCRegionKind::EachBody:
        return "each_body";
    case GCRegionKind::JoinSegment:
        return "join_segment";
    case GCRegionKind::Inline:
        return "inline";
    case GCRegionKind::Block:
        return "block";
    case GCRegionKind::Atomic:
        return "atomic";
    case GCRegionKind::Dead:
        return "dead";
    }
    // A kind this switch does not name: one added to `GCRegionKind` and not placed here. The
    // canonical form still has to write something, and writing "dead" would say the region was
    // removed -- a claim the document cannot make from a kind it does not know. So the fallback
    // names no kind; a missing case is also a compiler warning, which is the real guard.
    return "region";
}

/// A type's entry, without its table index: components are table indices filled in later.
class CanonicalDocument {
  public:
    CanonicalDocument(const Program &program, GCGraph *root)
        : program_(program), root_(root), graphs_(camel::runtime::runGraphs(program, root)),
          numbering_(program, *root) {

        typeEntries_.push_back(json{{"k", "none"}});
        typeObjects_.push_back(nullptr);
        typeKeys_.push_back("0");
        typeIndex_[nullptr] = 0;
        indexNodes();
        // What the document numbers is settled before anything is written, and every one of them is
        // settled by what the program is: the declarations first (a type's key names one), then the
        // type table (ordered by those keys), then the graphs (ordered by their own content), and
        // only then the tag atoms, in the order the document writes the nodes. Nothing here takes
        // the order the walk met its graphs or its nodes.
        collectTypes();
        orderDecls();
        rewriteTypeEntries();
        orderTypes();
        orderGraphs();
        collectTags();
    }

    std::string dump() {
        // The graphs first: writing them is what settles the type and declaration tables, so
        // the tables that are copied into the document below are final.
        json graphs = json::array();
        for (auto *graph : graphs_)
            graphs.push_back(graphJson(graph));
        json decls = json::array();
        for (const auto &decl : declEntries_)
            decls.push_back(decl);
        json tags = json::array();
        for (const auto &tag : tagNameToId_)
            tags.push_back(tag.second);
        json document{
            {"format", "camel.gir"},
            {"version", 2},
            {"canonical", true},
            {"root", graphIds_.at(root_)},
            {"entry", entryGraphJson()},
            {"decls", std::move(decls)},
            {"tags", std::move(tags)},
            {"types", typeEntries_},
            {"graphs", std::move(graphs)}};
        return document.dump(2);
    }

  private:
    /// What a graph is, apart from where the walk met it: its signature, its nodes in canonical
    /// order with the type each one makes, and the graphs its nodes name.
    struct GraphShape {
        std::string base;
        std::vector<const GCGraph *> callees;
    };

    /// A named declaration as the table needs it: what it is (its sort key), what an entry says
    /// about it, and the atom it was given. See `orderDecls`.
    struct DeclRecord {
        std::string kind;
        std::string sortKey;
        uint32_t params              = 0;
        type::StructDecl *structDecl = nullptr;
        type::EnumDecl *enumDecl     = nullptr;
        std::string id;
    };

    // program-holder-exempt: borrow-or-foreign-type -- the document reads the program the pass
    // was given and is written inside that call.
    const Program &program_;
    GCGraph *root_;
    std::vector<GCGraph *> graphs_;
    /// The numbering of every graph of the program, taken together: the ids the document prints are
    /// the canonical numbers, not the order the nodes were created in.
    CanonicalProgram numbering_;
    std::unordered_map<const GCGraph *, std::vector<gc_node_ref_t>> nodeOrder_;
    std::unordered_map<const GCGraph *, std::unordered_map<gc_node_ref_t, size_t>> captureRanks_;
    std::unordered_map<const GCGraph *, std::string> graphIds_;
    std::unordered_map<uint32_t, std::string> graphIdByValue_;
    std::unordered_map<const GCGraph *, GraphShape> graphShapes_;
    /// How many times the graph keys are refined by their callees' keys before their order is
    /// taken: a key reaches a graph through the chain of the graphs that call it, and the chain is
    /// as long as the program's nesting, so the rounds stop at a depth no program of this size
    /// chains past.
    static constexpr int kGraphKeyRounds = 16;

    std::vector<json> typeEntries_;
    /// The type each entry was made for, and the key that says what it is: the order of the table
    /// is the order of those keys, so both are kept beside the entries they belong to.
    std::vector<type::Type *> typeObjects_;
    std::vector<std::string> typeKeys_;
    std::unordered_map<const type::Type *, size_t> typeIndex_;
    /// Type objects with the same structure are one entry: parameter names are not part of a
    /// program (plan 2.2 step 4), but the front end interns a function type by its parameter
    /// names, so identity alone would make the table depend on them.
    std::unordered_map<std::string, size_t> typeIndexByKey_;
    std::vector<json> declEntries_;
    std::vector<DeclRecord> declRecords_;
    std::unordered_map<const void *, std::string> declIds_;

    /// Tag key names in the order they are first met, with the atom each one is written as.
    std::vector<std::pair<std::string, std::string>> tagNameToId_;
    std::unordered_map<std::string, std::string> tagIdOf_;

    std::unordered_map<const GCGraph *, std::unordered_map<gc_node_ref_t, std::string>> nodeIds_;
    std::unordered_map<const GCGraph *, std::unordered_map<uint32_t, uint32_t>> canonicalRegions_;

    // ---- nodes and regions ----------------------------------------------------------------

    void indexNodes() {
        for (auto *graph : graphs_) {
            auto &ids                               = nodeIds_[graph];
            std::vector<gc_node_ref_t> &order       = nodeOrder_[graph];
            size_t next                             = 0;
            const std::vector<gc_node_ref_t> &canonical = numbering_.order(*graph);
            if (!canonical.empty()) {
                // The numbers are the canonical ones (camel/runtime/canonical.h): the graph's own
                // walk, with the ties arranged for the smallest table over the whole program. The
                // order the nodes were created in is spelling, and so is the order the source
                // captured two values in; both are gone from the document, and every node the walk
                // reaches has its number here.
                order.assign(canonical.begin(), canonical.end());
            } else {
                for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it)
                    order.push_back(it.ref());
            }
            for (gc_node_ref_t ref : order)
                ids[ref] = std::format("n{}", next++);
        }
    }

    /// The canonical number of a node of `graph`, or kNoCanonicalNumber when the graph has none for
    /// it (a graph the solve does not hold).
    uint32_t numberOf(GCGraph *graph, gc_node_ref_t ref) const {
        const std::vector<uint32_t> &numbers = numbering_.numbers(*graph);
        return ref < numbers.size() ? numbers[ref] : kNoCanonicalNumber;
    }

    // ---- graph ids ---------------------------------------------------------------------------

    void buildGraphShapes() {
        for (auto *graph : graphs_) {
            GraphShape &shape = graphShapes_[graph];
            std::vector<type::Type *> stack;
            shape.base = typeKey(graph->funcType(), stack);
            shape.base +=
                std::format("|ports {},{}", graph->normPorts().size(), graph->withPorts().size());
            for (gc_node_ref_t ref : nodeOrder_.at(graph)) {
                const GCNode *node = graph->node(ref);
                if (node == nullptr)
                    continue;
                shape.base += "|";
                shape.base += camel::passes::gir::recordType(*graph, ref);
                shape.base += ":";
                shape.base += typeKey(camel::passes::gir::nodeStaticSlotType(graph, *node), stack);
                // What the node computes, not only what kind it is: two graphs of the same shape
                // whose operators, constants or attributes differ are two graphs.
                if (const uint32_t region = canonicalRegionOf(graph, graph->nodeRegion(ref));
                    region != 0)
                    shape.base += std::format("r{}", region);
                if (json payload = payloadJson(graph, ref, *node); !payload.is_null())
                    shape.base += "p" + payload.dump();
                // Only a record that really holds Data has a static value; the view answers
                // Data for a removed place too, so the record is asked as well.
                if (graph->view().contains(ref) &&
                    graph->view().kindOf(ref) == camel::graph::NodeKind::Data &&
                    node->dataIndex < 0) {
                    const auto slots   = graph->staticSlots();
                    const size_t index = static_cast<size_t>(-node->dataIndex);
                    if (index < slots.size())
                        shape.base +=
                            "v" + valueJson(
                                      camel::passes::gir::nodeStaticSlotType(graph, *node),
                                      slots[index],
                                      0)
                                      .dump();
                }
                if (const auto facts = camel::core::tag::factsOf(*graph, ref);
                    facts.tags != attr::kNoAttrs) {
                    // The tag's name and value, not the atom: the atoms are numbered in the order
                    // the document writes the nodes, which is not decided yet.
                    for (const auto &entry : attr::entries(facts.tags)) {
                        shape.base += "a";
                        shape.base += attr::keyName(entry.key);
                        shape.base += "=";
                        shape.base += attr::valueText(entry.value);
                    }
                }
                if (graph->view().kindOf(ref) == camel::graph::NodeKind::Func) {
                    shape.callees.push_back(
                        program_.calleeOf(program_.tableForGraph(*graph), *graph, ref));
                } else if (
                    graph->view().contains(ref) &&
                    graph->view().kindOf(ref) == camel::graph::NodeKind::Data &&
                    node->dataIndex < 0) {
                    // A function value names a graph too, and which graph it names is part of what
                    // the graph is: a value that calls one function and a value that calls another
                    // are two graphs even when their nodes are otherwise the same.
                    auto *slotType     = camel::passes::gir::nodeStaticSlotType(graph, *node);
                    const auto slots   = graph->staticSlots();
                    const size_t index = static_cast<size_t>(-node->dataIndex);
                    if (slotType != nullptr && slotType->code() == type::TypeCode::Function &&
                        index < slots.size()) {
                        const auto *function =
                            camel::core::rtdata::fromSlot<const ::Function *>(slots[index]);
                        shape.callees.push_back(function == nullptr ? nullptr : function->graph());
                    }
                }
            }
        }
    }

    /// A fixed-size digest of a key: what a graph's key carries about its callees' keys. The keys
    /// are refined by feeding each round's keys back into this one (`orderGraphs`), and a graph
    /// that calls itself -- every recursive program, `benchmarks/rq1/binary-trees` among them --
    /// puts the key of the round before into the key of this round, so a key written out whole
    /// doubles its length every round: sixteen rounds of a program whose graph's shape is already
    /// kilobytes is an unbounded string and a process that never comes back. The digest keeps the
    /// fact the rounds exist for -- a callee's content reaches the key of the graph that calls it,
    /// however deep the chain is -- in a length that does not grow. It is a fold, not a reading:
    /// the order it gives two graphs of different content is still decided by their content, and
    /// the order it gives two graphs of one content was never decided at all (the comment on
    /// `orderGraphs` says so).
    static std::string keyDigest(std::string_view key) {
        // FNV-1a, 64 bits: no dependency, the same digest on every platform, and enough of them for
        // the number of graphs one program holds.
        std::uint64_t hash = 1469598103934665603ull;
        for (const unsigned char byte : key) {
            hash ^= static_cast<std::uint64_t>(byte);
            hash *= 1099511628211ull;
        }
        return std::format("{:016x}", hash);
    }

    /// A graph's key at this round: its shape and, after each callee, the key that callee had in
    /// the round before, folded to a digest (see `keyDigest`).
    std::string
    graphKeyOf(GCGraph *graph, const std::unordered_map<const GCGraph *, std::string> &previous) {
        const GraphShape &shape = graphShapes_.at(graph);
        std::string key         = shape.base;
        for (const GCGraph *callee : shape.callees) {
            key += "|";
            if (callee == nullptr)
                key += "-";
            else if (const auto at = previous.find(callee); at != previous.end())
                key += keyDigest(at->second);
            else
                key += "?";
        }
        return key;
    }

    /// The graphs are numbered by what they are, not by the order the walk reached them. The root
    /// keeps `g0`: it is the document's root, which is a fact about the program and not about the
    /// walk. Every other graph's id is its place among the keys above, and the rounds repeat until
    /// no key changes, so a callee's content reaches the key of the graph that calls it however
    /// deep the chain is. Two graphs whose keys stay equal are the same structure seen twice; their
    /// order is the only thing this document cannot decide from their content.
    void orderGraphs() {
        buildGraphShapes();
        std::unordered_map<const GCGraph *, std::string> keys;
        std::unordered_map<const GCGraph *, std::string> next;
        for (auto *graph : graphs_)
            keys[graph] = graphKeyOf(graph, next);
        for (int round = 0; round < kGraphKeyRounds; ++round) {
            bool changed = false;
            for (auto *graph : graphs_) {
                next[graph] = graphKeyOf(graph, keys);
                changed     = changed || next[graph] != keys.at(graph);
            }
            keys.swap(next);
            if (!changed)
                break;
        }
        std::vector<GCGraph *> ordered;
        std::vector<GCGraph *> rest;
        ordered.reserve(graphs_.size());
        for (auto *graph : graphs_) {
            if (graph == root_)
                ordered.push_back(graph);
            else
                rest.push_back(graph);
        }
        std::stable_sort(rest.begin(), rest.end(), [&](GCGraph *a, GCGraph *b) {
            return keys.at(a) < keys.at(b);
        });
        ordered.insert(ordered.end(), rest.begin(), rest.end());
        graphs_.swap(ordered);
        graphIds_.clear();
        graphIdByValue_.clear();
        for (size_t i = 0; i < graphs_.size(); ++i) {
            const std::string id                       = std::format("g{}", i);
            graphIds_[graphs_[i]]                      = id;
            graphIdByValue_[toValue(graphs_[i]->id())] = id;
        }
    }

    /// The rank of each capture port among the graph's capture ports, by canonical number: the
    /// capture table's own index is the order the source captured the values in, which is spelling
    /// and not a thing the document may print.
    const std::unordered_map<gc_node_ref_t, size_t> &captureRanks(GCGraph *graph) {
        if (const auto at = captureRanks_.find(graph); at != captureRanks_.end())
            return at->second;
        auto &ranks = captureRanks_[graph];
        std::vector<gc_node_ref_t> captures(graph->closureNodes().begin(), graph->closureNodes().end());
        std::stable_sort(captures.begin(), captures.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
            return numberOf(graph, a) < numberOf(graph, b);
        });
        for (size_t i = 0; i < captures.size(); ++i)
            ranks[captures[i]] = i;
        return ranks;
    }

    /// Whether `ref` is the BIND that makes a function value: the node whose with inputs are the
    /// values the function captured, in the order of the capture table.
    static bool isClosureFill(GCGraph *graph, gc_node_ref_t ref) {
        const GCNode *node = graph->node(ref);
        return node != nullptr && graph->view().kindOf(ref) == camel::graph::NodeKind::Bind;
    }

    const std::string *nodeIdOf(const GCGraph *graph, gc_node_ref_t ref) const {
        auto at = nodeIds_.find(graph);
        if (at == nodeIds_.end())
            return nullptr;
        auto found = at->second.find(ref);
        return found == at->second.end() ? nullptr : &found->second;
    }

    // ---- ordering edges ------------------------------------------------------------------

    /// A graph's sync and order edges as the document writes them, per node.
    struct Ordering {
        std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> sync;
        std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> order;
    };

    static const std::vector<gc_node_ref_t> &edgesOfNode(
        const std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> &edges,
        gc_node_ref_t ref) {
        static const std::vector<gc_node_ref_t> none;
        auto found = edges.find(ref);
        return found == edges.end() ? none : found->second;
    }

    /// The document's ordering edges of one graph, computed once per export.
    ///
    /// They are the graph's own, reduced: a `sync` or `order` edge goes away when a path of the
    /// graph's edges that order (data, sync, order and the control waits) already orders its two
    /// ends inside the region that holds it. Equivalence is defined on that order and not on the
    /// edges that spell it, which is why `x += 1` and its split form, whose graphs differ only in
    /// an order edge a data path implies, write one document. The reduction is `std::cxx::order`'s
    /// own (camel::runtime::reduceDocumentOrdering): read on a decoded draft, so nothing here
    /// decides what "already ordered" means a second time.
    const Ordering &orderingOf(GCGraph *graph) {
        auto found = orderings_.find(graph);
        if (found != orderings_.end())
            return found->second;
        Ordering &ordering = orderings_[graph];
        // The graph is read through the transaction that owns its editable form: the reader names
        // nothing of the storage below it, and the reduction it asks for edits that same graph.
        const auto transaction = GraphTransaction::decode(program_, graph);
        auto &draft            = transaction->edit();
        // A graph holding writings is a state of a rewrite, not a program: its nodes are the
        // several writings of one value and no draft of it may be edited.
        if (draft.writings().empty())
            reduceDocumentOrdering(*transaction);
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (draft.header(id) == nullptr)
                continue;
            const gc_node_ref_t node = draft.sourceRefOf(id);
            for (gc_node_ref_t pred : draft.view().predecessors(id, camel::graph::EdgeKind::Sync))
                ordering.sync[node].push_back(draft.sourceRefOf(pred));
            for (gc_node_ref_t pred : draft.view().predecessors(id, camel::graph::EdgeKind::Order))
                ordering.order[node].push_back(draft.sourceRefOf(pred));
        }
        return ordering;
    }

    std::unordered_map<const GCGraph *, Ordering> orderings_;

    /// The canonical region of an original region: annotation regions (Inline, Block) are not
    /// part of equivalence, so a node or region inside one belongs to the nearest ancestor that
    /// is. 0 is the body.
    uint32_t canonicalRegionOf(const GCGraph *graph, uint32_t region) const {
        auto at = canonicalRegions_.find(graph);
        if (at == canonicalRegions_.end())
            return 0;
        const auto &map    = at->second;
        uint32_t at_region = region;
        while (at_region != 0) {
            auto found = map.find(at_region);
            if (found != map.end())
                return found->second;
            const GCRegion *record = graph->region(at_region);
            if (record == nullptr)
                return 0;
            at_region = record->parent;
        }
        return 0;
    }

    void buildCanonicalRegions(GCGraph *graph) {
        auto &map     = canonicalRegions_[graph];
        uint32_t next = 1;
        for (uint32_t r = 1; r < graph->regionCount(); ++r) {
            const GCRegion *region = graph->region(r);
            if (region == nullptr || region->kind == GCRegionKind::Dead ||
                region->kind == GCRegionKind::Inline || region->kind == GCRegionKind::Block)
                continue;
            map[r] = next++;
        }
    }

    // ---- tags -----------------------------------------------------------------------------

    void noteTags(uint32_t attrs) {
        for (const auto &entry : attr::entries(attrs)) {
            const std::string name(attr::keyName(entry.key));
            if (tagIdOf_.contains(name))
                continue;
            const std::string id = std::format("t{}", tagNameToId_.size());
            tagIdOf_[name]       = id;
            tagNameToId_.emplace_back(name, id);
        }
    }

    void collectTags() {
        for (auto *graph : graphs_) {
            // The nodes in the order the document writes them, so a tag's atom is its place in that
            // order and not the place the node was created at.
            for (gc_node_ref_t ref : nodeOrder_.at(graph))
                noteTags(graph->nodeAttrs(ref));
            for (uint32_t r = 1; r < graph->regionCount(); ++r) {
                const GCRegion *region = graph->region(r);
                if (region != nullptr && region->kind != GCRegionKind::Dead)
                    noteTags(region->attrs);
            }
        }
    }

    json tagValueJson(attr::AttrValueId id) {
        const attr::Value value = attr::value(id);
        if (value.kind == attr::ValueKind::Unit)
            return true;
        if (value.kind == attr::ValueKind::Graph) {
            // The value names a graph of the program; a reader must compare the graph, not the
            // process-local number it was stored as.
            try {
                const auto number = static_cast<uint32_t>(std::stoul(value.text));
                auto found        = graphIdByValue_.find(number);
                if (found != graphIdByValue_.end())
                    return json{{"graph", found->second}};
            } catch (...) {
            }
            return json{{"graph", nullptr}};
        }
        // valueText is process-independent by construction (names, never ids).
        return attr::valueText(id);
    }

    /// The attributes of a set as an object from tag atom to value (keys sort deterministically).
    json attrsJson(uint32_t attrs) {
        json out = json::object();
        for (const auto &entry : attr::entries(attrs)) {
            auto found = tagIdOf_.find(std::string(attr::keyName(entry.key)));
            if (found != tagIdOf_.end())
                out[found->second] = tagValueJson(entry.value);
        }
        return out;
    }

    // ---- types ----------------------------------------------------------------------------

    /// What a declaration is, apart from the name it was written with: `docs/technical/
    /// gir-interchange.md` keeps a declaration an atom without its name, so the name is not a key.
    /// The fields and the variants are, because they are what the declaration says.
    std::string declKeyOf(type::StructDecl *decl) const {
        std::string key = std::format("struct:{}", decl->params().size());
        for (const auto &field : decl->fields())
            key += "," + field.first;
        return key;
    }

    std::string declKeyOf(type::EnumDecl *decl) const {
        std::string key = std::format("enum:{}", decl->params().size());
        for (const type::EnumVariant &variant : decl->variants()) {
            key += "|" + variant.name;
            key += variant.shape == type::VariantShape::Tuple    ? "t"
                   : variant.shape == type::VariantShape::Struct ? "s"
                                                                 : "u";
            for (const std::string &field : variant.fieldNames)
                key += "," + field;
        }
        return key;
    }

    json enumVariantsJson(type::EnumDecl *decl) const {
        json variants = json::array();
        for (const type::EnumVariant &variant : decl->variants()) {
            std::string shape = "unit";
            if (variant.shape == type::VariantShape::Tuple)
                shape = "tuple";
            else if (variant.shape == type::VariantShape::Struct)
                shape = "struct";
            variants.push_back(
                json{{"name", variant.name}, {"shape", shape}, {"fields", variant.fieldNames}});
        }
        return variants;
    }

    /// The declaration a type names gets an atom before the table is ordered: while the types are
    /// being discovered, the atom is the declaration's place in that discovery, which is all a type
    /// key needs to tell two declarations apart. `orderDecls` gives it its final one.
    std::string structDeclId(type::StructDecl *decl) {
        if (auto found = declIds_.find(decl); found != declIds_.end())
            return found->second;
        DeclRecord record;
        record.kind       = "struct";
        record.sortKey    = declKeyOf(decl);
        record.params     = static_cast<uint32_t>(decl->params().size());
        record.structDecl = decl;
        record.id         = std::format("p{}", declRecords_.size());
        declRecords_.push_back(std::move(record));
        declIds_[decl] = declRecords_.back().id;
        return declRecords_.back().id;
    }

    std::string enumDeclId(type::EnumDecl *decl) {
        if (auto found = declIds_.find(decl); found != declIds_.end())
            return found->second;
        DeclRecord record;
        record.kind     = "enum";
        record.sortKey  = declKeyOf(decl);
        record.params   = static_cast<uint32_t>(decl->params().size());
        record.enumDecl = decl;
        record.id       = std::format("p{}", declRecords_.size());
        declRecords_.push_back(std::move(record));
        declIds_[decl] = declRecords_.back().id;
        return declRecords_.back().id;
    }

    /// The declaration table's order is the declarations', not the order the types were walked in:
    /// each entry takes its place among the keys above, and its atom is that place. Two
    /// declarations whose keys are equal stay two atoms (the typing is nominal) and their order is
    /// the one thing their content cannot decide.
    void orderDecls() {
        std::vector<size_t> order(declRecords_.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return declRecords_[a].sortKey < declRecords_[b].sortKey;
        });
        declEntries_.clear();
        for (size_t rank = 0; rank < order.size(); ++rank) {
            DeclRecord &record = declRecords_[order[rank]];
            record.id          = std::format("d{}", rank);
            json entry{{"id", record.id}, {"kind", record.kind}, {"params", record.params}};
            if (record.enumDecl != nullptr)
                entry["variants"] = enumVariantsJson(record.enumDecl);
            declEntries_.push_back(std::move(entry));
        }
        declIds_.clear();
        for (const DeclRecord &record : declRecords_) {
            if (record.structDecl != nullptr)
                declIds_[record.structDecl] = record.id;
            if (record.enumDecl != nullptr)
                declIds_[record.enumDecl] = record.id;
        }
    }

    /// Every entry is written again once the declarations have their final atoms, because a type
    /// entry names one and a type key of a named type is built from one.
    void rewriteTypeEntries() {
        // Every key first and the lookup rebuilt from the new keys, and only then the entries
        // written: writing an entry asks the table for its components by key, and a key that is not
        // in the table yet would add the component a second time.
        for (size_t i = 1; i < typeEntries_.size(); ++i) {
            std::vector<type::Type *> stack;
            typeKeys_[i] = typeKey(typeObjects_[i], stack);
        }
        typeIndexByKey_.clear();
        typeIndexByKey_[typeKeys_[0]] = 0;
        for (size_t i = 1; i < typeEntries_.size(); ++i)
            typeIndexByKey_[typeKeys_[i]] = i;
        for (size_t i = 1; i < typeEntries_.size(); ++i)
            typeEntries_[i] = typeJson(typeObjects_[i]);
    }

    /// One entry's indices go through the table's new order: `elem`, `type`, `exit`, `key` and
    /// `value` name an entry, and an array of numbers inside an entry is a list of them (`elems`,
    /// `args`, `variants`). Nothing else in a type entry is a number.
    static void remapTypeIndices(json &value, const std::vector<size_t> &rank) {
        if (value.is_object()) {
            for (auto &item : value.items()) {
                const std::string &name = item.key();
                const bool indexing     = name == "elem" || name == "type" || name == "exit" ||
                                          name == "key" || name == "value";
                if (indexing && item.value().is_number_integer()) {
                    item.value() = rank.at(item.value().get<size_t>());
                    continue;
                }
                remapTypeIndices(item.value(), rank);
            }
            return;
        }
        if (!value.is_array())
            return;
        for (auto &element : value) {
            if (element.is_number_integer())
                element = rank.at(element.get<size_t>());
            else
                remapTypeIndices(element, rank);
        }
    }

    /// The type table's order is its content's, not the order the graphs were walked in: each
    /// entry's index is its place in the order of `typeKey`, which says what the type is. Two dumps
    /// then number the table the same way whatever graphs the two programs hold and in whatever
    /// order the walk met them, which is what a document both dumps can be compared by needs.
    void orderTypes() {
        std::vector<size_t> order;
        order.reserve(typeEntries_.size());
        for (size_t i = 1; i < typeEntries_.size(); ++i)
            order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return typeKeys_[a] < typeKeys_[b];
        });
        std::vector<size_t> rank(typeEntries_.size(), 0);
        for (size_t i = 0; i < order.size(); ++i)
            rank[order[i]] = i + 1;
        std::vector<json> entries(typeEntries_.size());
        std::vector<type::Type *> objects(typeEntries_.size(), nullptr);
        std::vector<std::string> keys(typeEntries_.size());
        entries[0] = json{{"k", "none"}};
        keys[0]    = typeKeys_[0];
        for (size_t rankOf = 0; rankOf < order.size(); ++rankOf) {
            const size_t old = order[rankOf];
            const size_t now = rankOf + 1;
            objects[now]     = typeObjects_[old];
            keys[now]        = typeKeys_[old];
            entries[now]     = typeEntries_[old];
            remapTypeIndices(entries[now], rank);
        }
        typeEntries_ = std::move(entries);
        typeObjects_ = std::move(objects);
        typeKeys_    = std::move(keys);
        typeIndex_.clear();
        typeIndexByKey_.clear();
        typeIndex_[nullptr]           = 0;
        typeIndexByKey_[typeKeys_[0]] = 0;
        for (size_t now = 1; now < typeObjects_.size(); ++now) {
            typeIndex_[typeObjects_[now]]   = now;
            typeIndexByKey_[typeKeys_[now]] = now;
        }
    }

    /// The structure of a type, without its table index: two types with the same key are one entry.
    /// A cycle back to an ancestor is `^depth`, so a recursive declaration has a finite key.
    std::string typeKey(type::Type *t, std::vector<type::Type *> &stack) {
        using type::TypeCode;
        if (t == nullptr)
            return "0";
        for (size_t i = 0; i < stack.size(); ++i) {
            if (stack[i] == t)
                return std::format("^{}", stack.size() - 1 - i);
        }
        stack.push_back(t);
        const auto sub = [&](type::Type *inner) { return typeKey(inner, stack); };
        std::string key;
        switch (t->code()) {
        case TypeCode::Int32:
        case TypeCode::Int64:
        case TypeCode::Float32:
        case TypeCode::Float64:
        case TypeCode::Bool:
        case TypeCode::Void:
        case TypeCode::String:
        case TypeCode::Complex64:
        case TypeCode::Complex128:
        case TypeCode::Ref:
            key = std::format("p:{}", type::typeCodeToString(t->code()));
            break;
        case TypeCode::Array:
            key = std::format("a:{}", sub(static_cast<type::ArrayType *>(t)->elemType()));
            break;
        case TypeCode::Tuple: {
            auto *tuple = static_cast<type::TupleType *>(t);
            key         = std::format(
                "t:{}",
                tuple->isCell()       ? "cell"
                : tuple->isNullable() ? "nullable"
                : tuple->isFallible() ? "fallible"
                                      : "plain");
            for (size_t i = 0; i < tuple->size(); ++i)
                key += std::format(",{}", sub(tuple->typeAt(i)));
            break;
        }
        case TypeCode::Struct: {
            auto *record = static_cast<type::StructType *>(t);
            key          = record->named() ? "N" + structDeclId(record->decl()) : std::string("S");
            for (type::Type *arg : record->typeArgs())
                key += std::format(",{}", sub(arg));
            for (size_t i = 0; i < record->size(); ++i)
                key += std::format(",{}={}", record->fieldName(i), sub(record->typeAt(i)));
            break;
        }
        case TypeCode::Function: {
            auto *function = static_cast<type::FunctionType *>(t);
            key            = std::format(
                "f:{}",
                function->hasRest());
            for (size_t i = 0; i < function->withTypesCount(); ++i)
                key +=
                    std::format(",w{}:{}", function->withIsVarAt(i), sub(function->withTypeAt(i)));
            for (size_t i = 0; i < function->normTypesCount(); ++i)
                key +=
                    std::format(",n{}:{}", function->normIsVarAt(i), sub(function->normTypeAt(i)));
            key +=
                std::format(",e:{}", sub(function->hasExitType() ? function->exitType() : nullptr));
            break;
        }
        default:
            break;
        }
        if (!key.empty()) {
            stack.pop_back();
            return key;
        }
        if (auto *enumType = type::asEnumType(t)) {
            key = "e" + enumDeclId(enumType->decl());
            for (type::Type *arg : enumType->paramsSpan())
                key += std::format(",{}", sub(arg));
            if (enumType->complete() && !enumType->pending()) {
                for (const type::EnumVariant &variant : enumType->variants()) {
                    key += "|";
                    for (type::Type *fieldType : variant.fieldTypes)
                        key += std::format(",{}", sub(fieldType));
                }
            }
            stack.pop_back();
            return key;
        }
        if (const auto *collection = type::asCollectionType(t)) {
            key = collection->isMap() ? std::format(
                                            "m:{},{}",
                                            sub(collection->keyType()),
                                            sub(collection->valueType()))
                                      : std::format("s:{}", sub(collection->keyType()));
            stack.pop_back();
            return key;
        }
        if (type::isBytesType(t)) {
            stack.pop_back();
            return "b";
        }
        key = std::format(
            "o:{}:{}",
            static_cast<uint32_t>(t->code()),
            type::sourceTypeSpelling(t->toString()));
        stack.pop_back();
        return key;
    }

    size_t addType(type::Type *t) {
        if (t == nullptr)
            return 0;
        auto found = typeIndex_.find(t);
        if (found != typeIndex_.end())
            return found->second;
        std::vector<type::Type *> stack;
        const std::string key = typeKey(t, stack);
        auto same             = typeIndexByKey_.find(key);
        if (same != typeIndexByKey_.end()) {
            typeIndex_[t] = same->second;
            return same->second;
        }
        const size_t index   = typeEntries_.size();
        typeIndex_[t]        = index;
        typeIndexByKey_[key] = index;
        typeEntries_.push_back(json::object());
        typeObjects_.push_back(t);
        typeKeys_.push_back(key);
        typeEntries_[index] = typeJson(t);
        return index;
    }

    json typeJson(type::Type *t) {
        using type::TypeCode;
        switch (t->code()) {
        case TypeCode::Int32:
        case TypeCode::Int64:
        case TypeCode::Float32:
        case TypeCode::Float64:
        case TypeCode::Bool:
        case TypeCode::Void:
        case TypeCode::String:
        case TypeCode::Complex64:
        case TypeCode::Complex128:
        case TypeCode::Ref:
            return json{{"k", type::typeCodeToString(t->code())}};
        case TypeCode::Array: {
            auto *array = static_cast<type::ArrayType *>(t);
            return json{{"k", "array"}, {"elem", addType(array->elemType())}};
        }
        case TypeCode::Tuple: {
            auto *tuple     = static_cast<type::TupleType *>(t);
            std::string tag = "plain";
            if (tuple->isCell())
                tag = "cell";
            else if (tuple->isNullable())
                tag = "nullable";
            else if (tuple->isFallible())
                tag = "fallible";
            json elems = json::array();
            for (size_t i = 0; i < tuple->size(); ++i)
                elems.push_back(addType(tuple->typeAt(i)));
            return json{{"k", "tuple"}, {"tag", tag}, {"elems", std::move(elems)}};
        }
        case TypeCode::Struct: {
            auto *record = static_cast<type::StructType *>(t);
            json fields  = json::array();
            for (size_t i = 0; i < record->size(); ++i) {
                fields.push_back(
                    json{
                        {"name", std::string(record->fieldName(i))},
                        {"type", addType(record->typeAt(i))}});
            }
            if (record->named()) {
                json args = json::array();
                for (type::Type *arg : record->typeArgs())
                    args.push_back(addType(arg));
                return json{
                    {"k", "struct"},
                    {"decl", structDeclId(record->decl())},
                    {"args", std::move(args)},
                    {"fields", std::move(fields)}};
            }
            return json{{"k", "struct"}, {"fields", std::move(fields)}};
        }
        case TypeCode::Function: {
            auto *function = static_cast<type::FunctionType *>(t);
            json with      = json::array();
            json norm      = json::array();
            for (size_t i = 0; i < function->withTypesCount(); ++i)
                with.push_back(
                    json{
                        {"type", addType(function->withTypeAt(i))},
                        {"var", function->withIsVarAt(i)}});
            for (size_t i = 0; i < function->normTypesCount(); ++i)
                norm.push_back(
                    json{
                        {"type", addType(function->normTypeAt(i))},
                        {"var", function->normIsVarAt(i)}});
            return json{
                {"k", "func"},
                {"rest", function->hasRest()},
                {"with", std::move(with)},
                {"norm", std::move(norm)},
                {"exit", addType(function->hasExitType() ? function->exitType() : nullptr)}};
        }
        default:
            break;
        }
        if (auto *enumType = type::asEnumType(t)) {
            json args = json::array();
            for (type::Type *arg : enumType->paramsSpan())
                args.push_back(addType(arg));
            json variants = json::array();
            if (enumType->complete() && !enumType->pending()) {
                for (const type::EnumVariant &variant : enumType->variants()) {
                    json fields = json::array();
                    for (type::Type *fieldType : variant.fieldTypes)
                        fields.push_back(addType(fieldType));
                    variants.push_back(std::move(fields));
                }
            }
            return json{
                {"k", "enum"},
                {"decl", enumDeclId(enumType->decl())},
                {"args", std::move(args)},
                {"variants", std::move(variants)}};
        }
        if (const auto *collection = type::asCollectionType(t)) {
            json entry{{"k", collection->isMap() ? "map" : "set"}};
            entry["key"] = addType(collection->keyType());
            if (collection->isMap())
                entry["value"] = addType(collection->valueType());
            return entry;
        }
        if (type::isBytesType(t))
            return json{{"k", "bytes"}};
        // A type the core does not know by structure (a module's): its spelling is the only
        // stable description; no named declaration of the program is spelled into it. Its
        // `TypeCode` is not written: an `Other` type is given one by the registry's counter in the
        // order the modules were first registered (core/type/other.h,
        // OtherTypeRegistry::registerType), so two spellings of one pipeline that load different
        // modules -- `std::cxx::saturate` and `opt::saturate` -- wrote documents differing only in
        // those numbers ( `Node<int>` as 2684354570 in one
        // and 2684354568 in the other). The code is a hash of what the program shows, the spelling,
        // so the document says the same thing whichever modules the run happened to load.
        // `canonical=false` keeps the registry's number: it is a reading for a person debugging a
        // load order, and there the number is the fact being read.
        const std::string spelling = type::sourceTypeSpelling(t->toString());
        // The kind goes into the hash with the spelling: two types of different kinds that spell
        // the same are two types, and a collision must not make the document name them one.
        return json{
            {"k", "other"},
            {"code", stableCodeOf("other:" + spelling)},
            {"spelling", spelling}};
    }

    void collectTypes() {
        // The tables' indices are the order this walk meets the types in, so the walk is the
        // document's own: the graphs in the order of their ids and the nodes in canonical order.
        // Walking the storage instead would number the table by the order the program was built in,
        // and two dumps of one structure would number it two ways.
        for (auto *graph : graphs_) {
            addType(graph->funcType());
            for (gc_node_ref_t ref : nodeOrder_.at(graph)) {
                const GCNode *node = graph->node(ref);
                if (node != nullptr)
                    addType(camel::passes::gir::nodeStaticSlotType(graph, *node));
            }
            for (uint32_t r = 1; r < graph->regionCount(); ++r) {
                const GCRegion *region = graph->region(r);
                if (region == nullptr || region->kind == GCRegionKind::Dead ||
                    region->params == nullptr)
                    continue;
                for (size_t i = 0; i < region->params->withTypesCount(); ++i)
                    addType(region->params->withTypeAt(i));
                for (size_t i = 0; i < region->params->normTypesCount(); ++i)
                    addType(region->params->normTypeAt(i));
            }
        }
    }

    // ---- values ---------------------------------------------------------------------------

    /// A static value by value, not by spelling: numbers by their bits, strings by their bytes,
    /// aggregates element by element, a function constant by the graph it names.
    json valueJson(type::Type *t, slot_t slot, int depth) {
        if (t == nullptr)
            return json{{"k", "none"}};
        if (depth > kMaxValueDepth)
            return json{{"k", "deep"}};
        using type::TypeCode;
        if (!t->isGCTraced()) {
            switch (t->code()) {
            case TypeCode::Int32:
                return json{
                    {"k", "i32"},
                    {"v", static_cast<int64_t>(camel::core::rtdata::fromSlot<int32_t>(slot))}};
            case TypeCode::Int64:
                return json{
                    {"k", "i64"},
                    {"v", static_cast<int64_t>(camel::core::rtdata::fromSlot<int64_t>(slot))}};
            case TypeCode::Float32:
                return json{
                    {"k", "f32"},
                    {"bits",
                     hex64(std::bit_cast<uint32_t>(camel::core::rtdata::fromSlot<float>(slot)))}};
            case TypeCode::Float64:
                return json{
                    {"k", "f64"},
                    {"bits",
                     hex64(std::bit_cast<uint64_t>(camel::core::rtdata::fromSlot<double>(slot)))}};
            case TypeCode::Bool:
                return json{{"k", "bool"}, {"v", camel::core::rtdata::fromSlot<bool>(slot)}};
            case TypeCode::Void:
                return json{{"k", "void"}};
            default:
                return json{{"k", "scalar"}, {"bits", hex64(slot)}};
            }
        }
        if (slot == NullSlot)
            return json{{"k", "null"}};

        switch (t->code()) {
        case TypeCode::String: {
            const auto *text = camel::core::rtdata::fromSlot<const ::String *>(slot);
            if (text == nullptr)
                return json{{"k", "null"}};
            json bytes = json::array();
            for (char c : text->view())
                bytes.push_back(static_cast<unsigned char>(c));
            return json{{"k", "string"}, {"bytes", std::move(bytes)}};
        }
        case TypeCode::Array: {
            const auto *array = camel::core::rtdata::fromSlot<const ::Array *>(slot);
            auto *arrayType   = static_cast<type::ArrayType *>(t);
            if (array == nullptr)
                return json{{"k", "null"}};
            json elems = json::array();
            for (size_t i = 0; i < array->size(); ++i)
                elems.push_back(valueJson(arrayType->elemType(), array->getSlot(i), depth + 1));
            return json{{"k", "array"}, {"elems", std::move(elems)}};
        }
        case TypeCode::Tuple: {
            auto *tupleType = static_cast<type::TupleType *>(t);
            if (tupleType->isNullable()) {
                if (camel::core::rtdata::isNullWord(slot))
                    return json{{"k", "null"}};
                return json{
                    {"k", "nullable"},
                    {"value",
                     valueJson(
                         tupleType->payloadType(),
                         camel::core::rtdata::nullablePayload(slot),
                         depth + 1)}};
            }
            if (tupleType->isFallible()) {
                if (camel::core::rtdata::isErrorValue(slot)) {
                    return json{
                        {"k", "failed"},
                        {"error",
                         valueJson(
                             type::errorType(),
                             camel::core::rtdata::fallibleError(slot),
                             depth + 1)}};
                }
                return json{
                    {"k", "ok"},
                    {"value",
                     valueJson(
                         tupleType->payloadType(),
                         camel::core::rtdata::falliblePayload(slot),
                         depth + 1)}};
            }
            const auto *tuple = camel::core::rtdata::fromSlot<const ::Tuple *>(slot);
            if (tuple == nullptr)
                return json{{"k", "null"}};
            json elems = json::array();
            for (size_t i = 0; i < tupleType->size(); ++i)
                elems.push_back(valueJson(tupleType->typeAt(i), tuple->slotAt(i), depth + 1));
            return json{{"k", "tuple"}, {"elems", std::move(elems)}};
        }
        case TypeCode::Struct: {
            auto *structType   = static_cast<type::StructType *>(t);
            const auto *record = camel::core::rtdata::fromSlot<const ::Struct *>(slot);
            if (record == nullptr)
                return json{{"k", "null"}};
            json fields = json::array();
            for (size_t i = 0; i < structType->size(); ++i) {
                fields.push_back(
                    json{
                        {"name", std::string(structType->fieldName(i))},
                        {"value", valueJson(structType->typeAt(i), record->slotAt(i), depth + 1)}});
            }
            return json{{"k", "struct"}, {"fields", std::move(fields)}};
        }
        default:
            break;
        }

        if (const auto *enumType = type::asEnumType(t)) {
            const auto *variant =
                camel::core::rtdata::fromSlot<const camel::core::rtdata::Variant *>(slot);
            if (variant == nullptr)
                return json{{"k", "null"}};
            const size_t tag = variant->tag();
            json fields      = json::array();
            if (tag < enumType->variantCount()) {
                const type::EnumVariant &record = enumType->variant(tag);
                for (size_t i = 0; i < record.fieldTypes.size() && i < variant->fieldCount(); ++i)
                    fields.push_back(valueJson(record.fieldTypes[i], variant->get(i), depth + 1));
            }
            return json{{"k", "enum"}, {"tag", tag}, {"fields", std::move(fields)}};
        }

        if (const auto *collection = type::asCollectionType(t)) {
            const auto *table =
                camel::core::rtdata::fromSlot<const camel::core::rtdata::Table *>(slot);
            if (table == nullptr)
                return json{{"k", "null"}};
            // The shape of the tree is not observable (collection.h), so the entries are read
            // out and sorted: two dumps of one collection must not depend on it.
            std::vector<json> entries;
            std::vector<const camel::core::rtdata::Table *> work{table};
            while (!work.empty()) {
                const auto *leaf = work.back();
                work.pop_back();
                if (leaf == nullptr)
                    continue;
                if (!leaf->isLeaf()) {
                    for (size_t i = 0; i < leaf->count(); ++i)
                        work.push_back(leaf->children()[i]);
                    continue;
                }
                for (size_t i = 0; i < leaf->size(); ++i) {
                    json entry{
                        {"key", valueJson(collection->keyType(), leaf->keys()[i], depth + 1)}};
                    if (collection->isMap())
                        entry["value"] =
                            valueJson(collection->valueType(), leaf->values()[i], depth + 1);
                    entries.push_back(std::move(entry));
                }
            }
            std::sort(entries.begin(), entries.end(), [](const json &a, const json &b) {
                return a.dump() < b.dump();
            });
            return json{
                {"k", collection->isMap() ? "map" : "set"},
                {"entries", std::move(entries)}};
        }

        if (t->code() == type::TypeCode::Function) {
            const auto *function = camel::core::rtdata::fromSlot<const ::Function *>(slot);
            if (function == nullptr)
                return json{{"k", "null"}};
            const auto *graph = function->graph();
            auto found           = graphIds_.find(graph);
            return json{
                {"k", "func"},
                {"graph", found == graphIds_.end() ? json(nullptr) : json(found->second)}};
        }

        // A value the core does not know by structure: its printed text is the stable part.
        std::ostringstream text;
        camel::core::rtdata::printSlot(text, slot, t);
        return json{{"k", "opaque"}, {"text", text.str()}};
    }

    // ---- nodes ----------------------------------------------------------------------------

    json inputsJson(GCGraph *graph, gc_node_ref_t ref) {
        json inputs    = json::array();
        const auto add = [&](const char *kind, auto values) {
            for (size_t i = 0; i < values.size(); ++i) {
                const std::string *source = nodeIdOf(graph, values[i]);
                inputs.push_back(
                    json{
                        {"kind", kind},
                        {"slot", i},
                        {"source", source == nullptr ? json(nullptr) : json(*source)}});
            }
        };
        add("normal", graph->normInputsOf(ref));
        // The values a closure captured sit in the with inputs in the order of the capture table,
        // which is the order the source captured them in: spelling. The slot the document prints is
        // the value's rank in the canonical order -- the same rank the bound graph's capture port
        // has -- so two programs that captured the same values in the other order write one
        // document (design principles 9, "the graph interface does not see the spelling").
        if (isClosureFill(graph, ref)) {
            std::vector<std::pair<uint32_t, gc_node_ref_t>> slots;
            const auto withs = graph->withInputsOf(ref);
            slots.reserve(withs.size());
            for (gc_node_ref_t input : withs)
                slots.emplace_back(numberOf(graph, input), input);
            std::stable_sort(slots.begin(), slots.end(), [](const auto &a, const auto &b) {
                return a.first < b.first;
            });
            for (size_t i = 0; i < slots.size(); ++i) {
                const std::string *source = nodeIdOf(graph, slots[i].second);
                inputs.push_back(
                    json{
                        {"kind", "context"},
                        {"slot", i},
                        {"source", source == nullptr ? json(nullptr) : json(*source)}});
            }
        } else {
            add("context", graph->withInputsOf(ref));
        }
        // The two ordering edges are not ports and have no role (edges.cn.md 1.5), so what they
        // carry is the kind and, as the slot, their place in the graph's own list. They are the
        // reduced ones: what equivalence is defined on is the order no data path or other
        // ordering path already implies (docs/technical/gir-interchange.md).
        const Ordering &ordering = orderingOf(graph);
        // The writes a region's exit GATE waits for are siblings: nothing joins them (design
        // principles 3.1), so their place in the GATE's list is the order the source wrote them
        // in -- spelling, for the same reason a capture table's order is. The slot the document
        // prints is the node's rank in the canonical order, which `CanonicalWalk` arranges as one
        // tie group, so two writings that swap two such lines write one document.
        auto syncs = edgesOfNode(ordering.sync, ref);
        if (graph->node(ref) != nullptr &&
            graph->view().kindOf(ref) == camel::graph::NodeKind::Gate && syncs.size() > 1) {
            std::stable_sort(syncs.begin(), syncs.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
                return numberOf(graph, a) < numberOf(graph, b);
            });
        }
        add("sync", syncs);
        add("order", edgesOfNode(ordering.order, ref));
        return inputs;
    }

    json payloadJson(GCGraph *graph, gc_node_ref_t ref, const GCNode &node) {
        // The kind is the view's; the seven kinds without a payload are written out instead of a
        // `default:`, so a kind added later stops the build here (-Wswitch).
        switch (graph->view().kindOf(ref)) {
        case camel::graph::NodeKind::Pick: {
            const auto *body = graph->nodeBodyAs<GCPickBody>(ref);
            if (body == nullptr)
                return nullptr;
            return json{{"arms", body->armCount}};
        }
        case camel::graph::NodeKind::Call:
            return json{{"call", "indirect"}};
        case camel::graph::NodeKind::Oper: {
            const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
            if (body == nullptr)
                return nullptr;
            const auto *semantics = camel::core::OperatorTable::instance().semantics(body->oper);
            return json{
                {"op",
                 semantics != nullptr ? semantics->key.toString() : std::string(body->uri())}};
        }
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Port:
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
        case camel::graph::NodeKind::Gate:
            return nullptr;
        }
    }

    json loopJson(GCGraph *graph, gc_node_ref_t ref) {
        json loop{
            {"kind", camel::core::loopKindName(graph->loopKindOf(ref))},
            {"collectionCount", graph->loopCollectionCountOf(ref)}};
        // Where the elements come from, when it is not an array: the interval of `for i in a..b`,
        // which the compiler fuses (design principles 4.2, LoopIterableForm::Interval). An array
        // is what every other loop iterates, and is left out as the other defaults are.
        if (graph->loopIterableFormOf(ref) == camel::core::LoopIterableForm::Interval) {
            loop["iterable"] = "interval";
        }
        // A loop names no graph: its condition and its body are regions of this graph.
        const uint32_t conditionRegion = graph->loopRegionOf(ref, GCRegionKind::LoopCond);
        const uint32_t filterRegion    = graph->loopRegionOf(ref, GCRegionKind::LoopFilter);
        const uint32_t bodyRegion      = graph->loopRegionOf(ref, GCRegionKind::LoopBody);
        if (conditionRegion != 0)
            loop["conditionRegion"] = canonicalRegionOf(graph, conditionRegion);
        if (filterRegion != 0)
            loop["filterRegion"] = canonicalRegionOf(graph, filterRegion);
        if (bodyRegion != 0)
            loop["bodyRegion"] = canonicalRegionOf(graph, bodyRegion);
        return loop;
    }

    /// An EACH node's payload: how its rounds join, and where the elements come from when it is not
    /// an array. Its body is a region like a loop's and so is the condition of a comprehension's
    /// `if`, and it names no graph either -- so what it is has to be written here, or two
    /// repetitions whose rounds join differently would be one document.
    json eachJson(GCGraph *graph, gc_node_ref_t ref) {
        const GCEachBody body = graph->eachBodyOf(ref);
        // The join's own four words, and the space: two graphs that differ in either are two
        // documents, which is what this form is for.
        json each{
            {"join", eachJoinName(body.join)},
            {"space", body.spaceForm == 1 ? "range" : "array"}};
        const uint32_t conditionRegion = graph->loopRegionOf(ref, GCRegionKind::EachCond);
        const uint32_t bodyRegion      = graph->loopRegionOf(ref, GCRegionKind::EachBody);
        if (conditionRegion != 0)
            each["conditionRegion"] = canonicalRegionOf(graph, conditionRegion);
        if (bodyRegion != 0)
            each["bodyRegion"] = canonicalRegionOf(graph, bodyRegion);
        return each;
    }

    json nodeJson(GCGraph *graph, gc_node_ref_t ref, const GCNode &node) {
        json value{
            {"id", nodeIdOf(graph, ref) ? *nodeIdOf(graph, ref) : std::string()},
            {"kind", camel::passes::gir::recordType(*graph, ref)},
            {"type", addType(camel::passes::gir::nodeStaticSlotType(graph, node))},
            {"inputs", inputsJson(graph, ref)}};
        const uint32_t region = canonicalRegionOf(graph, graph->nodeRegion(ref));
        if (region != 0)
            value["region"] = region;
        const auto facts = camel::core::tag::factsOf(*graph, ref);
        if (facts.tags != attr::kNoAttrs)
            value["attrs"] = attrsJson(facts.tags);
        if (facts.permissions != 0)
            value["perms"] = facts.permissions;
        // The kind is the view's; a removed place is handled inside the Data arm, because the
        // view answers Data for it and its own bytes are not a value to print.
        switch (graph->view().kindOf(ref)) {
        case camel::graph::NodeKind::Port: {
            const auto info = camel::passes::gir::portInfo(graph, ref);
            // A capture port's own index is where it sits in the capture table, which is the order
            // the source captured the values in: the document prints its rank in the canonical
            // order instead, which is the rank the binder's slot has of it.
            const auto &ranks = captureRanks(graph);
            const auto at     = ranks.find(ref);
            value["param"] =
                json{{"kind", info.kind},
                     {"index", at == ranks.end() ? info.index : static_cast<size_t>(at->second)}};
            break;
        }
        case camel::graph::NodeKind::Func: {
            const auto *callee    = program_.calleeOf(program_.tableForGraph(*graph), *graph, ref);
            value["callee"]       = callee == nullptr ? json(nullptr) : json(graphIds_.at(callee));
            break;
        }
        case camel::graph::NodeKind::Loop:
            value["loop"] = loopJson(graph, ref);
            break;
        case camel::graph::NodeKind::Each:
            value["each"] = eachJson(graph, ref);
            break;
        case camel::graph::NodeKind::Data: {
            // A removed place is not a Data record, whatever the view answers for it; the old
            // `default:` arm printed nothing for one, and the record's bytes keep what they were.
            if (!graph->view().contains(ref))
                break;
            if (node.dataIndex < 0) {
                auto *type         = camel::passes::gir::nodeStaticSlotType(graph, node);
                const auto slots   = graph->staticSlots();
                const size_t index = static_cast<size_t>(-node.dataIndex);
                if (index < slots.size())
                    value["value"] = valueJson(type, slots[index], 0);
                if (type != nullptr && type->code() == type::TypeCode::Function) {
                    const auto *function =
                        camel::core::rtdata::fromSlot<const ::Function *>(slots[index]);
                    if (function != nullptr) {
                        const auto *callee = function->graph();
                        auto found            = graphIds_.find(callee);
                        if (found != graphIds_.end())
                            value["callee"] = found->second;
                    }
                }
            }
            break;
        }
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Call:
        case camel::graph::NodeKind::Oper:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Join:
        case camel::graph::NodeKind::Gate:
            break;
        }
        json payload = payloadJson(graph, ref, node);
        if (!payload.is_null())
            value["payload"] = std::move(payload);
        return value;
    }

    // ---- regions --------------------------------------------------------------------------

    json regionJson(GCGraph *graph, uint32_t id, uint32_t original, const GCRegion &region) {
        json value{{"id", id}, {"kind", regionKindName(region.kind)}, {"index", region.index}};
        value["parent"] = canonicalRegionOf(graph, region.parent);
        if (region.owner != kInvalidNodeRef) {
            if (const std::string *owner = nodeIdOf(graph, region.owner))
                value["owner"] = *owner;
        }
        if (region.result != kInvalidNodeRef) {
            if (const std::string *result = nodeIdOf(graph, region.result))
                value["result"] = *result;
        }
        json ports = json::array();
        for (gc_node_ref_t port : graph->regionPorts(original)) {
            const std::string *node = nodeIdOf(graph, port);
            ports.push_back(node == nullptr ? json(nullptr) : json(*node));
        }
        if (!ports.empty())
            value["ports"] = std::move(ports);
        if (region.params != nullptr) {
            json with = json::array();
            json norm = json::array();
            for (size_t i = 0; i < region.params->withTypesCount(); ++i)
                with.push_back(addType(region.params->withTypeAt(i)));
            for (size_t i = 0; i < region.params->normTypesCount(); ++i)
                norm.push_back(addType(region.params->normTypeAt(i)));
            value["params"] = json{{"with", std::move(with)}, {"norm", std::move(norm)}};
        }
        if (region.kind == GCRegionKind::Atomic) {
            // What the block locks, by the names the dump shows: the ports and parameter types
            // above are how the region stores it (runtime/atomic_region.h).
            json locks = json::array();
            for (const auto &lock : atomicLocksOf(*graph, original))
                locks.push_back(lock.name);
            value["locks"] = std::move(locks);
        }
        if (region.attrs != attr::kNoAttrs)
            value["attrs"] = attrsJson(region.attrs);
        return value;
    }

    // ---- graphs ---------------------------------------------------------------------------

    /// The graph the root's entry call names: a best-effort read of the exit chain (it keeps the
    /// entry chain instead of hoisting it; see the file comment).
    json entryGraphJson() {
        if (root_ == nullptr)
            return nullptr;
        const auto nodeId = root_->exitNodeRef();
        if (nodeId == kInvalidNodeRef)
            return nullptr;
        std::vector<gc_node_ref_t> work{nodeId};
        std::unordered_map<gc_node_ref_t, bool> seen;
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            if (!seen.emplace(ref, true).second)
                continue;
            const GCNode *node = root_->node(ref);
            if (node == nullptr || !root_->view().contains(ref))
                continue;
            if (root_->view().kindOf(ref) == camel::graph::NodeKind::Call) {
                std::vector<gc_node_ref_t> callInputs;
                for (gc_node_ref_t input : root_->normInputsOf(ref))
                    callInputs.push_back(input);
                // A function value reaches a call as a context input when it is the callee of a
                // plain call (`main()` reads no capture, so it arrives as a with input).
                for (gc_node_ref_t input : root_->withInputsOf(ref))
                    callInputs.push_back(input);
                for (gc_node_ref_t input : callInputs) {
                    const GCNode *source = root_->node(input);
                    if (source == nullptr)
                        continue;
                    if (root_->view().contains(input) &&
                        root_->view().kindOf(input) == camel::graph::NodeKind::Data &&
                        source->dataIndex < 0) {
                        // Only a slot typed as a function names a graph. The walk from the exit
                        // crosses every node that carries the entry chain, and the static area
                        // holds the ordinary constants as well (a call's literal argument is a
                        // Data node with a negative index), so the type has to be asked for the
                        // way version 1 asks: a slot that is not a function is not a callee.
                        const auto *slotType =
                            camel::passes::gir::nodeStaticSlotType(root_, *source);
                        if (slotType == nullptr || slotType->code() != type::TypeCode::Function)
                            continue;
                        const auto slots   = root_->staticSlots();
                        const size_t index = static_cast<size_t>(-source->dataIndex);
                        if (index >= slots.size())
                            continue;
                        const auto *function =
                            camel::core::rtdata::fromSlot<const ::Function *>(slots[index]);
                        if (function == nullptr)
                            continue;
                        auto found = graphIds_.find(function->graph());
                        if (found != graphIds_.end())
                            return found->second;
                    }
                }
            }
            for (gc_node_ref_t input : root_->normInputsOf(ref))
                work.push_back(input);
            for (gc_node_ref_t input : root_->withInputsOf(ref))
                work.push_back(input);
        }
        return nullptr;
    }

    json graphJson(GCGraph *graph) {
        buildCanonicalRegions(graph);
        json value{
            {"id", graphIds_.at(graph)},
            {"signature", addType(graph->funcType())},
            {"nodes", json::array()},
            {"regions", json::array()},
            {"normalPorts", json::array()},
            {"contextPorts", json::array()},
            {"capturePorts", json::array()}};
        if (graph == root_)
            value["root"] = true;
        for (gc_node_ref_t ref : nodeOrder_.at(graph)) {
            const auto *node = graph->node(ref);
            if (node == nullptr)
                continue;
            value["nodes"].push_back(nodeJson(graph, ref, *node));
        }
        for (uint32_t r = 1; r < graph->regionCount(); ++r) {
            const GCRegion *region = graph->region(r);
            if (region == nullptr || region->kind == GCRegionKind::Dead ||
                region->kind == GCRegionKind::Inline || region->kind == GCRegionKind::Block)
                continue;
            value["regions"].push_back(regionJson(graph, canonicalRegionOf(graph, r), r, *region));
        }
        const auto pushPorts = [&](const char *field, auto ports) {
            for (gc_node_ref_t port : ports) {
                const std::string *node = nodeIdOf(graph, port);
                value[field].push_back(node == nullptr ? json(nullptr) : json(*node));
            }
        };
        pushPorts("normalPorts", graph->normPorts());
        pushPorts("contextPorts", graph->withPorts());
        // The capture table's order is the order the source captured the values in: the ports are
        // written in the canonical order instead.
        {
            std::vector<gc_node_ref_t> captures(graph->closureNodes().begin(), graph->closureNodes().end());
            std::stable_sort(captures.begin(), captures.end(), [&](gc_node_ref_t a, gc_node_ref_t b) {
                return numberOf(graph, a) < numberOf(graph, b);
            });
            pushPorts("capturePorts", captures);
        }
        const gc_node_ref_t exit = graph->exitNodeRef();
        if (const std::string *node = nodeIdOf(graph, exit))
            value["exit"] = *node;
        else
            value["exit"] = nullptr;
        return value;
    }
};

} // namespace

std::string dumpCanonicalRuntimeGraph(const Program &program, GCGraph *root) {
    if (!root || !root->hasNodePayload())
        return {};
    return CanonicalDocument(program, root).dump();
}