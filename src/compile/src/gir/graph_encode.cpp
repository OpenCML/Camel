// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * DraftGraphBuilder -> GCGraph encoding.
 *
 * Compile-time GIR lives entirely on the builder and the draft, and the frozen graph is
 * built from that draft: there is no second draft, the nodes the graph has are the draft's own
 * (the part its roots reach), and every byte of the payload comes out of the draft itself.
 * - collect the reachable compile graph tree
 * - take each compile draft's live nodes and the payload shape they make
 * - preallocate all GCGraph memory so self/cyclic references have stable addresses
 * - canonicalize static slots from compile StaticFunction objects to runtime Function objects
 * - emit final immutable GCGraph payloads in one pass
 */

#include "camel/compile/gir/encode.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/reachable.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/mm.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/conv.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/composite.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/callee_graph_of.h"
#include "camel/graph/draft_view.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/control.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/log.h"
#include "graph/consistency.h"
#include "runtime/graph_build.h"
#include "runtime/graph_validate.h"

#include <algorithm>

#include <cstring>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::gir {

const void *compileGraphOpaque(const graph_ptr_t &graph) { return graph ? graph.get() : nullptr; }

namespace {

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::runtime::createGraphDebugRecord;
using camel::runtime::describeDraftNativePayload;
using camel::runtime::emitDraftNativePayload;
using camel::runtime::GCCallBody;
using camel::runtime::GCGraph;
using camel::runtime::GCGraphBuildAccess;
using camel::runtime::GCGraphPayloadShape;
using camel::runtime::GCGraphRef;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::GCPickBody;
using camel::runtime::shouldTraverseStaticSlotType;
using camel::runtime::validateRuntimeGraphPayload;

/// The program's storage for the runtime copies of compile-time static slot values.
///
/// A static slot value is part of the program's static area, not a value the plan counts: a caller
/// that gives back a returned value must not take the last count of a static string and free it.
/// These copies live in the value space so the program's graph traces them like any other value it
/// reaches and the collector reclaims them in mark-sweep, but their storage source is static: they
/// have no count, exactly as the compile-time graph arena's values have none.
class ProgramStaticValueAllocator final : public camel::core::mm::IAllocator {
  public:
    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
        return camel::core::mm::autoSpace().alloc(size, align);
    }
    void free(void *payload, size_t payloadSize) override {
        camel::core::mm::autoSpace().free(payload, payloadSize);
    }
    bool isStaticValueStorage() const noexcept override { return true; }
    void noteFinalizable(void *payload) override {
        camel::core::mm::autoSpace().noteFinalizable(payload);
    }
    void forgetFinalizable(void *payload) override {
        camel::core::mm::autoSpace().forgetFinalizable(payload);
    }
    void noteBlockHeld(camel::core::rtdata::Object *owner, camel::core::mm::Block *block) override {
        camel::core::mm::autoSpace().noteBlockHeld(owner, block);
    }
    bool contains(void *ptr) const override { return camel::core::mm::autoSpace().contains(ptr); }
    size_t available() const override { return camel::core::mm::autoSpace().available(); }
};

ProgramStaticValueAllocator &programStaticValues() {
    // The values can outlive the encoding, so their allocator must outlive it too; the value
    // spaces themselves are process-lifetime singletons for the same reason.
    static auto *allocator = new ProgramStaticValueAllocator();
    return *allocator;
}

bool canEncodeRuntimeStaticSlotType(Type *type) {
    if (type == nullptr || type->code() == TypeCode::Ref) {
        return false;
    }
    if (type->isComposite() && !static_cast<camel::core::type::CompositeType *>(type)->resolved()) {
        return false;
    }
    return true;
}

/// The environment-table key a function value over `graph` is written by, or kEmptySym for a graph
/// the tables do not name. This is the one place a function value's name is decided: the reference
/// table's entry and the runtime value's name both come from here.
///
/// The key names the target function by module, qualified name and declared signature (the
/// signature the declaration writes), the same key a by-name direct call takes; a graph the tables
/// name -- a top-level function or generic instance -- is written by name, and every other graph (a
/// lambda, a nested graph, a transform's graph) by value. The name is read at the encode off the
/// program's environment rows (`Builder::environmentKeysByGraph`), so a value made while its
/// target is still unbuilt names the key the built target has too.
camel::core::SymId functionValueName(
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
    const graph_ptr_t &graph) {
    if (directCalleeKeys == nullptr || graph == nullptr) {
        return camel::core::kEmptySym;
    }
    const auto found = directCalleeKeys->find(graph->graphId());
    if (found == directCalleeKeys->end() || found->second.empty()) {
        return camel::core::kEmptySym;
    }
    return camel::core::internSymbol(found->second);
}

/// A graph a compile graph's static area names has to be a graph of the program it is encoded in,
/// except for a value a value-level transform answered while the graph was built: that graph is in
/// the transform's own program (StaticProgramFunction, compile/gir/static_function.h), already
/// encoded there, and the call goes through the value's program rather than this program's table --
/// which is why the Structure tier asks the value's program before it asks the table
/// (src/kernel/runtime/graph.cpp).
void collectCompileStaticGraphRefsRecursive(
    std::vector<graph_ptr_t> &refs, std::vector<GCGraphRef> &namedRefs,
    std::vector<graph_ptr_t> &namedTargets,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys, slot_t slot,
    Type *type, std::unordered_set<const Object *> &visited) {
    if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
        return;
    }

    Object *object = fromSlot<Object *>(slot);
    if (!object || !visited.insert(object).second) {
        return;
    }

    switch (type->code()) {
    case TypeCode::Function: {
        // A value of a compile graph refers to that graph, which this program encodes (and which
        // is thereby a graph this program holds). A value of another program's graph is not
        // encoded here -- it was encoded in the program the transform built it in, before this
        // program ran -- and it is not a reference of this program either: the value names the
        // program that holds it, and that is where a call enters (StaticProgramFunction).
        if (!isStaticFunction(object)) {
            break;
        }
        auto *func = fromSlot<StaticFunction *>(slot);
        if (func && func->graph()) {
            const camel::core::SymId name = functionValueName(directCalleeKeys, func->graph());
            if (name != camel::core::kEmptySym) {
                // A function constant by name: the entry names the environment-table key, and the
                // graph is the one the name resolves to. The graph is still a compile graph of
                // this program and is encoded with the rest; only the reference is by name.
                const bool known = std::ranges::any_of(namedRefs, [&](const GCGraphRef &entry) {
                    return entry.name == name;
                });
                if (!known) {
                    namedRefs.push_back(
                        GCGraphRef{
                            .id    = camel::runtime::kInvalidGraphId,
                            .name  = name,
                            .roles = camel::runtime::kGraphRefStatic});
                }
                if (std::ranges::find(namedTargets, func->graph()) == namedTargets.end()) {
                    namedTargets.push_back(func->graph());
                }
            } else if (std::ranges::find(refs, func->graph()) == refs.end()) {
                refs.push_back(func->graph());
            }
        }
        if (func && func->tuple()) {
            auto *tupleType = const_cast<TupleType *>(func->tupleType());
            for (size_t i = 0; i < tupleType->size(); ++i) {
                collectCompileStaticGraphRefsRecursive(
                    refs,
                    namedRefs,
                    namedTargets,
                    directCalleeKeys,
                    func->tuple()->get<slot_t>(i),
                    tupleType->typeAt(i),
                    visited);
            }
        }
    } break;
    case TypeCode::Tuple: {
        auto *tuple     = fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            collectCompileStaticGraphRefsRecursive(
                refs,
                namedRefs,
                namedTargets,
                directCalleeKeys,
                tuple->get<slot_t>(i),
                tupleType->typeAt(i),
                visited);
        }
    } break;
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        for (size_t i = 0; i < array->size(); ++i) {
            collectCompileStaticGraphRefsRecursive(
                refs,
                namedRefs,
                namedTargets,
                directCalleeKeys,
                array->get<slot_t>(i),
                arrayType->elemType(),
                visited);
        }
    } break;
    case TypeCode::Struct: {
        auto *st         = fromSlot<::Struct *>(slot);
        auto *structType = static_cast<StructType *>(type);
        for (size_t i = 0; i < structType->size(); ++i) {
            collectCompileStaticGraphRefsRecursive(
                refs,
                namedRefs,
                namedTargets,
                directCalleeKeys,
                st->get<slot_t>(i),
                structType->typeAt(i),
                visited);
        }
    } break;
    default:
        // A Map or a Set is a container of typed slots too.
        if (const auto *coll = camel::core::type::asCollectionType(type)) {
            camel::core::rtdata::table::forEachSlot(
                fromSlot<camel::core::rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, Type *innerType) {
                    collectCompileStaticGraphRefsRecursive(
                        refs,
                        namedRefs,
                        namedTargets,
                        directCalleeKeys,
                        inner,
                        innerType,
                        visited);
                });
        }
        break;
    }
}

/// Which static slots the listed live nodes of a compile graph read: `live[i]` holds when some node
/// of `liveNodes` names static slot i (a node whose dataIndex is the negative slot number). A slot
/// no listed node reads holds no value in the runtime graph and names no graph: the reference table
/// and the emitted static area are both made from this one table, so what is emitted and what is
/// listed agree. The commit side of the same rule is the draft's own live slots
/// (`src/kernel/runtime/draft_session.cpp#liveStaticSlots`), over the nodes a commit emits.
std::vector<bool>
liveStaticSlotTable(const graph_ptr_t &source, std::span<const draft_node_ref_t> liveNodes) {
    std::vector<bool> live(source->view().staticSlots().size(), false);
    for (const draft_node_ref_t sourceId : liveNodes) {
        const auto *header = source->view().header(sourceId);
        if (header == nullptr || header->dataIndex >= 0) {
            continue;
        }
        const size_t slot = static_cast<size_t>(-static_cast<int64_t>(header->dataIndex));
        if (slot < live.size()) {
            live[slot] = true;
        }
    }
    return live;
}

/// The graphs a compile graph refers to statically: the graphs of Function values held in the
/// static slots its own live nodes read -- the ones that are graphs of this program, and only
/// those. `live` is the table `liveStaticSlotTable` made from the same live nodes the static area
/// is emitted for; a slot no live node of this graph reads is not a reference of this graph: the
/// module root's static slots also hold the values the spliced unit top graphs read (a function
/// value a top node passed on), and a commit re-encodes the root from the slots its own nodes use,
/// so reading every slot here would make the root name graphs a commit drops
/// (`src/kernel/runtime/draft_session.cpp#collectDraftStaticGraphRefs`). Sizing and emission
/// must agree on this list.
std::vector<graph_ptr_t> staticGraphRefsOf(
    const graph_ptr_t &source, const std::vector<bool> &live, std::vector<GCGraphRef> &namedRefs,
    std::vector<graph_ptr_t> &namedTargets,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys) {
    std::vector<graph_ptr_t> refs;
    std::unordered_set<const Object *> visited;
    const auto staticTypes = source->view().staticSlotTypes();
    const auto staticSlots = source->view().staticSlots();
    for (size_t i = 1; i < staticSlots.size() && i < staticTypes.size(); ++i) {
        if (!live[i]) {
            continue;
        }
        collectCompileStaticGraphRefsRecursive(
            refs,
            namedRefs,
            namedTargets,
            directCalleeKeys,
            staticSlots[i],
            staticTypes[i],
            visited);
    }
    return refs;
}

struct PreparedGraph {
    graph_ptr_t source;
    /// The runtime graph's identity, taken before anything can refer to the graph.
    camel::runtime::GraphId runtimeId = camel::runtime::kInvalidGraphId;
    /// The draft nodes the runtime graph is built from, sorted: the part of the graph's own draft
    /// that its entry, exit, output, return, ports and closure nodes reach. The runtime graph is
    /// built from these and nothing is copied into a draft of its own.
    std::vector<draft_node_ref_t> liveNodes;
    /// The static slots those live nodes read; the static area and the reference table are both
    /// built from it (`liveStaticSlotTable`). A slot outside it keeps its place and type and holds
    /// no value.
    std::vector<bool> liveStaticSlots;
    std::vector<slot_t> staticSlots;
    GCGraphPayloadShape payloadShape;
    /// The graph's reference table, built once before allocation and used for the payload too.
    std::vector<camel::runtime::GCGraphRef> refs;
    std::unordered_map<camel::runtime::GraphId, camel::core::SymId> directNameByTarget;
    void *memory     = nullptr;
    size_t bytes     = 0;
    GCGraph *runtime = nullptr;
    bool constructed = false;
    /// This graph was bound into the program by the caller before the encode (`preloaded`): it is
    /// not built from its compile graph, and every step that builds, binds or compares the graphs
    /// of the encode leaves it alone.
    bool preloaded = false;
};

/// The nodes of `prepared`'s draft that its runtime graph is built from, in the form the payload
/// functions take (see describeDraftNativePayload): a graph of no node is still a subset of the
/// draft, not "every node of it".
std::optional<std::span<const draft_node_ref_t>> liveNodesOf(const PreparedGraph &prepared) {
    return std::span<const draft_node_ref_t>{prepared.liveNodes};
}

class EncodeSession {
  public:
    EncodeSession(
        graph_ptr_t rootGraph, camel::runtime::Program &program,
        camel::runtime::GraphIdAllocator *freshIds,
        const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
        const std::vector<graph_ptr_t> *extraRoots,
        const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded,
        bool placeholderBodiesLoadLater, bool deferFunctionStatics = false,
        std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers     = nullptr,
        const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers = nullptr,
        const std::string *rootModule                                        = nullptr,
        const std::vector<graph_ptr_t> *rootSubGraphs                        = nullptr)
        : rootGraph_(std::move(rootGraph)), program_(program), freshIds_(freshIds),
          directCalleeKeys_(directCalleeKeys), extraRoots_(extraRoots), preloaded_(preloaded),
          placeholderBodiesLoadLater_(placeholderBodiesLoadLater),
          deferFunctionStatics_(deferFunctionStatics), encodedNumbers_(encodedNumbers),
          fixedNumbers_(fixedNumbers), rootModule_(rootModule), rootSubGraphs_(rootSubGraphs) {}

    void run() {
        GUARD(rootGraph_ != nullptr, "Cannot encode a null compile graph.");
        // A graph the program holds besides what the entry reaches -- a unit's declared
        // functions -- is a root of its own: its closure joins the entry's, and a graph both
        // reach is encoded once.
        std::vector<graph_ptr_t> reachable;
        std::unordered_set<DraftGraphBuilder *> kept;
        const auto addReachable = [&](const graph_ptr_t &from) {
            forEachReachableGraph(
                from,
                [&](const graph_ptr_t &graph) {
                    if (kept.insert(graph.get()).second) {
                        reachable.push_back(graph);
                    }
                },
                from.get() == rootGraph_.get() ? rootSubGraphs_ : nullptr);
        };
        addReachable(rootGraph_);
        if (extraRoots_ != nullptr) {
            for (const graph_ptr_t &extra : *extraRoots_) {
                addReachable(extra);
            }
        }
        // A graph a cache hit left a declaration placeholder has no body to encode: only the
        // entry program's own encode may meet one, because its bodies are loaded into the program
        // after the encode at the declarations' numbers (`placeholderBodiesLoadLater`). A program
        // of its own -- a rule instance's, a definition's, a pass's -- is encoded with the bodies
        // already loaded and takes them from `preloaded`; it never receives a body later, so a
        // placeholder reaching this encode outside `preloaded` is the compiler's own error, not a
        // cache miss.
        if (!placeholderBodiesLoadLater_) {
            for (const graph_ptr_t &graph : reachable) {
                if (preloaded_ != nullptr && preloaded_->contains(graph.get())) {
                    continue; // the caller bound its body into this program before the encode
                }
                GUARD(
                    !graph->isCachedPlaceholder(),
                    std::format(
                        "The graph '{}' of unit '{}' is a declaration a cache hit left without a "
                        "body, and this program is encoded with the bodies loaded before it, not "
                        "after: its caller would enter an empty graph.",
                        graph->name(),
                        graph->cachedPlaceholderUnit()));
            }
        }
        CAMEL_LOG_INFO_S("GIREncode", "Encoding {} compile graphs.", reachable.size());
        prepared_.reserve(reachable.size());
        for (const auto &graph : reachable) {
            // A graph the caller bound from a unit's body before this encode is that bound graph:
            // it is never built from its compile graph (a declaration the hit left a placeholder).
            if (preloaded_ != nullptr) {
                const auto bound = preloaded_->find(graph.get());
                if (bound != preloaded_->end()) {
                    GUARD(bound->second != nullptr, "A preloaded graph cannot be null.");
                    PreparedGraph prepared;
                    prepared.source      = graph;
                    prepared.runtime     = bound->second;
                    prepared.runtimeId   = bound->second->id();
                    prepared.constructed = true;
                    prepared.preloaded   = true;
                    prepared_.push_back(std::move(prepared));
                    continue;
                }
            }
            prepared_.push_back(prepareGraph(graph));
        }
        for (auto &prepared : prepared_) {
            preparedBySource_.emplace(prepared.source.get(), &prepared);
            if (runtime::isValid(prepared.source->graphId())) {
                preparedById_.emplace(prepared.source->graphId(), &prepared);
            }
        }
        // The creator's table module travels with the graph into this program: record it at the
        // runtime id the graph takes here, so a program of its own (whose graphs get fresh ids)
        // reads the same record as the program that compiled it. A preloaded body keeps its
        // manifest row.
        for (const PreparedGraph &prepared : prepared_) {
            if (!prepared.preloaded && prepared.source != nullptr &&
                !prepared.source->tableModule().empty()) {
                camel::runtime::ProgramEnvTables(program_).recordGraphTableModule(
                    prepared.runtimeId,
                    prepared.source->tableModule());
            }
        }
        try {
            preallocateRuntimeGraphs();
            if (encodedNumbers_ != nullptr) {
                // Where each compile graph of this encode landed in the program: a program of its
                // own gives its graphs fresh numbers, and a caller that encodes the roots after
                // loading bodies resolves a by-name function constant through this map when the
                // entry program's number is not the graph's number here.
                for (const PreparedGraph &prepared : prepared_) {
                    if (prepared.source != nullptr &&
                        runtime::isValid(prepared.source->graphId()) &&
                        runtime::isValid(prepared.runtimeId)) {
                        (*encodedNumbers_)[static_cast<std::uint32_t>(
                            runtime::toValue(prepared.source->graphId()))] =
                            static_cast<std::uint32_t>(runtime::toValue(prepared.runtimeId));
                    }
                }
            }
            for (auto &prepared : prepared_) {
                patchPreparedFuncPayloads(prepared);
            }
            // Every graph is built in its own memory before any is bound into the program: the
            // encoder resolves the new versions through its own prepared set, and the program's
            // table holds only built graphs.
            for (size_t i = 0; i < prepared_.size(); ++i) {
                PreparedGraph &prepared = prepared_[i];
                if (prepared.preloaded) {
                    // Bound by the caller before this encode: nothing is built or bound for it.
                    constructedCount_ = i + 1;
                    continue;
                }
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Finalize runtime graph '{}'.",
                    prepared.source->name());
                finalizeRuntimeGraph(prepared);
                prepared.constructed = true;
                constructedCount_    = i + 1;
            }
            for (size_t i = 0; i < prepared_.size(); ++i) {
                boundCount_ = i + 1;
                if (!prepared_[i].preloaded) {
                    program_.bind(prepared_[i].runtimeId, prepared_[i].runtime);
                }
            }
            program_.setRoot(resolvePreparedGraph(rootGraph_)->runtime);
            for (auto &prepared : prepared_) {
                if (prepared.preloaded) {
                    continue; // the link that bound it already validated it
                }
                camel::runtime::validateGraphForEdit(
                    program_,
                    prepared.runtime,
                    camel::runtime::GraphValidationTier::Values);
            }
            for (auto &prepared : prepared_) {
                if (prepared.preloaded) {
                    continue;
                }
                camel::runtime::validateGraphForEdit(
                    program_,
                    prepared.runtime,
                    camel::runtime::GraphValidationTier::Structure);
            }
            // One graph, read twice through the view (kernel/graph/graph_view.h) -- once as the
            // draft it was built as and once as the frozen graph it was encoded to -- and the two
            // answers have to be the same answer. This is not a reading and not a switch: the face
            // is either a face or a second model of the graph, so a graph whose two readings
            // disagree is refused. It is asked of every graph of every program, which is the widest
            // form the claim can take -- a program that compiles has had it asked and answered.
            //
            // A callee held by value is a `Graph *`, and the one table that holds those graphs is
            // the program's: that is why the resolver casts what `Program::graph` answers
            // (callee_graph_of.h says the same thing beside the type). A direct call to a table
            // entry is held by name on the frozen side; `calleeNamed` below names that rule.
            const camel::graph::CalleeGraphOf calleeGraphOf =
                [this](camel::runtime::GraphId id) -> const camel::graph::Graph * {
                return program_.graph(id);
            };
            for (auto &prepared : prepared_) {
                if (prepared.runtime == nullptr || prepared.preloaded) {
                    continue;
                }
                const auto transaction =
                    camel::runtime::GraphTransaction::borrow(prepared.source->view());
                const camel::graph::DraftGraphAdapter draftView(
                    *transaction,
                    prepared.liveNodes,
                    calleeGraphOf);
                const camel::graph::FrozenGraphAdapter frozenView(*prepared.runtime, calleeGraphOf);
                // The one rule that makes the two readings differ on purpose, named to the check
                // rather than read out of it: the encoder writes no order edge into a node that
                // arranges itself freely (`nodeTakesNoOrder`, camel/runtime/graph.h), while the
                // draft keeps the edge it was built with (consistency.h says the same).
                const auto &frozenGraph = *prepared.runtime;
                const camel::graph::OrderDropped orderDropped =
                    [&frozenGraph](camel::graph::NodeRef ref) {
                        return camel::runtime::nodeTakesNoOrder(
                            frozenGraph,
                            static_cast<camel::runtime::gc_node_ref_t>(ref));
                    };
                // A direct call to a table entry is written by name while the draft holds the
                // target graph; the rule is this encoder's, so the check is told which target each
                // name stands for and compares the two readings as that one target.
                const camel::graph::CalleeNamed calleeNamed =
                    [&prepared](
                        const camel::graph::CalleeRef &draftCallee,
                        const camel::graph::CalleeRef &frozenCallee) {
                        if (draftCallee.kind != camel::graph::CalleeRef::Kind::Value ||
                            frozenCallee.kind != camel::graph::CalleeRef::Kind::Name ||
                            draftCallee.graph == nullptr) {
                            return false;
                        }
                        const auto *target =
                            static_cast<const camel::runtime::GCGraph *>(draftCallee.graph);
                        const auto found = prepared.directNameByTarget.find(target->id());
                        return found != prepared.directNameByTarget.end() &&
                               found->second == frozenCallee.name;
                    };
                const std::string difference =
                    camel::graph::firstDifference(draftView, frozenView, orderDropped, calleeNamed);
                GUARD(
                    difference.empty(),
                    std::format(
                        "Graph '{}' does not read the same from its draft and from the encoding "
                        "built from it: {}. draft {}, frozen {}.",
                        prepared.source->name(),
                        difference,
                        camel::graph::describe(draftView),
                        camel::graph::describe(frozenView)));
            }
        } catch (...) {
            // A failure before the graphs were bound (the graph space at its limit) must not leave
            // the program holding anything; the encoder gives back what it allocated itself.
            abandon();
            throw;
        }
    }

    /// Makes the values the built graphs' static areas were left without. The tables are in the
    /// program now, so every function value is made with the table the program records for the
    /// graph that holds its graph; a value whose graph the program holds under the number the
    /// declaration was encoded at names the graph the program holds now. The program's graphs are
    /// not published yet: the slots are written before any reader can see them.
    void materializeStaticSlots() {
        std::unordered_map<size_t, std::unordered_map<const Object *, Object *>> caches;
        for (const DeferredStaticSlot &slot : deferred_) {
            PreparedGraph &prepared = prepared_[slot.graph];
            GCGraph *graph          = prepared.runtime;
            if (runtime::isValid(prepared.runtimeId)) {
                auto *held = program_.graph(prepared.runtimeId);
                if (held == nullptr) {
                    // The program does not hold this graph: nothing reads its static area.
                    continue;
                }
                graph = held;
            }
            if (graph == nullptr || graph->staticArea() == nullptr) {
                continue;
            }
            auto &objectCache = caches[slot.graph];
            const slot_t value =
                canonicalizeStaticSlot(slot.value, slot.type, prepared.source, objectCache);
            graph->staticArea()->set<slot_t>(slot.index, value, graph->staticDataType());
        }
    }

    /// Asks the order question the consistency check asked of every encoded graph once more, with
    /// the program's tables attached: the check's answer for a direct call written by name was
    /// stamped with a binding the program could not give yet, and the same graph and nodes answer
    /// with the binding the tables give now. A fact the tables leave as the check answered it is
    /// returned from the store; one whose name now resolves is computed with the resolved callee.
    void reaskOrderReadings() {
        for (const PreparedGraph &prepared : prepared_) {
            if (prepared.runtime == nullptr || prepared.preloaded) {
                continue;
            }
            // The fact, for every node of the encoded graph: the encoder's checks asked it before
            // the operator shapes were read (the bodies come with the static slots), and a shape
            // that takes its operand as its type only reads as one afterwards -- `nodeTakesNoOrder`
            // would skip the node now and leave an answer carrying a name read from before the
            // tables stale. The graph's own node numbering is the one the answers are anchored on.
            const camel::graph::GraphView *view = camel::runtime::graphViewOf(*prepared.runtime);
            for (camel::runtime::gc_node_ref_t ref = 0; ref < view->nodeSlotCount(); ++ref) {
                if (!view->contains(static_cast<camel::graph::NodeRef>(ref))) {
                    continue;
                }
                (void)camel::facts::nodeIsFreelyArrangeable(*prepared.runtime, ref);
            }
        }
    }

    /// Undoes what a failed run left half built. A program that was already given graphs holds
    /// none afterwards (the graphs are noted by the manager, which frees the ones nothing else
    /// holds); the graphs not yet bound are the encoder's memory and go back to their space --
    /// built ones destructed, blocks not yet constructed only freed.
    void abandon() noexcept {
        if (boundCount_ > 0) {
            camel::runtime::ProgramGraphHold(program_).abandonConstruction();
        }
        for (size_t i = boundCount_; i < prepared_.size(); ++i) {
            PreparedGraph &prepared = prepared_[i];
            if (prepared.memory != nullptr) {
                GCGraphBuildAccess::discard(prepared.memory, i < constructedCount_);
                prepared.memory  = nullptr;
                prepared.runtime = nullptr;
            }
        }
    }

  private:
    /// The prepared graph of `graph` when it is part of the encoded set; nullptr otherwise.
    PreparedGraph *findPreparedGraph(const graph_ptr_t &graph) {
        if (auto it = preparedBySource_.find(graph.get()); it != preparedBySource_.end()) {
            return it->second;
        }
        if (runtime::isValid(graph->graphId())) {
            if (auto it = preparedById_.find(graph->graphId()); it != preparedById_.end()) {
                return it->second;
            }
        }
        return nullptr;
    }

    PreparedGraph *resolvePreparedGraph(const graph_ptr_t &graph) {
        GUARD(graph != nullptr, "Cannot resolve a null compile graph.");
        if (auto it = preparedBySource_.find(graph.get()); it != preparedBySource_.end()) {
            return it->second;
        }
        if (runtime::isValid(graph->graphId())) {
            if (auto it = preparedById_.find(graph->graphId()); it != preparedById_.end()) {
                return it->second;
            }
        }
        GUARD(
            false,
            std::format(
                "Compile graph '{}' (id={}) is not part of the prepared encode set.",
                graph->name(),
                runtime::toValue(graph->graphId())));
        return nullptr;
    }

    PreparedGraph prepareGraph(const graph_ptr_t &graph) {
        PreparedGraph prepared;
        prepared.source = graph;
        CAMEL_LOG_INFO_S("GIREncode", "Prepare compile graph '{}'.", graph->name());
        // The graph the encoder is handed is the graph the front end or a rewrite built. Its
        // runtime counterpart is built from the draft's own nodes, with nothing copied into a
        // draft of its own: the macro flag, the `#impl` kernel, the declaration's facts, the
        // captures and the signature the frozen graph keeps are the draft's own, and the graph is
        // built from them where it is built (finalizeRuntimeGraph).
        //
        // A graph `fixedNumbers` names stands at the entry-program number a by-name key resolves
        // to: the program pins the entry program's tables, whose entries name the entry graphs by
        // that number, and a function value written by name names the graph the key resolves to.
        // A graph an earlier encode of this program already built there is that bound graph, taken
        // as a preloaded one; it is never built a second time at another number.
        if (freshIds_ != nullptr && fixedNumbers_ != nullptr &&
            runtime::isValid(graph->graphId())) {
            const auto fixed =
                fixedNumbers_->find(static_cast<std::uint32_t>(runtime::toValue(graph->graphId())));
            if (fixed != fixedNumbers_->end() &&
                runtime::isValid(static_cast<camel::runtime::GraphId>(fixed->second))) {
                const auto number = static_cast<camel::runtime::GraphId>(fixed->second);
                if (camel::runtime::GCGraph *held = program_.graph(number); held != nullptr) {
                    prepared.runtime     = held;
                    prepared.runtimeId   = number;
                    prepared.constructed = true;
                    prepared.preloaded   = true;
                    return prepared;
                }
                prepared.runtimeId = number;
            }
        }
        if (!runtime::isValid(prepared.runtimeId)) {
            prepared.runtimeId = freshIds_ ? freshIds_->allocate() : graph->graphId();
        }
        // Every compiled graph has a frame layout, one without slots included.
        if (!graph->view().hasFrameLayout()) {
            graph->edit().setRuntimeSlotTypes({});
        }
        const auto sourceStaticSlots = graph->view().staticSlots();
        prepared.staticSlots.assign(sourceStaticSlots.begin(), sourceStaticSlots.end());

        // The front-end freeze dissolves a GATE that waits on nothing and has a value user: it is
        // plain forwarding, and both places a graph is submitted dissolve it.
        // The runtime commit already does it (src/kernel/runtime/draft_session.cpp,
        // dissolveUnorderedGates); this is the freeze's half, so validateRuntimeGraphPayload below
        // never sees such a gate. Whether an effect was dropped beside it is reportDroppedEffects'
        // to say, not this structural check's. A gate that still waits -- on the sync chain's tail
        // or on a control input -- is not this case and keeps its node. Neither is a gate left with
        // no value input, but for the opposite reason: it forwards nothing to dissolve into, so the
        // same walk erases it (src/kernel/runtime/draft.cpp, the no-value-input arm) -- the front
        // end never writes one, and only a pass that erased a region's writes can leave one.
        graph->edit().normalizeChainPlaces();
        graph->edit().dissolveUnorderedGates();
        // An order edge whose two ends are in different control regions is written on the node that
        // owns the deeper region (docs/design/graph-model/model.cn.md 5.2): the commit does it for
        // a rewrite, and this is the freeze's half, for a body whose builder did not (the module's
        // own root graph, which no  sees).
        graph->edit().rehomeOrderEdges();

        // The runtime graph is the part of the draft that its roots reach; the draft keeps the
        // rest (a rewrite need not have erased a node nothing reads) and the graph does not name
        // it.
        prepared.liveNodes = camel::runtime::liveNodesOf(graph->transaction().graph());
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Prepare compile graph '{}' reachable nodes={}.",
            graph->name(),
            prepared.liveNodes.size());
        for (draft_node_ref_t sourceId : prepared.liveNodes) {
            const auto *header = graph->view().header(sourceId);
            GUARD(header != nullptr, "Live compile draft node cannot have a null header.");
            if (graph->hasDrefTarget(sourceId)) {
                throw std::runtime_error(
                    std::format(
                        "Compile graph '{}' still contains a live DREF node at draft ref {}.",
                        graph->name(),
                        sourceId));
            }
        }
        // The static area holds the values the live nodes read, as a commit keeps the slots its
        // nodes read (`src/kernel/runtime/draft_session.cpp#liveStaticSlots`): a slot no live node
        // reads keeps its place and its type and its value is not written. The draft keeps the
        // value (a rewrite need not have erased the node that held it), and a value no emitted
        // node reads would name a graph the reference table does not list -- a reference is only
        // listed for a slot some live node reads. Nulling the value here, before the value is
        // deferred to the tables, keeps the dead constant out of the runtime graph; the same table
        // is what staticGraphRefsOf lists the references from.
        prepared.liveStaticSlots = liveStaticSlotTable(graph, prepared.liveNodes);
        for (size_t i = 1; i < prepared.staticSlots.size() && i < prepared.liveStaticSlots.size();
             ++i) {
            if (!prepared.liveStaticSlots[i]) {
                prepared.staticSlots[i] = NullSlot;
            }
        }
        // The record of each operator's call, from the inputs this graph has now. A pass
        // output is the compiler's own product -- the rewrites a pass makes go through the same
        // editing API a program's edit does -- so the compiler blesses the record here, at the
        // freeze, and the record a program's edit is judged against is the one the compiler
        // last wrote. Without this, a rewrite that legitimately re-pointed an operator's input
        // (`var` read to value, an extent refined) would be refused by the commit's own check.
        graph->transaction().edit().refreshOperRecords();

        prepared.payloadShape = describeDraftNativePayload(graph->view(), liveNodesOf(prepared));
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Prepared compile graph '{}' with {} draft nodes.",
            graph->name(),
            prepared.payloadShape.nodeCount);
        return prepared;
    }

    void preallocateRuntimeGraphs() {
        // A declaration a cache hit left without a body stands at its graph number in the entry
        // program's encode until the bodies are loaded into the program after it. No reference of
        // the encoded graphs may hold that placeholder by value: the body replaces the graph at
        // that number, and a by-name entry -- a direct call, a bind's target, a function constant
        // or a recorded dependency -- resolves the loaded graph through the environment table. The
        // check below names a holder, the role and the declaration a by-value entry names; it is
        // the encoder's own invariant, not a cache miss.
        //
        // A declaration a graph owns (`subGraphs`: a top-level function's declaration graph is a
        // nested graph of the module root) is role 0 and survives the load by its number: the
        // body is installed at the declaration's number and `bindLoadedDeclarations` points the
        // ownership entry at the graph the program now holds there. The count of those is a
        // reading of the placeholder declarations, not a reference written by name; the check
        // below refuses only a reference that holds a placeholder by value.
        std::unordered_map<camel::runtime::GraphId, const PreparedGraph *> placeholderDeclarations;
        if (placeholderBodiesLoadLater_) {
            for (const PreparedGraph &candidate : prepared_) {
                if (!candidate.preloaded && candidate.source != nullptr &&
                    candidate.source->isCachedPlaceholder()) {
                    placeholderDeclarations.emplace(candidate.runtimeId, &candidate);
                }
            }
        }
        std::vector<std::string> placeholdersHeldByValue;
        std::vector<std::string> placeholderDeclarationsOwned;
        // Rule references, read back after the merge: how many the environment tables name, how
        // many stay by value, and how many by-value ones hold a declaration a cache hit left
        // without a body. The last count is the invariant a rule tag across units rests on: a
        // rule a loaded body answers is named, and a by-value rule entry names a graph this
        // encode builds itself -- never a placeholder the body load replaces.
        std::unordered_map<camel::runtime::GraphId, const PreparedGraph *> preparedByRuntimeIdAll;
        for (const PreparedGraph &candidate : prepared_) {
            if (camel::runtime::isValid(candidate.runtimeId)) {
                preparedByRuntimeIdAll.emplace(candidate.runtimeId, &candidate);
            }
        }
        size_t ruleEntriesByName  = 0;
        size_t ruleEntriesByValue = 0;
        std::vector<std::string> rulePlaceholdersHeldByValue;
        for (auto &prepared : prepared_) {
            if (prepared.preloaded) {
                continue;
            }
            // The entry program's root keeps the entry module's own declarations in its subgraph
            // list: another module's declarations are rooted by that module's table, and an
            // instance another module's row names is held only while a holder reaches it (the
            // entry root's list is not the program's list of declarations). A subgraph no
            // environment row names (a graph the root wrote at its top level) stays: nothing else
            // holds it. Nothing outside the entry root's encode trims a list: a program of its own
            // encodes function roots, whose subgraphs are the graphs written inside them.
            std::vector<graph_ptr_t> ownSubs;
            const bool rootKeepsOwn =
                prepared.source.get() == rootGraph_.get() &&
                ((rootModule_ != nullptr && !rootModule_->empty()) || rootSubGraphs_ != nullptr);
            if (rootKeepsOwn) {
                const std::vector<graph_ptr_t> &rootSubs =
                    rootSubGraphs_ != nullptr ? *rootSubGraphs_ : prepared.source->subGraphs();
                ownSubs.reserve(rootSubs.size());
                for (const graph_ptr_t &sub : rootSubs) {
                    if (sub == nullptr) {
                        continue;
                    }
                    const bool tableNamed =
                        functionValueName(directCalleeKeys_, sub) != camel::core::kEmptySym;
                    if (tableNamed && rootModule_ != nullptr && !sub->tableModule().empty() &&
                        sub->tableModule() != *rootModule_) {
                        continue;
                    }
                    ownSubs.push_back(sub);
                }
            }
            const std::vector<graph_ptr_t> &subs =
                rootKeepsOwn ? ownSubs : prepared.source->subGraphs();
            // A function constant by name names an environment-table key instead of a graph id:
            // its graph is still encoded with this program, but the entry carries the key.
            std::vector<GCGraphRef> namedRefs;
            std::vector<graph_ptr_t> namedTargets;
            const std::vector<graph_ptr_t> staticRefs = staticGraphRefsOf(
                prepared.source,
                prepared.liveStaticSlots,
                namedRefs,
                namedTargets,
                directCalleeKeys_);
            const std::vector<graph_ptr_t> ruleRefs   = prepared.source->ruleGraphs();
            // The reference table is the graphs this graph calls: the references the build
            // recorded beside its nodes, and then the callee every live FUNC or BIND node holds.
            // A call the front end builds is in both lists; a call a pass builds through its
            // builder (`addFuncNode`, `addBindNode`) is only on the node -- the build keeps the
            // target for the call, not in the graph's list -- and a rewrite's commit derives the
            // same set from its nodes (`collectDraftDependencyGraphs`, draft_session.cpp). The
            // encoder derives it the same way, so a node whose callee the recorded list does not
            // name still has its callee in the table the node is written into.
            std::vector<graph_ptr_t> deps(prepared.source->dependencyGraphs());
            for (const draft_node_ref_t nodeId : prepared.liveNodes) {
                const auto *header = prepared.source->view().header(nodeId);
                if (header == nullptr ||
                    (header->kind != GCNodeKind::Func && header->kind != GCNodeKind::Bind)) {
                    continue;
                }
                if (!prepared.source->hasFuncTarget(nodeId)) {
                    continue;
                }
                const graph_ptr_t &target = prepared.source->funcTarget(nodeId);
                if (target != nullptr &&
                    std::find(deps.begin(), deps.end(), target) == deps.end()) {
                    deps.push_back(target);
                }
            }
            std::vector<camel::runtime::GraphId> depPtrs;
            depPtrs.reserve(deps.size());
            for (const auto &dep : deps) {
                depPtrs.push_back(resolvePreparedGraph(dep)->runtimeId);
            }
            std::vector<camel::runtime::GraphId> subPtrs;
            subPtrs.reserve(subs.size());
            for (const auto &sub : subs) {
                subPtrs.push_back(resolvePreparedGraph(sub)->runtimeId);
            }
            std::vector<camel::runtime::GraphId> staticGraphPtrs;
            staticGraphPtrs.reserve(staticRefs.size());
            for (const auto &ref : staticRefs) {
                staticGraphPtrs.push_back(resolvePreparedGraph(ref)->runtimeId);
            }
            // A rule argument the environment tables name is written by that key: the entry
            // carries the key and the graph needs no by-value rule entry for it. The key resolves
            // the loaded graph, so a rule tag across units resolves through the table the graph
            // reads its names in and does not hold a placeholder by value. A target the tables do
            // not name (a decorated graph, a transform's graph) has no key and stays by value.
            std::vector<camel::runtime::GraphId> ruleGraphPtrs;
            ruleGraphPtrs.reserve(ruleRefs.size());
            for (const auto &ref : ruleRefs) {
                const camel::core::SymId name = freshIds_ == nullptr
                                                    ? functionValueName(directCalleeKeys_, ref)
                                                    : camel::core::kEmptySym;
                if (name != camel::core::kEmptySym) {
                    const bool known = std::ranges::any_of(namedRefs, [&](const GCGraphRef &entry) {
                        return entry.name == name;
                    });
                    if (!known) {
                        namedRefs.push_back(
                            camel::runtime::GCGraphRef{
                                .id    = camel::runtime::kInvalidGraphId,
                                .name  = name,
                                .roles = camel::runtime::kGraphRefRule});
                    }
                    continue;
                }
                // A rule tag whose target a cache hit left without a body, on a declaration the
                // tables do not name: no key names the loaded graph, and a by-value rule entry
                // would hold the placeholder the load replaces. The tag itself is sound; the
                // graph's rule is a declaration of another unit and the table must name it, so
                // this encode stops here with the tag and its target named, rather than leaving
                // the graph with a rule that no loaded version stands behind.
                const PreparedGraph *const target = findPreparedGraph(ref);
                GUARD(
                    target == nullptr || target->preloaded || target->source == nullptr ||
                        !target->source->isCachedPlaceholder(),
                    std::format(
                        "The graph '{}' names a rule tag whose rule '{}' of unit '{}' is a "
                        "declaration a cache hit left without a body, and the rule is not an "
                        "environment-table entry: a rule tag across units resolves its graph "
                        "through the environment tables, and a declaration the tables do not "
                        "name cannot be reached from the holder's cache body.",
                        prepared.source->name(),
                        target != nullptr && target->source != nullptr ? target->source->name()
                                                                       : std::string{"<unknown>"},
                        target != nullptr && target->source != nullptr
                            ? target->source->cachedPlaceholderUnit()
                            : std::string{"<unknown>"}));
                ruleGraphPtrs.push_back(resolvePreparedGraph(ref)->runtimeId);
            }
            // A function constant written by name holds its graph through the environment table,
            // exactly as a direct call or a bind written by name does: the entry carries the key
            // and the graph needs no by-value entry for that value. The dependency the builder
            // recorded for the value node is dropped from the reference table below.
            std::unordered_set<camel::runtime::GraphId> namedValueTargets;
            for (const auto &ref : namedTargets) {
                namedValueTargets.insert(resolvePreparedGraph(ref)->runtimeId);
            }
            // A graph compiled from the IR is not lifted from another: the lift is a runtime
            // operator's own build (draft.cpp passes the list), and the compile-time one lifts
            // into a program of its own (the `jvp_instantiate.cpp` that was under
            // `modules/transforms/`, since deleted), so nothing to reserve here.
            // Every live FUNC or BIND node whose target is an environment-table entry is written
            // by that entry's key, the same key a by-name direct call takes: a direct call and a
            // closure's bound target name their graph, and a target the tables do not name (a
            // lambda, a nested graph) stays by value. The draft encoder reads the target-to-key
            // map when a node's draft carries no name (`graph.cpp`, the FUNC/BIND body).
            const auto &view = prepared.source->view();
            for (camel::runtime::gc_node_ref_t node = 0; node < view.nodeSlotCount(); ++node) {
                if (!view.alive(node)) {
                    continue;
                }
                const auto *header = view.header(node);
                if (header == nullptr) {
                    continue;
                }
                if ((header->kind != GCNodeKind::Func && header->kind != GCNodeKind::Bind) ||
                    directCalleeKeys_ == nullptr || freshIds_ != nullptr ||
                    !prepared.source->hasFuncTarget(node)) {
                    continue;
                }
                const graph_ptr_t targetGraph   = prepared.source->funcTarget(node);
                const PreparedGraph *targetPrep = findPreparedGraph(targetGraph);
                if (targetPrep == nullptr) {
                    continue;
                }
                const camel::runtime::GraphId target = targetPrep->runtimeId;
                if (!camel::runtime::isValid(target) ||
                    prepared.directNameByTarget.contains(target)) {
                    continue;
                }
                const auto found = directCalleeKeys_->find(target);
                if (found == directCalleeKeys_->end()) {
                    continue;
                }
                const camel::core::SymId name = camel::core::internSymbol(found->second);
                prepared.directNameByTarget.emplace(target, name);
                namedRefs.push_back(
                    camel::runtime::GCGraphRef{
                        .id    = camel::runtime::kInvalidGraphId,
                        .name  = name,
                        .roles = camel::runtime::kGraphRefCallee});
            }
            // A dependency the build recorded but no live node holds is still a reference the
            // graph makes: a unit's top graph records the function values of its rule maker's
            // sides there, and the root takes the recorded list of the units it splices into it.
            // A target the environment tables name is written by that key here as a call's is:
            // the key resolves the loaded graph, so no by-value entry names it. A target the
            // tables do not name (a lambda, a nested graph) stays by value.
            std::unordered_set<camel::runtime::GraphId> namedDepTargets;
            if (freshIds_ == nullptr && directCalleeKeys_ != nullptr) {
                for (const auto &dep : deps) {
                    const camel::runtime::GraphId depId = resolvePreparedGraph(dep)->runtimeId;
                    if (prepared.directNameByTarget.contains(depId) ||
                        namedValueTargets.contains(depId)) {
                        continue;
                    }
                    const camel::core::SymId name = functionValueName(directCalleeKeys_, dep);
                    if (name == camel::core::kEmptySym) {
                        continue;
                    }
                    namedDepTargets.insert(depId);
                    namedRefs.push_back(
                        camel::runtime::GCGraphRef{
                            .id    = camel::runtime::kInvalidGraphId,
                            .name  = name,
                            .roles = camel::runtime::kGraphRefCallee});
                }
            }
            std::vector<camel::runtime::GraphId> runtimeDeps;
            runtimeDeps.reserve(depPtrs.size());
            for (const camel::runtime::GraphId dep : depPtrs) {
                // A call or a bind written by name, a function value written by name, and a
                // recorded dependency written by name need no by-value entry for their target:
                // the key resolves the loaded graph.
                if (!prepared.directNameByTarget.contains(dep) &&
                    !namedValueTargets.contains(dep) && !namedDepTargets.contains(dep)) {
                    runtimeDeps.push_back(dep);
                }
            }
            prepared.refs = camel::runtime::mergeGraphRefs(
                runtimeDeps,
                subPtrs,
                staticGraphPtrs,
                ruleGraphPtrs,
                namedRefs,
                nullptr);
            for (const camel::runtime::GCGraphRef &entry : prepared.refs) {
                if ((entry.roles & camel::runtime::kGraphRefRule) != 0) {
                    if (entry.byName()) {
                        ++ruleEntriesByName;
                    } else {
                        ++ruleEntriesByValue;
                        const auto target = preparedByRuntimeIdAll.find(entry.id);
                        if (target != preparedByRuntimeIdAll.end() && !target->second->preloaded &&
                            target->second->source != nullptr &&
                            target->second->source->isCachedPlaceholder()) {
                            rulePlaceholdersHeldByValue.push_back(
                                std::format(
                                    "graph '{}' holds by value (role rule) the placeholder "
                                    "declaration "
                                    "'{}' of unit '{}'",
                                    prepared.source->name(),
                                    target->second->source->name(),
                                    target->second->source->cachedPlaceholderUnit()));
                        }
                    }
                }
                if (entry.byName()) {
                    continue;
                }
                const auto placeholder = placeholderDeclarations.find(entry.id);
                if (placeholder == placeholderDeclarations.end()) {
                    continue;
                }
                const PreparedGraph *target = placeholder->second;
                std::string roles;
                const auto addRole = [&roles, &entry](uint8_t bit, const char *name) {
                    if ((entry.roles & bit) == 0) {
                        return;
                    }
                    if (!roles.empty()) {
                        roles += "|";
                    }
                    roles += name;
                };
                addRole(camel::runtime::kGraphRefCallee, "callee");
                addRole(camel::runtime::kGraphRefStatic, "static");
                addRole(camel::runtime::kGraphRefRule, "rule");
                const std::string held = std::format(
                    "graph '{}' holds by value (role {}) the placeholder declaration '{}' of "
                    "unit '{}'",
                    prepared.source->name(),
                    roles.empty() ? "value" : roles,
                    target->source->name(),
                    target->source->cachedPlaceholderUnit());
                if (entry.roles == 0) {
                    placeholderDeclarationsOwned.push_back(held);
                } else {
                    placeholdersHeldByValue.push_back(held);
                }
            }
            prepared.bytes = GCGraphBuildAccess::requiredBytes(
                prepared.refs,
                prepared.payloadShape,
                prepared.staticSlots,
                prepared.source->view().frameSlotTypes(),
                loopCollectionFrameSlots(prepared.source->view()));
            try {
                prepared.memory =
                    camel::core::mm::graphSpace().alloc(prepared.bytes, alignof(GCGraph));
            } catch (const camel::core::mm::MemoryExhausted &e) {
                throw e.during(
                    std::format("encoding graph '{}'", prepared.source->name()),
                    prepared.source->view().firstNodeOrigin());
            }
            prepared.runtime = reinterpret_cast<GCGraph *>(prepared.memory);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Preallocated runtime graph '{}' bytes={}.",
                prepared.source->name(),
                prepared.bytes);
        }
        // The entry program's encode holds no placeholder declaration by a *reference*: the
        // references it writes are by name (the environment-table key names the graph the body
        // load installs at that number) or name graphs this encode builds itself. A by-value
        // reference naming a placeholder would keep the empty declaration after the load replaced
        // it. A graph's declaration ownership (role 0) is by number and is re-pointed after the
        // load (`bindLoadedDeclarations`); those entries are counted and reported on their own.
        if (!placeholderDeclarationsOwned.empty()) {
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "{} declaration ownership entry(ies) name a placeholder declaration the body load "
                "replaces (role value; first: {}).",
                placeholderDeclarationsOwned.size(),
                placeholderDeclarationsOwned.front());
        }
        // Rule references of the encode: the count is a reading of the rule path's by-value leg.
        // An entry program's encode resolves a rule tag across units through the environment
        // tables (by name), and an own program's encode builds every graph it holds itself, so
        // the third count is zero on both paths; a by-value rule entry naming a placeholder would
        // be a rule no loaded version stands behind.
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Rule references ({} program): {} by name, {} by value, {} by value naming a "
            "placeholder declaration{}.",
            placeholderBodiesLoadLater_ ? "entry" : "own",
            ruleEntriesByName,
            ruleEntriesByValue,
            rulePlaceholdersHeldByValue.size(),
            rulePlaceholdersHeldByValue.empty()
                ? std::string{}
                : std::format(" (first: {})", rulePlaceholdersHeldByValue.front()));
        GUARD(
            rulePlaceholdersHeldByValue.empty(),
            rulePlaceholdersHeldByValue.empty()
                ? std::string{"no rule tag held by a placeholder declaration"}
                : std::format(
                      "{} rule tag(s) hold a declaration a cache hit left without a body "
                      "(rule entries: {} by name, {} by value): {}",
                      rulePlaceholdersHeldByValue.size(),
                      ruleEntriesByName,
                      ruleEntriesByValue,
                      rulePlaceholdersHeldByValue.front()));
        GUARD(
            placeholdersHeldByValue.empty(),
            placeholdersHeldByValue.empty()
                ? std::string{"no placeholder declaration held by a reference"}
                : std::format(
                      "{} reference(s) hold a declaration a cache hit left without a body: {}",
                      placeholdersHeldByValue.size(),
                      placeholdersHeldByValue.front()));
        // The new versions, by the identity they are built under: a graph built here resolves
        // another prepared graph of the set by this map, before any of them is in the program.
        for (auto &prepared : prepared_) {
            if (prepared.runtime != nullptr) {
                preparedByRuntimeId_.emplace(prepared.runtimeId, &prepared);
            }
        }
    }

    void patchPreparedFuncPayloads(PreparedGraph &prepared) {
        if (prepared.preloaded) {
            return; // already bound with its payload: nothing of its compile graph is written
        }
        // A FUNC node of the graph names its callee by the callee's runtime GraphId; the draft it
        // is built from names the callee by the compile graph it was made from (DraftGraphBuilder's
        // function targets), so the callee is written into the draft's own payload here, before
        // the graph is built from it. The draft is the graph under construction; nothing is copied.
        for (draft_node_ref_t sourceId : prepared.liveNodes) {
            const auto *header = prepared.source->view().header(sourceId);
            GUARD(header != nullptr, "Live source draft node cannot have a null header.");
            if (header->kind == GCNodeKind::Func || header->kind == GCNodeKind::Bind) {
                prepared.source->edit().setCalleeGraph(
                    sourceId,
                    resolvePreparedGraph(prepared.source->funcTarget(sourceId))->runtimeId);
            }
        }
    }

    /// A static slot whose value can name a function value this encode cannot make until the
    /// program's tables exist: the slot stays null in the built graph's static area and the
    /// compile value is kept here for `materializeStaticSlots`.
    struct DeferredStaticSlot {
        size_t graph = 0;
        size_t index = 0;
        Type *type   = nullptr;
        slot_t value = NullSlot;
    };

    static bool staticTypeMayNameFunctions(Type *type) {
        std::unordered_set<Type *> seen;
        return staticTypeMayNameFunctions(type, seen);
    }

    /// A type that names itself through a field or an element is one type; its own visit answers
    /// for the cycle, so the walk reaches each type once and does not follow it back into itself.
    static bool staticTypeMayNameFunctions(Type *type, std::unordered_set<Type *> &seen) {
        if (type == nullptr || !shouldTraverseStaticSlotType(type) || !seen.insert(type).second) {
            return false;
        }
        switch (type->code()) {
        case TypeCode::Function:
            return true;
        case TypeCode::Tuple: {
            const auto *tupleType = static_cast<const TupleType *>(type);
            for (size_t i = 0; i < tupleType->size(); ++i) {
                if (staticTypeMayNameFunctions(tupleType->typeAt(i), seen)) {
                    return true;
                }
            }
            return false;
        }
        case TypeCode::Array:
            return staticTypeMayNameFunctions(
                static_cast<const ArrayType *>(type)->elemType(),
                seen);
        case TypeCode::Struct: {
            const auto *structType = static_cast<const StructType *>(type);
            for (size_t i = 0; i < structType->size(); ++i) {
                if (staticTypeMayNameFunctions(structType->typeAt(i), seen)) {
                    return true;
                }
            }
            return false;
        }
        default:
            return camel::core::type::asCollectionType(type) != nullptr;
        }
    }

    slot_t canonicalizeStaticSlot(
        slot_t slot, Type *type, const graph_ptr_t &sourceGraph,
        std::unordered_map<const Object *, Object *> &objectCache) {
        if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
            return slot;
        }

        Object *object = fromSlot<Object *>(slot);
        if (!object) {
            return slot;
        }
        if (auto it = objectCache.find(object); it != objectCache.end()) {
            return toSlot<Object *>(it->second);
        }

        switch (type->code()) {
        case TypeCode::Function: {
            if (isStaticProgramFunction(object)) {
                // A function value whose graph is not a compile graph of this program: the
                // transform built it in a program of its own and encoded it there, so the value
                // names that program's graph -- exactly what a run-time lift answers. A reference
                // table entry would name a graph of *this* program, so there is none: the call
                // enters the value's own graph (src/kernel/runtime/graph.cpp,
                // validateRuntimeGraphCalls).
                auto *programFunc = static_cast<StaticProgramFunction *>(object);
                auto *heldProgram = programFunc->program();
                auto *heldGraph =
                    heldProgram != nullptr ? heldProgram->graph(programFunc->graphId()) : nullptr;
                // The value carries the table of the graph that holds its graph in the program it
                // belongs to; that program is not the one being encoded here.
                const camel::runtime::EnvTable *heldTable =
                    heldProgram != nullptr && heldGraph != nullptr
                        ? heldProgram->enclosingTable(heldGraph)
                        : nullptr;
                GUARD(
                    heldTable != nullptr,
                    std::format(
                        "Internal error: the static function value made in graph '{}' names graph "
                        "'{}' of another program that holds no table for it.",
                        sourceGraph ? sourceGraph->name() : std::string{"<none>"},
                        heldGraph != nullptr ? heldGraph->name() : std::string{"<none>"}));
                // A pool constant: the value names its graph and table and takes no hold of
                // either (the graph it sits in is what the collector roots).
                auto *runtimeFunc = ::Function::createConstant(
                    heldGraph,
                    programFunc->tupleType(),
                    programStaticValues(),
                    heldTable);
                objectCache.emplace(object, runtimeFunc);
                return toSlot<Object *>(runtimeFunc);
            }
            auto *funcObj = fromSlot<StaticFunction *>(slot);
            GUARD(funcObj != nullptr, "Compile static function slot payload is null.");
            auto *prepared = resolvePreparedGraph(funcObj->graph());
            // The program may hold a loaded body at the number the declaration was encoded at; a
            // slot materialized after that load names the graph the program holds now.
            auto *target = prepared->runtime;
            if (runtime::isValid(prepared->runtimeId)) {
                if (auto *bound = program_.graph(prepared->runtimeId); bound != nullptr) {
                    target = bound;
                }
            }
            // The value carries the table the graph reads its names in: the table that owns the
            // graph as an entry, else the table the graph's outer chain reaches, else the root
            // table. The program keeps no graph-to-table record; the tables answer for the graphs
            // they hold and the value, a call through it and every later reader ask that table.
            const camel::runtime::EnvTable *targetTable = program_.enclosingTable(target);
            GUARD(
                targetTable != nullptr,
                std::format(
                    "Internal error: graph '{}' has no table in program '{}'; a function "
                    "value made in graph '{}' names it.",
                    target != nullptr ? target->name() : std::string{"<none>"},
                    program_.root() != nullptr ? program_.root()->name() : std::string{"<none>"},
                    sourceGraph ? sourceGraph->name() : std::string{"<none>"}));
            // A pool constant of this program's static slots (see above). A value the tables name
            // is made as a constant by name: the name is the environment-table key of its graph,
            // read off the program's final rows (`functionValueName`), and it is what the block
            // writes for the slot. A graph the tables do not name (a lambda, a nested graph, a
            // transform's graph) gets no name and is written by value.
            auto *runtimeFunc = ::Function::createConstant(
                target,
                funcObj->tupleType(),
                programStaticValues(),
                targetTable,
                functionValueName(directCalleeKeys_, funcObj->graph()));
            objectCache.emplace(object, runtimeFunc);
            if (::Tuple *closure = funcObj->tuple()) {
                ::Tuple *runtimeClosure             = runtimeFunc->tuple();
                const TupleType *runtimeClosureType = runtimeFunc->tupleType();
                for (size_t i = 0; i < runtimeClosureType->size(); ++i) {
                    runtimeClosure->set<slot_t>(
                        i,
                        canonicalizeStaticSlot(
                            closure->get<slot_t>(i),
                            runtimeClosureType->typeAt(i),
                            funcObj->graph(),
                            objectCache),
                        runtimeClosureType);
                }
            }
            return toSlot<Object *>(runtimeFunc);
        }
        case TypeCode::Tuple: {
            auto *tuple     = fromSlot<::Tuple *>(slot);
            auto *tupleType = static_cast<TupleType *>(type);
            auto *cloned    = ::Tuple::create(tupleType->size(), programStaticValues());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < tupleType->size(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        tuple->get<slot_t>(i),
                        tupleType->typeAt(i),
                        sourceGraph,
                        objectCache),
                    tupleType);
            }
            return toSlot<Object *>(cloned);
        }
        case TypeCode::Array: {
            auto *array     = fromSlot<::Array *>(slot);
            auto *arrayType = static_cast<ArrayType *>(type);
            // As in draft_session's cloneStaticSlot: the copy is of the whole value's shape, which
            // is part of the value (design principles 7.4), and holds every element.
            auto *cloned = ::Array::create(programStaticValues(), arrayType, array->shapeSpan());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < array->numel(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        array->get<slot_t>(i),
                        arrayType->elemType(),
                        sourceGraph,
                        objectCache),
                    arrayType);
            }
            return toSlot<Object *>(cloned);
        }
        case TypeCode::Struct: {
            auto *st         = fromSlot<::Struct *>(slot);
            auto *structType = static_cast<StructType *>(type);
            auto *cloned     = ::Struct::create(structType->size(), programStaticValues());
            objectCache.emplace(object, cloned);
            for (size_t i = 0; i < structType->size(); ++i) {
                cloned->set<slot_t>(
                    i,
                    canonicalizeStaticSlot(
                        st->get<slot_t>(i),
                        structType->typeAt(i),
                        sourceGraph,
                        objectCache),
                    structType);
            }
            return toSlot<Object *>(cloned);
        }
        default: {
            // A Map or a Set: its keys and values are canonicalized like the elements of an
            // array, so that nothing in the runtime copy points into the compile-time data.
            if (const auto *coll = camel::core::type::asCollectionType(type)) {
                namespace rtdata = camel::core::rtdata;
                auto *table      = fromSlot<rtdata::Table *>(slot);
                Object *cloned   = rtdata::table::withSlots(
                    table,
                    coll,
                    programStaticValues(),
                    [&](slot_t inner, Type *innerType) {
                        return canonicalizeStaticSlot(inner, innerType, sourceGraph, objectCache);
                    });
                if (cloned == object) {
                    cloned = object->clone(programStaticValues(), type, false);
                }
                objectCache.emplace(object, cloned);
                return toSlot<Object *>(cloned);
            }
            Object *cloned = object->clone(programStaticValues(), type, false);
            objectCache.emplace(object, cloned);
            return toSlot<Object *>(cloned);
        }
        }
    }

    void finalizeRuntimeGraph(PreparedGraph &prepared) {
        auto *source = prepared.source.get();
        GUARD(source != nullptr, "Prepared graph finalization requires a source graph.");
        for (draft_node_ref_t nodeId : prepared.liveNodes) {
            const auto *header = source->view().header(nodeId);
            GUARD(header != nullptr, "A live draft node of the graph being built has a header.");
            const auto payload = source->view().payloadOf(nodeId);
            if (header->kind == GCNodeKind::Func || header->kind == GCNodeKind::Bind) {
                if (!camel::runtime::isValid(source->view().calleeIdOf(nodeId))) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared FUNC or BIND node {} in graph '{}' carries a null callee "
                            "placeholder.",
                            nodeId,
                            source->name()));
                }
            }
            if (header->kind == GCNodeKind::Pick) {
                if (payload.size_bytes() < sizeof(GCPickBody)) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared PICK node {} in graph '{}' has truncated payload ({} bytes).",
                            nodeId,
                            source->name(),
                            payload.size_bytes()));
                }
                const auto *body = reinterpret_cast<const GCPickBody *>(payload.data());
                // The selector, then one value per arm.
                if (source->view().normInputsOf(nodeId).size() != 1u + body->armCount) {
                    throw std::runtime_error(
                        std::format(
                            "Prepared PICK node {} in graph '{}' has mismatched arm count: "
                            "body={}, normal inputs={}.",
                            nodeId,
                            source->name(),
                            body->armCount,
                            source->view().normInputsOf(nodeId).size()));
                }
            }
        }
        auto *debugRecord =
            createGraphDebugRecord(source->name(), source->name(), source->nameComesFromSource());
        recordDraftDebugData(debugRecord, source->view(), liveNodesOf(prepared));

        std::vector<Type *> runtimeStaticTypes(
            source->view().staticSlotTypes().begin(),
            source->view().staticSlotTypes().end());
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Graph '{}' static-slot counts: values={}, types={}.",
            source->name(),
            prepared.staticSlots.size(),
            runtimeStaticTypes.size());
        std::unordered_map<const Object *, Object *> objectCache;
        for (size_t i = 1; i < prepared.staticSlots.size() && i < runtimeStaticTypes.size(); ++i) {
            Type *slotType = runtimeStaticTypes[i];
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Canonicalize static slot {} for graph '{}' type={}.",
                i,
                source->name(),
                slotType ? slotType->toString() : std::string{"<null>"});
            const bool canEncode      = canEncodeRuntimeStaticSlotType(slotType);
            const bool shouldTraverse = shouldTraverseStaticSlotType(slotType);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Static slot {} for graph '{}' encode={} traverse={}.",
                i,
                source->name(),
                canEncode,
                shouldTraverse);
            if (!canEncode) {
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Static slot {} for graph '{}' stays runtime-null because its type is "
                    "compile-only.",
                    i,
                    source->name());
                prepared.staticSlots[i] = NullSlot;
                runtimeStaticTypes[i]   = Type::Void();
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Static slot {} for graph '{}' nulling completed.",
                    i,
                    source->name());
                continue;
            }
            if (shouldTraverse) {
                // A slot no live node reads holds no value (above): nothing to carry over or to
                // defer, and the type stays the one the compile graph gives it, as a commit keeps
                // the type of a dead slot.
                if (prepared.staticSlots[i] == NullSlot) {
                    continue;
                }
                if (deferFunctionStatics_ && staticTypeMayNameFunctions(slotType)) {
                    // The value's table is the table of the graph that holds its graph, and for
                    // the entry program those tables are built after the cache bodies are loaded.
                    // The slot stays null here and takes the value once the tables are attached.
                    deferred_.push_back(
                        DeferredStaticSlot{
                            static_cast<size_t>(&prepared - prepared_.data()),
                            i,
                            slotType,
                            prepared.staticSlots[i]});
                    prepared.staticSlots[i] = NullSlot;
                    continue;
                }
                prepared.staticSlots[i] = canonicalizeStaticSlot(
                    prepared.staticSlots[i],
                    slotType,
                    prepared.source,
                    objectCache);
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Canonicalized static slot {} for graph '{}' completed.",
                    i,
                    source->name());
            }
        }
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Static-slot canonicalization finished for graph '{}'.",
            source->name());
        TupleType *staticDataType = nullptr;
        if (!runtimeStaticTypes.empty()) {
            std::vector<Type *> types(runtimeStaticTypes.begin(), runtimeStaticTypes.end());
            for (Type *&type : types) {
                if (type == nullptr) {
                    type = Type::Void();
                }
            }
            staticDataType = TupleType::layout(types);
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Static runtime tuple type built for graph '{}'.",
                source->name());
        }
        camel::runtime::GraphId runtimeOuterGraph = camel::runtime::kInvalidGraphId;
        if (const graph_ptr_t outer = source->outerGraph(); outer != nullptr) {
            // A graph encoded without the graph it is written in (a function of a library
            // encoded on its own, camel/runtime/definitions.h) has no outer graph at runtime.
            auto *outerPrepared = findPreparedGraph(outer);
            if (outerPrepared == nullptr && rootGraph_ != nullptr &&
                rootGraph_->outerGraph() == nullptr) {
                // A top-level graph's outer graph is its unit's top graph, which is no graph of
                // any program and is not encoded: at the run the graph it is written in is the
                // program's root, so its outer is the root of this encode. A program of its own
                // whose root is not the program's root (a rule instance's sides) has none.
                outerPrepared = findPreparedGraph(rootGraph_);
            }
            CAMEL_LOG_INFO_S(
                "GIREncode",
                "Resolve outer graph for '{}': outer='{}' prepared={}.",
                source->name(),
                outer->name(),
                outerPrepared != nullptr);
            runtimeOuterGraph = outerPrepared != nullptr ? outerPrepared->runtimeId
                                                         : camel::runtime::kInvalidGraphId;
        }
        CAMEL_LOG_INFO_S(
            "GIREncode",
            "Construct runtime graph '{}' in place: bytes={}, nodes={}, payloadWords={}, edges={}.",
            source->name(),
            prepared.bytes,
            prepared.payloadShape.nodeCount,
            prepared.payloadShape.payloadWordCount,
            prepared.payloadShape.edgeCount);
        prepared.runtime = GCGraphBuildAccess::constructInPlace(
            prepared.memory,
            prepared.bytes,
            prepared.runtimeId,
            camel::runtime::GCGraphDerivation{
                camel::runtime::kInvalidGraphId,
                source->view().flags()},
            debugRecord,
            source->view().funcType(),
            source->view().frameSlotTypes(),
            loopCollectionFrameSlots(source->view()),
            staticDataType,
            source->view().closureType(),
            runtimeOuterGraph,
            prepared.refs,
            prepared.payloadShape,
            [&](camel::runtime::GCGraphPayloadArena &arena) {
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Emit runtime payload for graph '{}': nodeCount={}, payloadWords={}, "
                    "edgeCount={}.",
                    source->name(),
                    arena.nodeCount,
                    arena.payloadWordCount,
                    arena.edgeCount);
                arena.refNameByTarget = &prepared.directNameByTarget;
                emitDraftNativePayload(source->view(), arena, liveNodesOf(prepared));
                CAMEL_LOG_INFO_S(
                    "GIREncode",
                    "Emit runtime payload finished for graph '{}'.",
                    source->name());
            },
            prepared.staticSlots,
            [this](camel::runtime::GraphId target) -> camel::runtime::GCGraph * {
                if (const auto found = preparedByRuntimeId_.find(target);
                    found != preparedByRuntimeId_.end()) {
                    return found->second->runtime;
                }
                return program_.graph(target);
            });
        CAMEL_LOG_INFO_S("GIREncode", "Constructed runtime graph '{}'.", source->name());
    }

    graph_ptr_t rootGraph_;
    // program-holder-exempt: borrow-or-foreign-type -- a reference to the program the encoder
    // was handed; its caller owns it for the encode.
    camel::runtime::Program &program_;
    camel::runtime::GraphIdAllocator *freshIds_;
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys_;
    const std::vector<graph_ptr_t> *extraRoots_;
    /// The graphs the caller bound from unit bodies before this encode, by their compile graph:
    /// the encode of such a graph is that bound graph at the number it was bound at.
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded_;
    /// The entry program's own encode: a placeholder declaration graph it reaches is encoded
    /// empty and its body is loaded into the program after the encode (`loadUnitBodies`).
    bool placeholderBodiesLoadLater_;
    /// The static values are made after the program's tables are attached, not while the graphs
    /// are built: the caller holds the deferred set and materializes it then.
    bool deferFunctionStatics_ = false;
    /// When given, the number each compile graph of this encode took in the program, keyed by the
    /// compile graph's own id: a program of its own encodes its graphs at fresh numbers, and a
    /// by-name function constant of a loaded body resolves through this map when the graph is one
    /// this encode built rather than a body the caller preloaded at its entry-program number.
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers_ = nullptr;
    /// When given, the number a compile graph stands at in the program instead of a fresh one,
    /// keyed by the compile graph's own id: a program of its own pins the entry program's tables,
    /// and a graph a by-name key names -- a named function target the encode builds from source --
    /// has to stand at the entry-program number the key resolves to, or the function value and the
    /// table would name two graphs under one key (`validateRuntimeGraphCalls`).
    const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers_ = nullptr;
    /// The module whose declarations the entry program's root keeps in its subgraph list, when
    /// this is the entry program's own encode: null in every other encode, which keeps every
    /// subgraph of its roots.
    const std::string *rootModule_ = nullptr;
    // The root's own subgraph list when the root is shared: only these are this program's.
    const std::vector<graph_ptr_t> *rootSubGraphs_ = nullptr;
    std::vector<DeferredStaticSlot> deferred_;
    std::vector<PreparedGraph> prepared_;
    std::unordered_map<DraftGraphBuilder *, PreparedGraph *> preparedBySource_;
    std::unordered_map<runtime::GraphId, PreparedGraph *> preparedById_;
    std::unordered_map<runtime::GraphId, PreparedGraph *> preparedByRuntimeId_;
    /// How far the run got, for `abandon`: the first `constructedCount_` graphs are built in
    /// their memory, the first `boundCount_` are in the program's table.
    size_t constructedCount_ = 0;
    size_t boundCount_       = 0;
};

} // namespace

struct DeferredFunctionValues::Impl {
    std::vector<std::unique_ptr<EncodeSession>> sessions;
};

DeferredFunctionValues::DeferredFunctionValues()  = default;
DeferredFunctionValues::~DeferredFunctionValues() = default;

std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
    const std::vector<graph_ptr_t> &extraRoots,
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers, const std::string *rootModule,
    const std::vector<graph_ptr_t> *rootSubGraphs) {
    auto deferred   = std::make_unique<DeferredFunctionValues>();
    deferred->impl_ = std::make_unique<DeferredFunctionValues::Impl>();
    auto session    = std::make_unique<EncodeSession>(
        rootGraph,
        program,
        nullptr,
        directCalleeKeys,
        &extraRoots,
        nullptr,
        true,
        true,
        encodedNumbers,
        nullptr,
        rootModule,
        rootSubGraphs);
    session->run();
    deferred->impl_->sessions.push_back(std::move(session));
    return deferred;
}

std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
    const std::vector<graph_ptr_t> &roots, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded,
    bool placeholderBodiesLoadLater, std::vector<camel::runtime::GCGraph *> *encodedRoots,
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers,
    const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers) {
    auto deferred   = std::make_unique<DeferredFunctionValues>();
    deferred->impl_ = std::make_unique<DeferredFunctionValues::Impl>();
    for (const graph_ptr_t &root : roots) {
        if (root == nullptr) {
            continue;
        }
        auto session = std::make_unique<EncodeSession>(
            root,
            program,
            freshIds,
            directCalleeKeys,
            nullptr,
            preloaded,
            placeholderBodiesLoadLater,
            true,
            encodedNumbers,
            fixedNumbers);
        session->run();
        if (encodedRoots != nullptr) {
            encodedRoots->push_back(program.root());
        }
        deferred->impl_->sessions.push_back(std::move(session));
    }
    return deferred;
}

void materializeDeferredFunctionValues(
    const camel::runtime::Program &program, DeferredFunctionValues &deferred) {
    GUARD(
        deferred.impl_ != nullptr,
        "The deferred function values of a program cannot be materialized.");
    for (const auto &session : deferred.impl_->sessions) {
        if (session != nullptr) {
            session->materializeStaticSlots();
        }
    }
    // The tables are attached and the values are made, so a direct call written by name resolves
    // in the program. The encoder's checks asked the fact layer about these graphs before the
    // tables existed and before the program was readable; the same questions are asked again with
    // the program being encoded answering for its graphs and the binding the tables give. The
    // answers the tables leave as the checks found them stay; a name that was unbound and now
    // resolves is a changed read, and the fact is computed again from the resolved callee. The
    // resolution is scoped to these questions: the program is not marked readable to other
    // readers, and a failed compile withdraws it with the stack.
    if (program.root() != nullptr && program.envTables() != nullptr &&
        program.context() != nullptr) {
        camel::core::context::ScopedFactsProgram checkedProgram(&program);
        for (const auto &session : deferred.impl_->sessions) {
            if (session != nullptr) {
                session->reaskOrderReadings();
            }
        }
    }
}

void encodeToRuntimeProgram(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
    const std::vector<graph_ptr_t> &extraRoots,
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded,
    bool placeholderBodiesLoadLater,
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers,
    const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers) {
    EncodeSession(
        rootGraph,
        program,
        freshIds,
        directCalleeKeys,
        &extraRoots,
        preloaded,
        placeholderBodiesLoadLater,
        false,
        encodedNumbers,
        fixedNumbers)
        .run();
    CAMEL_LOG_INFO_S(
        "GIREncode",
        "Encoded runtime root '{}' with {} runtime graphs.",
        program.root() ? program.root()->name() : std::string{"<null>"},
        program.size());
}

} // namespace camel::compile::gir
