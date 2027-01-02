// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime-native graph draft session.
 *
 * Commit is deliberately closure-wide rather than per-graph. A runtime rewrite
 * may change direct callee graphs, dependency registries, and static Function
 * objects in the same transaction, so the session re-encodes the whole
 * reachable closure and rewires all runtime graph references before replacing
 * the manager-owned root.
 */

#include "camel/runtime/draft_session.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/runtime/graph_ref_check.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "runtime/graph_build.h"
#include "runtime/graph_validate.h"

#include "camel/core/build_mode.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/composite.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/intern.h"
#include "camel/profile/profile.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/resources.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/pointer_set.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <format>
#include <mutex>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string_view>
#include <unordered_set>

namespace camel::runtime {

using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;
namespace mm = camel::core::mm;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

namespace {

using GraphMap    = std::unordered_map<GCGraph *, GCGraph *>;
using ObjectCache = std::unordered_map<const Object *, Object *>;
using ObjectSet   = std::unordered_set<const Object *>;
/// Receives the graph a function constant names, with the function value the constant is.
using GraphVisitor = std::function<void(GraphId, const Function *)>;

template <typename T> void hashCombine(size_t &seed, const T &value) {
    const size_t h = std::hash<T>{}(value);
    seed ^= h + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
}

RuntimeDraftIdentity makeRuntimeDraftIdentity(GCGraph *graph) {
    ASSERT(graph != nullptr, "Runtime draft identity requires a non-null source graph.");
    return RuntimeDraftIdentity{
        .sourceGraph = graph,
        .mangledName = graph->mangledName(),
        .name        = graph->name(),
    };
}

void visitGraphsInStaticSlot(
    const camel::core::context::context_ptr_t &context, slot_t slot, Type *type,
    const GraphVisitor &visitor, ObjectSet &visited) {
    if (!shouldTraverseStaticSlotType(type) || slot == NullSlot) {
        return;
    }

    Object *object = fromSlot<Object *>(slot);
    if (!object || !visited.insert(object).second) {
        return;
    }

    switch (type->code()) {
    case TypeCode::Function: {
        auto *func = fromSlot<::Function *>(slot);
        if (!func) {
            return;
        }
        const GCStaticFunctionTarget target = staticFunctionTargetOf(*func);
        visitor(target.id, func);
        if (::Tuple *closure = func->tuple()) {
            // The layout the function was created with: a native value names no graph, and a
            // closure's slots are traced with the layout the value was made with, never one the
            // graph's current version would answer.
            auto *closureType = const_cast<TupleType *>(func->closureType());
            for (size_t i = 0; i < closureType->size(); ++i) {
                if (!shouldTraverseStaticSlotType(closureType->typeAt(i))) {
                    continue;
                }
                visitGraphsInStaticSlot(
                    context,
                    closure->get<slot_t>(i),
                    closureType->typeAt(i),
                    visitor,
                    visited);
            }
        }
        break;
    }
    case TypeCode::Tuple: {
        auto *tuple     = fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            if (!shouldTraverseStaticSlotType(tupleType->typeAt(i))) {
                continue;
            }
            visitGraphsInStaticSlot(
                context,
                tuple->get<slot_t>(i),
                tupleType->typeAt(i),
                visitor,
                visited);
        }
        break;
    }
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        if (!shouldTraverseStaticSlotType(arrayType->elemType())) {
            return;
        }
        // A flat read indexes the elements the array holds (`numel`), not its first extent
        // (`size`): a later extent zero leaves no element while the first stays positive.
        for (size_t i = 0; i < array->numel(); ++i) {
            visitGraphsInStaticSlot(
                context,
                array->get<slot_t>(i),
                arrayType->elemType(),
                visitor,
                visited);
        }
        break;
    }
    case TypeCode::Struct: {
        auto *st         = fromSlot<::Struct *>(slot);
        auto *structType = static_cast<StructType *>(type);
        for (size_t i = 0; i < structType->size(); ++i) {
            if (!shouldTraverseStaticSlotType(structType->typeAt(i))) {
                continue;
            }
            visitGraphsInStaticSlot(
                context,
                st->get<slot_t>(i),
                structType->typeAt(i),
                visitor,
                visited);
        }
        break;
    }
    default:
        // A Map or a Set is a container of typed slots too.
        if (const auto *coll = camel::core::type::asCollectionType(type)) {
            camel::core::rtdata::table::forEachSlot(
                fromSlot<camel::core::rtdata::Table *>(slot),
                coll,
                [&](slot_t inner, Type *innerType) {
                    visitGraphsInStaticSlot(context, inner, innerType, visitor, visited);
                });
        }
        break;
    }
}

// True when a function value in a static slot of this type can be rebound by cloneStaticSlot.
bool staticTypeMayNameFunctions(Type *type) {
    if (!shouldTraverseStaticSlotType(type)) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Function:
        return true;
    case TypeCode::Tuple: {
        const auto *tupleType = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            if (staticTypeMayNameFunctions(tupleType->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array:
        return staticTypeMayNameFunctions(static_cast<ArrayType *>(type)->elemType());
    case TypeCode::Struct: {
        const auto *structType = static_cast<StructType *>(type);
        for (size_t i = 0; i < structType->size(); ++i) {
            if (staticTypeMayNameFunctions(structType->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    default:
        // A Map or a Set may hold function values; other objects (strings, tensors, ...) do not.
        return camel::core::type::asCollectionType(type) != nullptr;
    }
}

// The static slots this draft reads as values: a function value that is passed on, stored or
// returned is a program value read through the static slot, so a new graph keeps that value in the
// program it was (principles 11.3). A function constant used only as a CALL's callee is a call, not
// a value read: the call follows the graph the new program holds. A slot both read and called is
// kept as a value, and a direct call is a FUNC whose callee id follows the new program's graph.
std::unordered_set<size_t> staticSlotsReadAsValues(const GraphDraft &draft) {
    std::unordered_set<size_t> valueHeld;
    const size_t count     = draft.nodeSlotCount();
    const auto staticTypes = draft.staticSlotTypes();
    for (gc_node_ref_t ref = 0; ref < count; ++ref) {
        if (!draft.alive(ref)) {
            continue;
        }
        const auto *header = draft.header(ref);
        if (header == nullptr || header->kind != GCNodeKind::Data || header->dataIndex >= 0) {
            continue;
        }
        const size_t index = static_cast<size_t>(-static_cast<int64_t>(header->dataIndex));
        if (index == 0 || index >= staticTypes.size() ||
            !staticTypeMayNameFunctions(staticTypes[index])) {
            continue;
        }
        // The value a graph returns is read by the graph itself: the return is its own slot and
        // not a user node, so a function value returned directly would otherwise look like one
        // only called and be cloned into the program instead of staying where it is.
        bool valueUse = !draft.normUsersOf(ref).empty() || draft.returnNode() == ref;
        for (const gc_node_ref_t user : draft.withUsersOf(ref)) {
            const auto *userHeader = draft.header(user);
            if (userHeader != nullptr && userHeader->kind == GCNodeKind::Call) {
                const auto inputs = draft.withInputsOf(user);
                if (!inputs.empty() && inputs.front() == ref) {
                    continue;
                }
            }
            valueUse = true;
            break;
        }
        if (valueUse) {
            valueHeld.insert(index);
        }
    }
    return valueHeld;
}

// The copy of the static value `slot` for the graphs of `program`: a function value whose graph
// this commit encoded becomes one of the copy; one whose graph `program` already holds stays in
// the program it is in.
slot_t cloneStaticSlot(
    const camel::core::context::context_ptr_t &context, slot_t slot, Type *type,
    const Program *program, ObjectCache &objectCache,
    const std::unordered_map<GCGraph *, GCGraph *> *fresh   = nullptr,
    const std::unordered_map<GraphId, GCGraph *> *freshById = nullptr) {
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

    // A child of a value this copy is building: the value the cache already answers for belongs to
    // another holder of the copy; a value the recursion makes here is owned by the slot the copy
    // writes it into. The child takes the one count the copy returned, the same rule a deep copy of
    // a function value keeps for its closure, so a pool constant nested in another (a closure
    // capture, an array of function values) is held once by the reference the copy makes and not
    // once more by the call that made it. The count a new child is made with is given back after
    // the copy's slot has retained it: releasing it before the slot holds it would free the child
    // under count mode. A child the cache already answers for is not given back -- its first
    // holder keeps the count it took.
    std::vector<Object *> adopted;
    const auto cloneChild = [&](slot_t childSlot, Type *childType) -> slot_t {
        if (!shouldTraverseStaticSlotType(childType) || childSlot == NullSlot) {
            return childSlot;
        }
        Object *child = fromSlot<Object *>(childSlot);
        if (child == nullptr) {
            return childSlot;
        }
        const bool cached = objectCache.find(child) != objectCache.end();
        const slot_t cloned =
            cloneStaticSlot(context, childSlot, childType, program, objectCache, fresh, freshById);
        if (!cached && cloned != childSlot) {
            if (Object *value = fromSlot<Object *>(cloned)) {
                adopted.push_back(value);
            }
        }
        return cloned;
    };
    const auto releaseAdopted = [&]() {
        for (Object *value : adopted) {
            value->releaseCount();
        }
        adopted.clear();
    };

    switch (type->code()) {
    case TypeCode::Function: {
        auto *func         = fromSlot<::Function *>(slot);
        const GCStaticFunctionTarget target = staticFunctionTargetOf(*func);
        auto *held                          = const_cast<GCGraph *>(target.graph);
        GCGraph *inProgram = nullptr;
        if (held != nullptr) {
            if (fresh != nullptr) {
                if (const auto encoded = fresh->find(held); encoded != fresh->end()) {
                    inProgram = encoded->second;
                }
            }
            // The graph this commit means is the one the program holds under the number the
            // value names: the value's own graph when the program holds it, and the version
            // that replaced it otherwise. A value can name a version older than the one the
            // commit replaces (a pass keeps a function value read as a value on the program it
            // was made in), and the version the commit made for the id is the copy it is
            // encoding, which the program does not hold yet: `freshById` answers for it before
            // the program's own table does. A graph that has no id yet belongs to a build still
            // in progress and stays on the program the value names.
            if (inProgram == nullptr && freshById != nullptr && isValid(held->id())) {
                if (const auto encoded = freshById->find(held->id()); encoded != freshById->end()) {
                    inProgram = encoded->second;
                }
            }
            if (inProgram == nullptr && isValid(held->id())) {
                inProgram = program->graph(held->id());
            }
        }

        // A value whose graph `program` holds becomes one of the copy of that graph; a graph of
        // another program stays the graph the value holds. It is a constant of the program's pool
        // and takes no graph hold of the program it names. A target Count mode has swept is kept
        // as the value names it, not dereferenced: what a commit does with such a value is not
        // this walk's to decide.
        //
        // The copy names a graph `program` holds: it takes the table `program` derives for its
        // graph when the program has its tables. The copy may not be constructed yet (the encode
        // writes a graph's static values before its body), so the table is read from the set the
        // program carries, by the module the value's own table names, not from the copy's graph;
        // the root table answers for a value whose table names no module of the set. A graph
        // whose table the program has no entry for yet (the program carries no set) keeps the
        // table the value carries.
        const EnvTable *sourceTable = func->envTable();
        const EnvTable *targetTable = nullptr;
        if (inProgram != nullptr && program->envTables() != nullptr) {
            targetTable = sourceTable != nullptr
                              ? program->envTables()->table(sourceTable->moduleKey())
                              : nullptr;
            if (targetTable == nullptr) {
                targetTable = program->rootTable();
            }
        }
        const EnvTable *cloneTable = targetTable != nullptr ? targetTable : sourceTable;
        GCGraph *cloneGraph        = inProgram != nullptr ? inProgram : func->graph();
        // A value written by name keeps its environment-table key: the clone's graph is the version
        // the program holds at the key's number, and the copy still names that graph by the key.
        auto *cloned = ::Function::createConstant(
            cloneGraph,
            func->closureType(),
            mm::autoSpace(),
            cloneTable,
            func->nameSym());
        objectCache.emplace(object, cloned);

        if (::Tuple *closure = func->tuple()) {
            ::Tuple *clonedClosure       = cloned->tuple();
            const TupleType *closureType = cloned->closureType();
            for (size_t i = 0; i < closureType->size(); ++i) {
                clonedClosure->set<slot_t>(
                    i,
                    cloneChild(closure->get<slot_t>(i), closureType->typeAt(i)),
                    closureType);
            }
        }
        releaseAdopted();
        return toSlot<Object *>(cloned);
    }
    case TypeCode::Tuple: {
        auto *tuple       = fromSlot<::Tuple *>(slot);
        auto *tupleType   = static_cast<TupleType *>(type);
        auto *clonedTuple = ::Tuple::create(tupleType->size(), mm::autoSpace());
        objectCache.emplace(object, clonedTuple);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            clonedTuple->set<slot_t>(
                i,
                cloneChild(tuple->get<slot_t>(i), tupleType->typeAt(i)),
                tupleType);
        }
        releaseAdopted();
        return toSlot<Object *>(clonedTuple);
    }
    case TypeCode::Array: {
        auto *array     = fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<ArrayType *>(type);
        // A compact array is pure data (include/camel/core/rtdata/array.h: the storage class comes
        // from the element type), so its clone is the value's own element type and extents, and
        // `Array::clone` reads both from the value rather than from the type the slot is declared
        // with. The declared type may state neither: `Tensor` — the alias's transitional spelling
        // — means "numeric, the element type is not written down", and a value cloned under it came
        // out a slot array with no element type at one slot an element. A kernel that reads the
        // value by its dtype then refused (`sum: Unsupported Tensor dtype`, `matmul: ...`,
        // `subtract: ...`) and a reader that asks for the width of an element got one the value
        // has not (`to_bytes`). A native multidimensional array is its element type and its shape
        // (design principles 7.4), and an unstated element type means the type does not say which
        // one the value has — not that the value has none — so the clone takes the value's, the
        // rule the `nn`/`optim` tensor leaf already follows.
        if (array != nullptr && array->isCompact()) {
            auto *clonedArray =
                static_cast<::Array *>(array->clone(mm::autoSpace(), arrayType, false));
            objectCache.emplace(object, clonedArray);
            return toSlot<Object *>(clonedArray);
        }
        // A slot array is a container of references, whose elements are cloned with the type the
        // element states (a closure names a graph of `program`). The clone has the value's own
        // extents and element count: the size overload is the rank-1 convenience
        // (include/camel/core/rtdata/array.h): a multi-dimensional value that went through it came
        // out rank 1 with its first extent's worth of elements, so a (2, 3) file bound to a
        // parameter read back as [2] with two elements and a matmul of two such values failed with
        // "inner dimensions differ: 2 vs 3".
        auto *clonedArray = ::Array::create(mm::autoSpace(), arrayType, array->shapeSpan());
        objectCache.emplace(object, clonedArray);
        for (uint64_t i = 0; i < array->numel(); ++i) {
            clonedArray->set<slot_t>(
                i,
                cloneChild(array->get<slot_t>(i), arrayType->elemType()),
                arrayType);
        }
        releaseAdopted();
        return toSlot<Object *>(clonedArray);
    }
    case TypeCode::Struct: {
        auto *st           = fromSlot<::Struct *>(slot);
        auto *structType   = static_cast<StructType *>(type);
        auto *clonedStruct = ::Struct::create(structType->size(), mm::autoSpace());
        objectCache.emplace(object, clonedStruct);
        for (size_t i = 0; i < structType->size(); ++i) {
            clonedStruct->set<slot_t>(
                i,
                cloneChild(st->get<slot_t>(i), structType->typeAt(i)),
                structType);
        }
        releaseAdopted();
        return toSlot<Object *>(clonedStruct);
    }
    default:
        // A Map or a Set may hold function values, which name graphs: its slots are rewritten
        // like the elements of an array. It is copied only when a slot changed.
        if (const auto *coll = camel::core::type::asCollectionType(type)) {
            namespace rtdata = camel::core::rtdata;
            Object *cloned   = rtdata::table::withSlots(
                fromSlot<rtdata::Table *>(slot),
                coll,
                mm::autoSpace(),
                [&](slot_t inner, Type *innerType) { return cloneChild(inner, innerType); });
            releaseAdopted();
            objectCache.emplace(object, cloned);
            return toSlot<Object *>(cloned);
        }
        // Other objects (strings, tensors, ...) refer to no graph: the rewritten graph shares
        // them. Copying would duplicate every weight a program captures on every rewrite.
        return slot;
    }
}

void pushUniqueGraph(std::vector<GraphId> &graphs, GraphId graph) {
    if (isValid(graph) && std::find(graphs.begin(), graphs.end(), graph) == graphs.end()) {
        graphs.push_back(graph);
    }
}

/// The static slots a live node of the draft stands on: the constants the graph still reads. A
/// rewrite erases the node that read a constant and leaves the slot behind, and what the graph
/// refers to is what its live nodes name -- the callee of a call or a bind, and the graphs inside
/// the constants they read -- never what an erased node once did. Slot 0 is the reserved place and
/// is never read.
std::vector<bool> liveStaticSlots(const GraphDraft &draft) {
    std::vector<bool> live(draft.staticSlots().size(), false);
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const DraftNodeHeader *header = draft.header(id);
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

/// A graph a group member's function value names that encode() fills into static slot `slot`.
/// The slot is Null until then, so a walk that counts what the draft refers to before encode()
/// takes the graph from here, at the place the value would sit. Once the value is in the slot the
/// walk reads it from the slot itself; naming the graph here as well only repeats the same id.
struct PendingStaticGraphRef {
    size_t slot   = 0;
    GraphId graph = GraphId::Invalid;
};

std::vector<GraphId> collectStaticGraphRefs(
    const camel::core::context::context_ptr_t &context, std::span<const slot_t> staticSlots,
    Type *staticType, std::span<const PendingStaticGraphRef> pending = {}) {
    std::vector<GraphId> refs;
    if (!staticType || staticType->code() != TypeCode::Tuple) {
        return refs;
    }

    auto *tupleType = static_cast<TupleType *>(staticType);
    ObjectSet visited;
    for (size_t i = 1; i < staticSlots.size() && i < tupleType->size(); ++i) {
        for (const PendingStaticGraphRef &ref : pending) {
            if (ref.slot == i) {
                pushUniqueGraph(refs, ref.graph);
            }
        }
        if (!shouldTraverseStaticSlotType(tupleType->typeAt(i))) {
            continue;
        }
        visitGraphsInStaticSlot(
            context,
            staticSlots[i],
            tupleType->typeAt(i),
            [&](GraphId graph, const Function *value) {
                // A function value written by name names its graph through a by-name static
                // reference entry, not a by-value one: the key is what the reference table holds
                // for it, so the target graph is not a by-value static reference of this graph.
                if (value != nullptr && value->nameSym() != camel::core::kEmptySym) {
                    return;
                }
                pushUniqueGraph(refs, graph);
            },
            visited);
    }
    return refs;
}

void visitDraftGraphs(
    const camel::core::context::context_ptr_t &context, const GraphTransaction &transaction,
    const GraphVisitor &visitor, bool keepValueHeldFunctions = false) {
    const auto &draft = transaction.graph();
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const GraphId named = draft.namedGraphOf(id);
        if (isValid(named)) {
            visitor(named, nullptr);
        }
    }

    const auto staticSlotTypes = draft.staticSlotTypes();
    if (!staticSlotTypes.empty()) {
        // A value-held function keeps its value and that value's program: the graph it names is
        // not a graph this commit delivers (a pass may not hand back a graph it was not given).
        const std::unordered_set<size_t> valueHeldSlots =
            keepValueHeldFunctions ? staticSlotsReadAsValues(draft) : std::unordered_set<size_t>{};
        ObjectSet visited;
        const std::vector<bool> live = liveStaticSlots(draft);
        for (size_t i = 1; i < draft.staticSlots().size(); ++i) {
            camel::core::type::Type *slotType =
                i < staticSlotTypes.size() ? staticSlotTypes[i] : nullptr;
            if (!live[i] || valueHeldSlots.contains(i) || !shouldTraverseStaticSlotType(slotType)) {
                continue;
            }
            visitGraphsInStaticSlot(context, draft.staticSlots()[i], slotType, visitor, visited);
        }
    }
}

std::vector<GraphId> collectDraftDependencyGraphs(const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::vector<GraphId> dependencies;
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        pushUniqueGraph(dependencies, draft.namedGraphOf(id));
    }
    return dependencies;
}

/// The type of the draft's static area. A commit asks twice for every graph of the closure
/// (for the size, then to encode), and most of those graphs are not changed by the rewrite:
/// when the members are the ones the graph the draft came from already has, that graph's type
/// is the answer, and nothing is added to the permanent space, which never releases.
TupleType *draftStaticDataType(const GraphTransaction &transaction, const GCGraph *fallback) {
    const auto &draft    = transaction.graph();
    auto *known          = fallback ? const_cast<TupleType *>(fallback->staticDataType()) : nullptr;
    const auto slotTypes = draft.staticSlotTypes();
    if (slotTypes.empty()) {
        return known;
    }
    if (known && known->size() == slotTypes.size()) {
        bool same = true;
        for (size_t i = 0; same && i < slotTypes.size(); ++i) {
            same = known->typeAt(i) == slotTypes[i];
        }
        if (same) {
            return known;
        }
    }
    return TupleType::layout(slotTypes);
}

std::vector<GraphId> collectDraftStaticGraphRefs(
    const camel::core::context::context_ptr_t &context, const GraphTransaction &transaction,
    const TupleType *staticDataType, std::span<const PendingStaticGraphRef> pending = {},
    bool keepValueHeldFunctions = false) {
    const auto &draft = transaction.graph();
    // A value-held function stays in the program it came from: the new graph keeps the value, so
    // it does not need the graph that value names, and naming it here would copy a graph of
    // another program into this one (a pass may not hand back a graph it was not given).
    const std::unordered_set<size_t> valueHeldSlots =
        keepValueHeldFunctions ? staticSlotsReadAsValues(draft) : std::unordered_set<size_t>{};
    std::vector<slot_t> slots(draft.staticSlots().begin(), draft.staticSlots().end());
    const std::vector<bool> live = liveStaticSlots(draft);
    for (size_t i = 1; i < slots.size(); ++i) {
        if (!live[i] || valueHeldSlots.contains(i)) {
            slots[i] = NullSlot;
        }
    }
    // A pending slot may already hold the function value encode() filled in before the members were
    // built, and that value names a member block that is only constructed when its own turn comes:
    // the graph id in it is not readable yet. The graph is counted through `pending`, at the slot
    // the value stands in; walking the value too could only repeat that reference, and until the
    // member is built it would not even repeat the same id.
    for (const PendingStaticGraphRef &ref : pending) {
        if (ref.slot < slots.size()) {
            slots[ref.slot] = NullSlot;
        }
    }
    // A pending function value's graph is counted at its slot only while the node that reads the
    // slot is live: a dead one is freed before encode writes it, as a dead value would be.
    std::vector<PendingStaticGraphRef> livePending;
    livePending.reserve(pending.size());
    for (const PendingStaticGraphRef &ref : pending) {
        if (ref.slot < live.size() && live[ref.slot] && !valueHeldSlots.contains(ref.slot)) {
            livePending.push_back(ref);
        }
    }
    std::vector<GraphId> staticGraphRefs;
    for (GraphId graph : collectStaticGraphRefs(
             context,
             slots,
             const_cast<TupleType *>(staticDataType),
             livePending)) {
        pushUniqueGraph(staticGraphRefs, graph);
    }
    return staticGraphRefs;
}

} // namespace

/// The nested graphs the draft keeps: a nested graph is one the graph still names, by a call or a
/// bind or by a constant it reads; one nothing names any more is not part of the program.
///
/// The module root is the other side of that rule, not an exception to it: the graphs it holds
/// nested are the functions the module declares (`createCompileGraph` makes every top-level
/// function inside the root and registers it there, src/compile/src/gir/builder_helpers.h). A
/// declaration is named by the module, not by a call, so a function nothing calls -- `fault_case`
/// in mm/writings -- is named by nothing this filter looks for. Filtering it out here is what made
/// a rewrite of the program drop a declaration: the walk that decides what a commit keeps follows
/// the root, the re-encoded root stopped naming the declaration, and the commit took it away
/// although no rewrite deleted it. Only deleting the declaration deletes it, so the root keeps
/// every nested graph its draft holds -- the draft says which one that is
/// (`GraphDraft::isModuleRoot`, set where it is made), so nothing passes it in.
std::vector<GraphId> collectDraftSubGraphs(
    const GraphTransaction &transaction, const std::vector<GraphId> &dependencies,
    const std::vector<GraphId> &staticGraphRefs) {
    const bool keepsDeclarations = transaction.graph().isModuleRoot();
    std::vector<GraphId> subGraphs;
    for (GraphId graph : transaction.graph().subGraphs()) {
        if (keepsDeclarations ||
            std::find(dependencies.begin(), dependencies.end(), graph) != dependencies.end() ||
            std::find(staticGraphRefs.begin(), staticGraphRefs.end(), graph) !=
                staticGraphRefs.end()) {
            pushUniqueGraph(subGraphs, graph);
        }
    }
    return subGraphs;
}

namespace {

uint64_t draftGraphOrigin(
    const camel::core::context::context_ptr_t &context, const RuntimeDraftIdentity &identity,
    const GraphTransaction &transaction);

/// The memory of a graph a session allocated and is encoding: when the encode is refused, the
/// target is freed by the session that owns it -- a block no graph was built in, or a graph the
/// encoder built and never got to hand to a program. `built` is set once the graph is constructed
/// in the memory.
struct AllocatedGraphGuard {
    GCGraph *memory = nullptr;
    bool built      = false;
    ~AllocatedGraphGuard() {
        if (memory != nullptr && std::uncaught_exceptions() > 0) {
            GCGraphBuildAccess::discard(memory, built);
        }
    }
};

// Encodes `draft` into `target` (`bytes` reserved), rewriting every graph reference to a new
// version through `fresh` (old graph -> its copy) or `freshById` (id -> the new version); the old
// version the program already holds is the fallback. Whether the draft is the module root's -- the
// nested graphs it holds are what the module declares, kept whether a call names them or not -- is
// the draft's own answer (`collectDraftSubGraphs`, `GraphDraft::isModuleRoot`). The target is the
// caller's until the caller binds it into a program; a refused encode leaves it freed.
GCGraph *encodeDraftGraph(
    const camel::core::context::context_ptr_t &context, const RuntimeDraftIdentity &identity,
    GraphTransaction &transaction, Program *program, GCGraph *target, size_t bytes,
    bool keepValueHeldFunctions = false, std::span<const PendingStaticGraphRef> pending = {},
    const std::unordered_map<GCGraph *, GCGraph *> *fresh   = nullptr,
    const std::unordered_map<GraphId, GCGraph *> *freshById = nullptr) {
    AllocatedGraphGuard guard{target};
    const auto &draft = transaction.graph();
    // A graph built from nothing is the compiler's or a pass's own product (a macro expansion
    // builds its graphs this way), so the record of each operator's call is written here from the
    // inputs the graph has now: the rewrites that built it are not edits, and a record that fell
    // behind them would be refused by the commit's own Oper check.
    // A draft opened over a published graph keeps the records that graph carries -- those are the
    // ones a program's edit is judged against (`graph_edges`, the Oper case), which is the whole
    // reason the record exists -- except for the nodes the draft rewrote in place. A record is the
    // types of the call's arguments, so a node whose inputs were rewritten (`setNormInputs`,
    // `setWithInputs`; `GraphDraft::lowLevelEdits`) carries a record that has fallen behind by
    // exactly the rewrite, and the draft itself says which nodes those are: the record is refreshed
    // there, where the call was changed, and nowhere else -- refreshing a graph whole would lose
    // the overload the compiler chose for the calls this draft did not touch.
    if (draft.baseGraph() == nullptr) {
        transaction.edit().refreshOperRecords();
    } else {
        // The draft names the nodes it rewrote in place (`lowLevelEdits`), and a record falls
        // behind when either of two things happens: the node itself is rewritten, or a value it
        // reads is rewritten and its record's argument type is now the old one. So the refresh
        // covers the noted nodes and the readers of them that are operator nodes -- and nothing
        // else. The set is gathered per noted node from its own edges (`usersOf`, one lookup per
        // slot), never by walking the graph for everyone who reads it: that would make the freeze
        // quadratic, and refreshing a graph whole would lose the overload the compiler chose for
        // the calls no rewrite of this draft touched.
        const std::span<const gc_node_ref_t> noted = draft.lowLevelEdits();
        std::vector<gc_node_ref_t> stale(noted.begin(), noted.end());
        for (const gc_node_ref_t id : noted) {
            for (const std::span<const gc_node_ref_t> readers :
                 {draft.normUsersOf(id),
                  draft.withUsersOf(id),
                  draft.orderUsersOf(id),
                  draft.syncUsersOf(id)}) {
                stale.insert(stale.end(), readers.begin(), readers.end());
            }
        }
        for (const gc_node_ref_t id : stale) {
            // `refreshOperRecord` writes the record of an operator node and skips every other kind:
            // a rewritten value that no operator reads is not stale in any record.
            transaction.edit().refreshOperRecord(id);
        }
    }
    TupleType *staticDataType = draftStaticDataType(transaction, identity.sourceGraph);
    // New versions the draft names resolve to their copies before the program holds them: the
    // commit encodes every copy before any is bound, and a group's members are all built before
    // any is bound into the group's program. Built before the static values are copied: a value
    // that names a graph by id takes the copy the commit made for it (`cloneStaticSlot`).
    std::unordered_map<GraphId, GCGraph *> freshVersions;
    const std::unordered_map<GraphId, GCGraph *> *newVersions = freshById;
    if (newVersions == nullptr && fresh != nullptr) {
        for (const auto &[oldGraph, copy] : *fresh) {
            if (oldGraph != nullptr && copy != nullptr) {
                freshVersions.emplace(oldGraph->id(), copy);
            }
        }
        newVersions = &freshVersions;
    }
    // The branches this primitive began must be one of the two endings: the close
    // (`finishBranch`) records one and a give-up (`discard`) the other
    // (`camel/runtime/branch_draft.h`), and a branch begun and in neither list -- or given up and
    // then handed on anyway -- is refused here, naming the graph and the node. The question is
    // asked about the begun branches and not about every `Pick` the draft holds: a graph the front
    // end wrote carries branches of its own, and asking about those would refuse a graph for a
    // branch no pass here touched.
    {
        const auto &begun     = draft.begunBranches();
        const auto &finished  = draft.finishedBranches();
        const auto &discarded = draft.discardedBranches();
        const auto ended      = [](gc_node_ref_t pick, const std::vector<gc_node_ref_t> &list) {
            return std::find(list.begin(), list.end(), pick) != list.end();
        };
        for (const gc_node_ref_t pick : begun) {
            if (ended(pick, finished) || ended(pick, discarded)) {
                continue;
            }
            throw std::runtime_error(
                std::format(
                    "graph '{}' holds a Pick {} that was not written by a branch's close: it is a "
                    "branch begun and neither finished nor given up.",
                    identity.sourceGraph != nullptr ? identity.sourceGraph->name()
                                                    : std::string{"<built>"},
                    pick));
        }
    }

    const std::vector<GraphId> dependencies = collectDraftDependencyGraphs(transaction);
    const std::vector<GraphId> staticGraphRefs = collectDraftStaticGraphRefs(
        context,
        transaction,
        staticDataType,
        pending,
        keepValueHeldFunctions);
    const std::vector<GraphId> subGraphs =
        collectDraftSubGraphs(transaction, dependencies, staticGraphRefs);
    const std::vector<GraphId> ruleGraphs(draft.ruleGraphs().begin(), draft.ruleGraphs().end());
    const std::unordered_set<size_t> valueHeldSlots =
        keepValueHeldFunctions ? staticSlotsReadAsValues(draft) : std::unordered_set<size_t>{};
    // The live static area is read once: it decides both the slots the new graph keeps and the
    // by-name entries its reference table carries. The entries are the draft's own walk, so a
    // value kept as a value (`keepValueHeldFunctions`) keeps its key exactly as a value the commit
    // clones does.
    const std::vector<bool> live              = liveStaticSlots(draft);
    const std::vector<GCGraphRef> namedRefs   = draft.namedReferenceEntries(&live);
    const std::vector<GCGraphRef> runtimeRefs = mergeGraphRefs(
        dependencies,
        subGraphs,
        staticGraphRefs,
        ruleGraphs,
        namedRefs,
        draft.baseGraph());

    std::vector<slot_t> staticSlots(draft.staticSlots().begin(), draft.staticSlots().end());
    // Slots whose copy the object cache already held: the copy was made for another slot, and
    // the pool of the graph being built takes its own count for it below.
    std::vector<size_t> cachedStaticSlots;
    // A constant no live node reads is freed: it would keep alive the graphs it refers to.
    for (size_t i = 1; i < staticSlots.size(); ++i) {
        if (!live[i]) {
            staticSlots[i] = NullSlot;
        }
    }
    if (auto *tupleType = staticDataType) {
        if (staticSlots.size() < tupleType->size()) {
            staticSlots.resize(tupleType->size(), NullSlot);
        }
        // A value-held function stays on its old program only when the pass that commits defines
        // its scope over calls; every other commit clones the value with the graphs it names.
        ObjectCache objectCache;
        for (size_t i = 1; i < tupleType->size(); ++i) {
            if (!shouldTraverseStaticSlotType(tupleType->typeAt(i)) || valueHeldSlots.contains(i)) {
                continue;
            }
            // The cache already answers for this value: the copy is the one another slot made,
            // and it brought no count of its own for this slot's pool (see the hand-over below).
            bool cached = false;
            if (Object *object = fromSlot<Object *>(staticSlots[i])) {
                cached = objectCache.find(object) != objectCache.end();
            }
            staticSlots[i] = cloneStaticSlot(
                context,
                staticSlots[i],
                tupleType->typeAt(i),
                program,
                objectCache,
                fresh,
                newVersions);
            if (cached) {
                cachedStaticSlots.push_back(i);
            }
        }
    }

    const auto payloadShape = describeDraftNativePayload(draft);
    // The node chunks are blocks of their own: the graph space can run out while they are made.
    GCGraph *encoded = nullptr;
    try {
        // The derivation leaves the pool's ownership of the slot counts off: the hand-over below
        // turns it on once it has moved the draft's counts to the pool and taken the pool's own
        // for the rest. The checks between can refuse the encode, and a refused encode leaves the
        // counts with the draft.
        encoded = GCGraphBuildAccess::constructInPlace(
            target,
            bytes,
            draft.id(),
            GCGraphDerivation{draft.typeSpecializationRoot(), draft.flags()},
            [&] {
                auto *record = createGraphDebugRecord(
                    identity.mangledName,
                    identity.name,
                    draft.nameComesFromSource());
                recordDraftDebugData(record, draft);
                return record;
            }(),
            draft.funcType(),
            draft.frameSlotTypes(),
            loopCollectionFrameSlots(draft),
            staticDataType,
            draft.closureType(),
            draft.outerGraphId(),
            runtimeRefs,
            payloadShape,
            [&](GCGraphPayloadArena &payload) { emitDraftNativePayload(draft, payload); },
            staticSlots,
            [program, newVersions](GraphId id) -> GCGraph * {
                if (newVersions != nullptr) {
                    if (const auto found = newVersions->find(id); found != newVersions->end()) {
                        return found->second;
                    }
                }
                return program != nullptr ? program->graph(id) : nullptr;
            });
    } catch (const mm::MemoryExhausted &e) {
        throw GraphSpaceExhausted(
            e,
            bytes,
            identity.name,
            draftGraphOrigin(context, identity, transaction));
    } catch (const std::runtime_error &e) {
        // The payload writer refuses a draft whose node names an input that is not a node of it (a
        // hole a pass left in an input list) and says which node; the graph is what only this
        // function knows, and a refusal that names a node of no graph is a number nobody can look
        // up.
        throw std::runtime_error(
            std::format("the draft of graph '{}' cannot be encoded: {}", identity.name, e.what()));
    }
    guard.built = true;
    // The same four checks the frozen graph gets (camel/runtime/graph_ref_check.h), run on the
    // graph this draft produced: a draft can hold a number its own graph cannot resolve, and a
    // graph that is refused by EdgeChecker and published here would be two answers to one question.
    // A refusal names the graph, the node or region, and the reference, and the pipeline reports it
    // against the pass that built the draft.
    if (const auto violations = camel::runtime::crossReferenceViolations(*encoded);
        !violations.empty()) {
        std::string message = std::format(
            "the draft of graph '{}' cannot be encoded: {}",
            identity.name,
            violations.front());
        for (size_t i = 1; i < violations.size(); ++i) {
            message += std::format("; {}", violations[i]);
        }
        throw std::runtime_error(message);
    }
    // The static area of the graph holds the slots the encoder prepared: a value it carried as
    // the draft had it is the graph's pool's from here on, and the draft hands that count over;
    // a value the draft only borrows is retained for the pool by the same call. A slot the
    // encoder replaced with a copy (a function value, a tuple of them), cleared as dead, or made
    // compile-only keeps its count with the draft: the commit that delivers gives it back when it
    // settles (`resetAfterCommit`), and a commit that is refused leaves it to the draft to give
    // back when it goes.
    transaction.edit().handOverCarriedStaticSlots(staticSlots);
    if (draft.holdsStaticSlotCounts()) {
        // A copied slot whose value the object cache already held shares the copy made for
        // another slot: that copy's one count is the first slot's, so this pool takes a count of
        // its own for the copy it holds, as it does for a value it carries from a borrowed slot.
        // The pool owns the counts of the slots it holds from here on (`~GCGraph` returns them).
        for (const size_t i : cachedStaticSlots) {
            retainStaticSlotValue(staticSlots[i], staticDataType->typeAt(i));
        }
        GCGraphBuildAccess::poolOwnsStaticCounts(encoded);
    }
    return encoded;
}

} // namespace

namespace {

/// The bytes of a draft whose pending function values name the graphs `pending` records: the
/// value is not in its slot yet, so the graph it will hold is counted here, where the old real
/// value stood. A commit has none; a group's encode passes the members its values were placed
/// for, so what the draft reserves is what encode() writes into it.
size_t draftGraphBytesWithPending(
    const camel::core::context::context_ptr_t &context, const GraphTransaction &transaction,
    const GCGraph *fallback, std::span<const PendingStaticGraphRef> pending,
    bool keepValueHeldFunctions = false) {
    const auto &draft                           = transaction.graph();
    TupleType *staticDataType                   = draftStaticDataType(transaction, fallback);
    const std::vector<GraphId> dependencyGraphs = collectDraftDependencyGraphs(transaction);
    const std::vector<GraphId> staticRefGraphs  = collectDraftStaticGraphRefs(
        context,
        transaction,
        staticDataType,
        pending,
        keepValueHeldFunctions);
    const std::vector<GraphId> subGraphs =
        collectDraftSubGraphs(transaction, dependencyGraphs, staticRefGraphs);
    const std::vector<GraphId> ruleGraphs(draft.ruleGraphs().begin(), draft.ruleGraphs().end());
    // The encode keeps the live static slots, so the by-name entries that name their values are
    // read off the same liveness the encode keeps (`namedReferenceEntries`).
    const std::vector<bool> live            = liveStaticSlots(draft);
    const std::vector<GCGraphRef> namedRefs = draft.namedReferenceEntries(&live);
    const std::vector<GCGraphRef> refs      = mergeGraphRefs(
        dependencyGraphs,
        subGraphs,
        staticRefGraphs,
        ruleGraphs,
        namedRefs,
        draft.baseGraph());
    std::vector<slot_t> staticSlots(draft.staticSlots().begin(), draft.staticSlots().end());
    if (staticDataType && staticSlots.size() < staticDataType->size()) {
        staticSlots.resize(staticDataType->size(), NullSlot);
    }
    return GCGraphBuildAccess::requiredBytes(
        refs,
        describeDraftNativePayload(draft),
        staticSlots,
        draft.frameSlotTypes(),
        loopCollectionFrameSlots(draft));
}

} // namespace

size_t draftGraphBytes(
    const camel::core::context::context_ptr_t &context, const GraphTransaction &transaction,
    const GCGraph *fallback, bool keepValueHeldFunctions) {
    return draftGraphBytesWithPending(context, transaction, fallback, {}, keepValueHeldFunctions);
}

namespace {

/// The source position a failure to encode the graph `identity` is reported at, which only
/// the session knows: the definition of the function the graph was compiled from; a graph a
/// rewrite created (a specialization, a copy) has none and is reported at its first node that
/// has one.
uint64_t draftGraphOrigin(
    const camel::core::context::context_ptr_t &context, const RuntimeDraftIdentity &identity,
    const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    uint64_t origin   = 0;
    if (const auto source = context ? context->sourceContext() : nullptr) {
        origin = source->debugMap().graphOrigin(draft.id());
    }
    return origin != 0 ? origin : draft.firstNodeOrigin();
}

/// Room for the runtime graph of the draft `identity`. A graph space at its limit is reported
/// with the graph's name and source position.
GCGraph *allocateGraph(
    const camel::core::context::context_ptr_t &context, const RuntimeDraftIdentity &identity,
    const GraphTransaction &transaction, size_t bytes) {
    try {
        return reinterpret_cast<GCGraph *>(mm::graphSpace().alloc(bytes, alignof(GCGraph)));
    } catch (const mm::MemoryExhausted &e) {
        throw GraphSpaceExhausted(
            e,
            bytes,
            identity.name,
            draftGraphOrigin(context, identity, transaction));
    }
}

/// A static value of `before` and the value the commit put in its place in `after` mean the
/// same: the same slot, or (a function value, a tuple of them) the copy the commit made, over the
/// same graph. Anything else that differs counts as a change.
bool sameStaticValue(slot_t before, slot_t after, Type *type) {
    if (before == after) {
        return true;
    }
    if (type == nullptr || before == NullSlot || after == NullSlot) {
        return false;
    }
    if (type->code() == TypeCode::Function) {
        auto *a              = fromSlot<::Function *>(before);
        auto *b              = fromSlot<::Function *>(after);
        const GraphId graphA = a->graph() != nullptr ? a->graph()->id() : GraphId::Invalid;
        const GraphId graphB = b->graph() != nullptr ? b->graph()->id() : GraphId::Invalid;
        // The commit's copy is a new graph version at the same id: two values name the same
        // graph when they name the same id, never when they hold the same object.
        if (graphA != graphB || a->tupleType() != b->tupleType()) {
            return false;
        }
        const ::Tuple *ca = a->tuple(), *cb = b->tuple();
        if (ca == nullptr || cb == nullptr) {
            return ca == cb;
        }
        for (size_t i = 0; i < a->tupleType()->size(); ++i) {
            if (!sameStaticValue(
                    ca->get<slot_t>(i),
                    cb->get<slot_t>(i),
                    a->tupleType()->typeAt(i))) {
                return false;
            }
        }
        return true;
    }
    if (type->code() == TypeCode::Tuple) {
        auto *tupleType = static_cast<TupleType *>(type);
        auto *a         = fromSlot<::Tuple *>(before);
        auto *b         = fromSlot<::Tuple *>(after);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            if (!sameStaticValue(a->get<slot_t>(i), b->get<slot_t>(i), tupleType->typeAt(i))) {
                return false;
            }
        }
        return true;
    }
    return false;
}

/**
 * The commit encoded `after` from the draft of `before`, and they have the same content: the
 * same records, edges, payloads, ports, anchors, permissions, attributes, frame and static
 * layout, the same
 * static values and the same graphs referred to. Source positions do not
 * count. A pass that asked to edit a graph and changed nothing leaves it the same graph to the
 * fact store (GCGraph::revision). Conservative: what it cannot compare counts as a change.
 */
bool sameGraphContentImpl(const GCGraph &before, const GCGraph &after) {
    const GCGraphNativePayload *a = before.nodePayload();
    const GCGraphNativePayload *b = after.nodePayload();
    if (a == nullptr || b == nullptr) {
        return false;
    }
    const auto sameArray = [](const auto *x, const auto *y, size_t n) {
        return n == 0 || (x != nullptr && y != nullptr && std::memcmp(x, y, n * sizeof(*x)) == 0);
    };
    // A node record's own typeId counts by its canonical id: two records whose types are one type
    // under `equals` (the names in a type's key erased) are the same content. A function type's
    // type function application is not part of its structure; the graph's own function type
    // compares that identity separately below.
    const auto &table    = camel::core::type::TypeTable::instance();
    const auto sameNodes = [&table](const GCNode *x, const GCNode *y, size_t n) {
        if (n == 0) {
            return true;
        }
        if (x == nullptr || y == nullptr) {
            return false;
        }
        constexpr size_t kTypeAt    = offsetof(GCNode, typeId);
        constexpr size_t kTypeBytes = sizeof(GCNode::typeId);
        for (size_t i = 0; i < n; ++i) {
            const auto *rx = reinterpret_cast<const unsigned char *>(&x[i]);
            const auto *ry = reinterpret_cast<const unsigned char *>(&y[i]);
            if (std::memcmp(rx, ry, kTypeAt) != 0 ||
                table.canonicalIdOf(x[i].typeId) != table.canonicalIdOf(y[i].typeId) ||
                std::memcmp(
                    rx + kTypeAt + kTypeBytes,
                    ry + kTypeAt + kTypeBytes,
                    sizeof(GCNode) - kTypeAt - kTypeBytes) != 0) {
                return false;
            }
        }
        return true;
    };
    if (a->nodeCount != b->nodeCount || a->edgeCount != b->edgeCount ||
        a->payloadWordCount != b->payloadWordCount || a->normPortCount != b->normPortCount ||
        a->withPortCount != b->withPortCount || a->closureCount != b->closureCount ||
        // An order edge and a sync edge are runs of the input table beside the ports, so the
        // chunks' tables (compared below) hold them; their counts are compared as well.
        a->orderEdgeCount != b->orderEdgeCount || a->syncEdgeCount != b->syncEdgeCount ||
        a->entryNode != b->entryNode || a->exitNode != b->exitNode ||
        a->outputNode != b->outputNode || a->returnNode != b->returnNode ||
        a->returnKind != b->returnKind ||
        table.canonicalId(before.funcType()) != table.canonicalId(after.funcType()) ||
        !camel::core::type::sameNominalApplication(before.funcType(), after.funcType()) ||
        table.canonicalId(before.closureType()) != table.canonicalId(after.closureType()) ||
        table.canonicalId(before.staticDataType()) != table.canonicalId(after.staticDataType()) ||
        before.hasNodePermissions() != after.hasNodePermissions() ||
        before.hasNodeAttrs() != after.hasNodeAttrs() || a->hasRegions != b->hasRegions) {
        return false;
    }
    // The columns, chunk by chunk: a chunk both graphs hold is the same chunk.
    for (gc_cnt_t c = 0; c < a->chunkCount; ++c) {
        const GCNodeChunk &x = *a->chunks[c];
        const GCNodeChunk &y = *b->chunks[c];
        if (&x == &y) {
            continue;
        }
        if (x.nodeCount != y.nodeCount || x.edgeCount != y.edgeCount ||
            !sameNodes(x.nodes(), y.nodes(), x.nodeCount) ||
            !sameArray(x.edges, y.edges, x.edgeCount) ||
            (a->hasPermissions && !sameArray(x.permissions, y.permissions, x.nodeCount)) ||
            (a->hasAttrs && !sameArray(x.attrs, y.attrs, x.nodeCount)) ||
            (a->hasRegions && !sameArray(x.regions, y.regions, x.nodeCount))) {
            return false;
        }
    }
    // The equivalences between nodes are content: a saturated graph is not the graph it was.
    if (a->writingCount != b->writingCount ||
        !sameArray(a->writings, b->writings, a->writingCount)) {
        return false;
    }
    if (a->regionCount != b->regionCount || a->regionPortCount != b->regionPortCount ||
        !sameArray(a->regionTable, b->regionTable, a->regionCount) ||
        !sameArray(a->regionPorts, b->regionPorts, a->regionPortCount)) {
        return false;
    }
    if (!sameArray(a->normPorts, b->normPorts, a->normPortCount) ||
        !sameArray(a->withPorts, b->withPorts, a->withPortCount) ||
        !sameArray(a->closure, b->closure, a->closureCount)) {
        return false;
    }
    // Payloads, node by node: an OPER's cached implementation pointer is not content.
    for (gc_node_ref_t ref = 0; ref < before.nodeCount(); ++ref) {
        if (before.node(ref)->kind == GCNodeKind::Oper) {
            if (before.nodeBodyAs<GCOperBody>(ref)->oper !=
                after.nodeBodyAs<GCOperBody>(ref)->oper) {
                return false;
            }
            continue;
        }
        const auto pa = before.nodePayloadBytes(ref), pb = after.nodePayloadBytes(ref);
        if (pa.size() != pb.size() || !sameArray(pa.data(), pb.data(), pa.size())) {
            return false;
        }
    }
    // The frame: the same slot types.
    const TupleType *fa = before.runtimeDataType(), *fb = after.runtimeDataType();
    if ((fa == nullptr) != (fb == nullptr) || (fa && fa->size() != fb->size())) {
        return false;
    }
    for (size_t i = 0; fa && i < fa->size(); ++i) {
        // By canonical id: two frames whose slot types are one type are the same frame.
        if (table.canonicalId(fa->typeAt(i)) != table.canonicalId(fb->typeAt(i))) {
            return false;
        }
    }
    // The graphs referred to, with the same roles. A by-value entry holds a graph; the reference
    // is the same one when the two name the same graph, whichever version of it each holds -- what
    // the target computes is the fact engine's business (closureRevision), not this revision's.
    if (before.refs().size() != after.refs().size() ||
        before.outerGraphId() != after.outerGraphId()) {
        return false;
    }
    for (size_t i = 0; i < before.refs().size(); ++i) {
        if (before.refRoles(i) != after.refRoles(i)) {
            return false;
        }
        const camel::core::SymId beforeName = before.refName(i);
        if (beforeName != after.refName(i)) {
            return false;
        }
        if (beforeName == camel::core::kEmptySym) {
            const GCGraph *beforeRef = before.refs()[i];
            const GCGraph *afterRef  = after.refs()[i];
            const GraphId beforeId   = beforeRef != nullptr ? beforeRef->id() : kInvalidGraphId;
            const GraphId afterId    = afterRef != nullptr ? afterRef->id() : kInvalidGraphId;
            if (beforeId != afterId) {
                return false;
            }
        }
    }
    // The static values.
    if (const TupleType *statics = before.staticDataType()) {
        const auto sa = before.staticSlots(), sb = after.staticSlots();
        if (sa.size() != sb.size()) {
            return false;
        }
        for (size_t i = 1; i < sa.size() && i < statics->size(); ++i) {
            if (!sameStaticValue(sa[i], sb[i], statics->typeAt(i))) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

bool sameContent(const GCGraph &before, const GCGraph &after) {
    return sameGraphContentImpl(before, after);
}

#ifndef NDEBUG
// ---------------------------------------------------------------------------------------------
// The Debug-only safepoint draft-root check.
//
// The red line: while a session holds a draft open, every safepoint the session
// reaches must keep the draft's static values relocatable, or a collection at that safepoint
// leaves the raw slots in the draft pointing at where the objects were. The root registration
// itself stays where it is: the session's RootScope registers an external tracer, and a
// DraftWritings's EngineRootScope covers the one draft it is made for. This section keeps only
// the record the check needs: which sessions are alive, which drafts each has open, and which of
// the existing scopes cover them. It registers no root of its own, so a path cannot satisfy the
// check by registering somewhere else than the collector.
//
// The check runs at the start of every safepoint (gen.h, gen.cpp), not only at a collecting one,
// so a path that forgets a scope is reported at the first safepoint it reaches rather than at the
// first collection: in a Debug build a test fails even when nothing would have moved yet.

namespace {

std::mutex &draftRootsMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<DraftRootsDebug *> &draftRootsRegistry() {
    static std::vector<DraftRootsDebug *> registry;
    return registry;
}

/// Sessions with at least one open draft; the check returns without the lock while it is zero.
std::atomic<size_t> &draftRootSessionsWithDrafts() {
    static std::atomic<size_t> count{0};
    return count;
}

size_t nextDraftRootSessionId() {
    static std::atomic<size_t> next{0};
    return next.fetch_add(1, std::memory_order_relaxed) + 1;
}

void noteDraftOpened(DraftRootsDebug &state, const GraphTransaction &transaction) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    if (state.drafts.empty()) {
        draftRootSessionsWithDrafts().fetch_add(1, std::memory_order_relaxed);
    }
    // The record names the draft, not the transaction: `GraphTransaction::borrow` lets two
    // transactions name one draft, and a root covers a draft.
    state.drafts.push_back(DraftRootsDebug::Entry{.draft = &transaction.graph(), .roots = 0});
}

void noteDraftClosed(DraftRootsDebug &state, const GraphTransaction &transaction) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    if (state.drafts.empty()) {
        return;
    }
    std::erase_if(state.drafts, [&](const DraftRootsDebug::Entry &entry) {
        return entry.draft == &transaction.graph();
    });
    if (state.drafts.empty()) {
        draftRootSessionsWithDrafts().fetch_sub(1, std::memory_order_relaxed);
    }
}

void noteDraftsCleared(DraftRootsDebug &state) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    if (state.drafts.empty()) {
        return;
    }
    state.drafts.clear();
    draftRootSessionsWithDrafts().fetch_sub(1, std::memory_order_relaxed);
}

void noteRootScopeOpened(DraftRootsDebug &state) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    ++state.sessionRoots;
}

void noteRootScopeClosed(DraftRootsDebug &state) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    ASSERT(state.sessionRoots > 0, "A session RootScope was closed more often than it was opened.");
    --state.sessionRoots;
}

/// The first draft of `state` no scope covers, and what it would lose, or an empty string when
/// every draft is covered. Called with the registry lock held; it reads the draft it names.
std::string describeUncoveredDraft(const DraftRootsDebug &state, std::string_view reason) {
    const DraftRootsDebug::Entry *uncovered = nullptr;
    for (const DraftRootsDebug::Entry &entry : state.drafts) {
        if (entry.roots == 0) {
            uncovered = &entry;
            break;
        }
    }
    if (uncovered == nullptr) {
        return {};
    }
    const auto &draft           = *uncovered->draft;
    const GCGraph *source       = draft.baseGraph();
    const std::string graphName = source != nullptr ? source->name() : std::string{"<built>"};
    const auto slots            = draft.staticSlots();
    const auto types            = draft.staticSlotTypes();
    const size_t slotCount      = std::min(slots.size(), types.size());
    // Slot 0 is the static tuple itself (see traceStaticSlots); the values start at 1.
    std::string holds;
    for (size_t i = 1; i < slotCount; ++i) {
        if (!shouldTraverseStaticSlotType(types[i]) || slots[i] == NullSlot) {
            continue;
        }
        holds =
            std::format("its static slot {} holds a value of type '{}'", i, types[i]->toString());
        break;
    }
    if (holds.empty()) {
        holds = "it holds no GC-traced static value yet";
    }
    return std::format(
        "GC draft-root invariant violated at safepoint '{}': {} has {} open draft(s) and no "
        "RootScope covers the session; draft '{}' (graph {}), at draft address {}, is not rooted: "
        "{}. A collection at a safepoint would leave that raw slot pointing at where the object "
        "was. Open RuntimeGraphDraftSession::RootScope before the first draft is decoded and keep "
        "it until the commit reads the drafts again (modules/rewrite/module.cpp); a DraftWritings "
        "EngineRootScope covers only the draft it is made for.",
        reason.empty() ? std::string_view{"safepoint"} : reason,
        state.label,
        state.drafts.size(),
        graphName,
        toValue(draft.id()),
        static_cast<const void *>(&draft),
        holds);
}

void checkDraftRootsAtSafepoint(std::string_view reason) {
    if (draftRootSessionsWithDrafts().load(std::memory_order_relaxed) == 0) {
        return;
    }
    std::string message;
    {
        std::lock_guard<std::mutex> lock(draftRootsMutex());
        for (const DraftRootsDebug *state : draftRootsRegistry()) {
            if (state->drafts.empty() || state->sessionRoots > 0) {
                continue;
            }
            message = describeUncoveredDraft(*state, reason);
            if (!message.empty()) {
                break;
            }
        }
    }
    if (!message.empty()) {
        // An assertion, not an exception: the rewrite kernels catch std::exception and turn it
        // into an error value, and a red-line violation must not become an ordinary rule error.
        ASSERT(false, message);
    }
}

} // namespace

DraftRootsDebug::DraftRootsDebug(std::string label) : label(std::move(label)) {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    draftRootsRegistry().push_back(this);
}

DraftRootsDebug::~DraftRootsDebug() {
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    std::erase_if(draftRootsRegistry(), [this](const DraftRootsDebug *entry) {
        return entry == this;
    });
    if (!drafts.empty()) {
        draftRootSessionsWithDrafts().fetch_sub(1, std::memory_order_relaxed);
    }
}

void debugDraftRootOpened(const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    for (DraftRootsDebug *state : draftRootsRegistry()) {
        for (DraftRootsDebug::Entry &entry : state->drafts) {
            if (entry.draft == &draft) {
                ++entry.roots;
                return;
            }
        }
    }
}

void debugDraftRootClosed(const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::lock_guard<std::mutex> lock(draftRootsMutex());
    for (DraftRootsDebug *state : draftRootsRegistry()) {
        for (DraftRootsDebug::Entry &entry : state->drafts) {
            if (entry.draft == &draft) {
                if (entry.roots > 0) {
                    --entry.roots;
                }
                return;
            }
        }
    }
}
#endif

size_t RuntimeSpecializationKeyHasher::operator()(const RuntimeSpecializationKey &key) const {
    size_t seed = 0;
    hashCombine(seed, key.baseGraph);
    for (const RuntimeSpecializationBindingKey &binding : key.bindings) {
        hashCombine(seed, static_cast<uint8_t>(binding.kind));
        hashCombine(seed, binding.index);
        hashCombine(seed, binding.value);
        // The type enters as its canonical id, the same relation the key compares by
        // (specializations.h): hashing the object would put two equal keys in two buckets.
        hashCombine(seed, camel::core::type::TypeTable::instance().canonicalId(binding.type));
        hashCombine(seed, binding.runtimeFlags);
    }
    return seed;
}

RuntimeGraphDraftSession::RuntimeGraphDraftSession(
    const camel::core::context::context_ptr_t &context, const Program *program,
    std::source_location location)
    : RuntimeGraphDraftSession(context, program, program ? program->root() : nullptr, location) {}

RuntimeGraphDraftSession::RuntimeGraphDraftSession(
    const camel::core::context::context_ptr_t &context, const Program *program,
    GCGraph *runtimeRoot, [[maybe_unused]] std::source_location location)
    : context_(context), program_(*context, program), runtimeRoot_(runtimeRoot) {
    ASSERT(context_ != nullptr, "Runtime graph draft session requires a valid context.");
    ASSERT(program_ != nullptr, "Runtime graph draft session requires a program.");
    ASSERT(runtimeRoot_ != nullptr, "Runtime graph draft session requires a runtime root graph.");
    work_  = ProgramHold(*context_, context_->reserveProgram());
    *work_ = *program_;
    camel::runtime::ProgramEnvTables(*work_).adoptEnvironmentTables(*program_);
#ifndef NDEBUG
    // The safepoint check finds this session through DraftRootsDebug and reports the call site
    // when a draft is left unrooted. The session is a cell of its own so that a move of the
    // session (macro.cpp) keeps the drafts and this record together.
    debugRoots_ = std::make_unique<DraftRootsDebug>(std::format(
        "session #{} opened at {}:{} over program root '{}'",
        nextDraftRootSessionId(),
        location.file_name(),
        location.line(),
        runtimeRoot_->name()));
    // Installed once, on the first session: a safepoint before there is a session has no draft
    // to check. A Release build has neither the observer nor the call (debug_hook.h).
    static const bool draftRootCheckInstalled = [] {
        mm::setSafepointObserver(&checkDraftRootsAtSafepoint);
        return true;
    }();
    (void)draftRootCheckInstalled;
#endif
}

RuntimeGraphDraftSession::RuntimeGraphDraftSession(
    const camel::core::context::context_ptr_t &context, const Function &function,
    std::source_location location)
    : RuntimeGraphDraftSession(context, function, function.graph(), location) {}

RuntimeGraphDraftSession::RuntimeGraphDraftSession(
    const camel::core::context::context_ptr_t &context, const Function &function,
    GCGraph *runtimeRoot, [[maybe_unused]] std::source_location location)
    : context_(context), runtimeRoot_(runtimeRoot) {
    ASSERT(context_ != nullptr, "Runtime graph draft session requires a valid context.");
    ASSERT(runtimeRoot_ != nullptr, "Runtime graph draft session requires a runtime root graph.");
    program_ = ProgramHold(*context_, context_->reserveProgram());
    camel::runtime::ProgramGraphHold(*program_).holdClosureOf(function);
    program_->setContext(context_->handle());
    work_  = ProgramHold(*context_, context_->reserveProgram());
    *work_ = *program_;
    camel::runtime::ProgramEnvTables(*work_).adoptEnvironmentTables(*program_);
#ifndef NDEBUG
    debugRoots_                               = std::make_unique<DraftRootsDebug>(std::format(
        "session #{} opened at {}:{} over program root '{}'",
        nextDraftRootSessionId(),
        location.file_name(),
        location.line(),
        runtimeRoot_->name()));
    static const bool draftRootCheckInstalled = [] {
        mm::setSafepointObserver(&checkDraftRootsAtSafepoint);
        return true;
    }();
    (void)draftRootCheckInstalled;
#endif
}

// Missing-only, and that is the rule for a splice rather than an accident of the call: a graph this
// session's program already holds keeps the version it holds, so the body a splice copies in reads
// the caller's version of every graph both programs have. This is the only place that rule is
// written. The routes that copy a body into a program of its own -- `first_with_as_param` and a
// graph built from a `#recompute` declaration -- follow the source graph's program instead, because
// the value they hand back names it, and the two rules agree while the copy's program is a
// satellite of the source's, which is every case reachable today. Two live programs holding one
// GraphId at two versions would tell them apart; when autodiff's retarget makes that shape
// reachable, the reading that separates the two rules belongs here, beside this line.
void RuntimeGraphDraftSession::adoptFunction(const Function &function) const {
    adoptClosure(function.graph(), function.envTable());
}

void RuntimeGraphDraftSession::adoptClosure(GCGraph *graph, const EnvTable *table) const {
    // The whole program a function value names is the closure its graph and its environment table
    // reach; the pair is the base the adoption takes in from, and the program is asked for that
    // closure through the graph and table a value carries. A graph another program's pass made
    // carries that record on itself (`GCGraph::madeByPass`), so the graph the pass's own edit made
    // is handed on as made and an inherited graph is not; the work table binds it either way.
    const Program *program = graph != nullptr
                                 ? camel::core::context::ContextRuntimeFacts(*context())
                                       .programOfRuntimeGraphForFacts(*graph, table)
                                 : nullptr;
    if (program == nullptr) {
        return;
    }
    // The work table takes every graph the value reaches; a graph it takes in reads its names in
    // the table that owns it as an entry, else in the work program's root table (the value's table
    // for a group over a value) -- `enclosingTable` derives that from the tables, so no per-graph
    // table record is moved.
    for (const auto &[reached, home] : reachableGraphTables(*program, graph, table)) {
        (void)home;
        if (reached == nullptr) {
            continue;
        }
        camel::runtime::ProgramGraphHold(*work_).bindTakenIfMissing(reached);
    }
}

void RuntimeGraphDraftSession::adoptGraph(GCGraph *graph, const GCGraph *base) const {
    if (graph == nullptr) {
        return;
    }
    // A graph the session encoded itself (a specialization) is a version of the program that no
    // program binds yet: the drafts reach it through the work table, which the collector does not
    // trace. Telling the manager about it lets the collector free it once the pass is over when
    // the commit did not bind it (a commit that replaced it with a copy of its own).
    context_->noteUnboundRuntimeGraph(graph);
    // Taken in, not inherited: the session made it for this program after the commit that
    // made the base, so a program that adopts this one's work table has to receive it too --
    // a group that inlines through such a session calls these graphs.
    camel::runtime::ProgramGraphHold(*work_).bindTakenIfMissing(graph);
    // A specialization or lifted graph reads its names in the table of the graph it was made from;
    // a graph made with no base reads them in the table of the graph the session is rooted at.
    // Both are derived from the work program's tables (`enclosingTable`): a graph a transform made
    // reads the names of the graph it was made for, which shares the root table of the program
    // that made it, and the work program's root table is that program's root table.
    (void)base;
    // The session encoded this graph itself, so it is a graph the pass that runs this session
    // made: the record is set on the graph value, and the commit's encoded copy carries it. A graph
    // taken from another program is not a graph this line marks -- `adoptFunction` / `adoptClosure`
    // take it in, and the record it has is the one the program that made it set.
    graph->recordMadeByPass();
}

void RuntimeGraphDraftSession::noteMadeGraph(GCGraph *graph) {
    if (graph == nullptr || runtimeRoot_ == nullptr) {
        return;
    }
    // The graph is the session's from here on: a draft must be able to read it (a draft that calls
    // the function value `outline` made reads the made graph), and the collector must not free it
    // while the session is open, which is what `adoptGraph` answers.
    adoptGraph(graph);
    const auto known = std::ranges::find(madeGraphs_, graph) != madeGraphs_.end();
    if (known) {
        return;
    }
    madeGraphs_.push_back(graph);
    // A closure collected before this graph was made is the closure of an earlier session; the
    // count in the cache's key says that too, and this closes the window inside one commit, which
    // is where a graph is made and the closure is asked for again.
    closureCache_.valid = false;
}

bool RuntimeGraphDraftSession::hasDraft(const GCGraph *graph) const {
    return graph != nullptr && drafts_.contains(const_cast<GCGraph *>(graph));
}

bool RuntimeGraphDraftSession::hasEdits() const {
    if (!madeGraphs_.empty()) {
        return true;
    }
    for (const auto &entry : drafts_) {
        if (entry.second->transaction->graph().editCount() > 0) {
            return true;
        }
    }
    return false;
}


GraphTransaction *RuntimeGraphDraftSession::tryDraft(const GCGraph *graph) {
    if (!graph) {
        return nullptr;
    }
    if (auto it = drafts_.find(const_cast<GCGraph *>(graph)); it != drafts_.end()) {
        return it->second->transaction.get();
    }
    return nullptr;
}

const GraphTransaction *RuntimeGraphDraftSession::tryDraft(const GCGraph *graph) const {
    if (!graph) {
        return nullptr;
    }
    if (auto it = drafts_.find(const_cast<GCGraph *>(graph)); it != drafts_.end()) {
        return it->second->transaction.get();
    }
    return nullptr;
}

GraphTransaction &RuntimeGraphDraftSession::ensureDraft(GCGraph *graph) {
    ASSERT(graph != nullptr, "Runtime graph draft decode requires a non-null graph.");
    auto [it, inserted] = drafts_.try_emplace(graph);
    if (inserted) {
        auto entry      = std::make_unique<DraftEntry>();
        entry->identity = makeRuntimeDraftIdentity(graph);
        CAMEL_LOG_INFO_S(
            "DraftSession",
            "Decoding runtime graph '{}' into editable draft.",
            graph->name());
        entry->transaction = GraphTransaction::decode(*work_, graph);
        entry->transaction->edit().setRefsEpoch(refsEpoch_.get());
        // The program's root is the module root: the graph whose nested graphs are the functions
        // the module declares. Every other draft of this session is over a graph the root names,
        // and a graph another graph holds keeps only what still names its nested graphs.
        entry->transaction->edit().setModuleRoot(work().root() == graph);
        CAMEL_LOG_INFO_S(
            "DraftSession",
            "Decoded runtime graph '{}' into editable draft.",
            graph->name());
        it->second         = std::move(entry);
        const size_t index = toValue(graph->id());
        if (index >= draftedGraphs_.size()) {
            draftedGraphs_.resize(index + 1, nullptr);
        }
        // One id has one draft: the closure walk names a draft by its id alone, so a second draft
        // of that id would make which graph the walk encodes an accident of the map's order. The
        // first draft keeps the id in a build without the assertion, so the reading is the same.
        ASSERT(
            draftedGraphs_[index] == nullptr,
            "A graph id has one editable draft; a second draft of the id was opened.");
        if (draftedGraphs_[index] == nullptr) {
            draftedGraphs_[index] = graph;
        }
#ifndef NDEBUG
        noteDraftOpened(*debugRoots_, *it->second->transaction);
#endif
    }
    return *it->second->transaction;
}

GraphTransaction &RuntimeGraphDraftSession::edit(GCGraph *graph) {
    edited_.insert(graph);
    return ensureDraft(graph);
}

GraphTransaction &RuntimeGraphDraftSession::rootDraft() { return edit(runtimeRoot_); }

RuntimeGraphDraftSession::RootScope::RootScope(RuntimeGraphDraftSession &session)
    : session_(session) {
    mm::autoSpace().registerExternalRootTracer(
        this,
        "runtime.draftRoots",
        [this](const camel::core::rtdata::Object::RefRelocator &relocate) {
            session_.traceStaticSlots(relocate, nullptr, "Draft");
        });
#ifndef NDEBUG
    ASSERT(
        session_.debugRoots_ != nullptr,
        "A session RootScope requires the session's Debug record.");
    noteRootScopeOpened(*session_.debugRoots_);
#endif
}

RuntimeGraphDraftSession::RootScope::~RootScope() {
#ifndef NDEBUG
    noteRootScopeClosed(*session_.debugRoots_);
#endif
    mm::autoSpace().unregisterExternalRootTracer(this);
}

void RuntimeGraphDraftSession::traceStaticSlots(
    const camel::core::rtdata::Object::RefRelocator &relocate, const Type *ownerType,
    std::string_view ownerKind) {
    // The objects the collector moved, old slot to new: a specialization is cached under the
    // value it binds, and for an object that is the slot (its address), which must follow the
    // object. Without it a key names whatever is at the old address next.
    std::vector<std::pair<slot_t, slot_t>> moves;
    for (auto &[graph, entry] : drafts_) {
        auto &draft            = entry->transaction->edit();
        const auto slots       = draft.staticSlots();
        const auto types       = draft.staticSlotTypes();
        const size_t slotCount = std::min(slots.size(), types.size());
        // Slot 0 is the static tuple itself (appendStaticSlot reserves it as Void); the values
        // start at 1.
        for (size_t i = 1; i < slotCount; ++i) {
            Type *type = types[i];
            if (!shouldTraverseStaticSlotType(type) || slots[i] == NullSlot) {
                continue;
            }
            Object *value = fromSlot<Object *>(slots[i]);
            if (value == nullptr) {
                continue;
            }
            Object *moved = relocate(
                value,
                type,
                camel::core::rtdata::RefTraceInfo{
                    .owner     = nullptr,
                    .ownerType = ownerType,
                    .slotType  = type,
                    .ownerKind = ownerKind,
                    .slotName  = "draft",
                    .slotIndex = i,
                });
            if (moved != value) {
                moves.emplace_back(slots[i], toSlot<Object *>(moved));
            }
            draft.relocateStaticSlot(i, toSlot<Object *>(moved));
        }
    }
    if (moves.empty() || specializationCache_.empty()) {
        return;
    }
    std::unordered_map<RuntimeSpecializationKey, GCGraph *, RuntimeSpecializationKeyHasher> kept;
    kept.reserve(specializationCache_.size());
    for (auto &[key, graph] : specializationCache_) {
        RuntimeSpecializationKey retargeted = key;
        for (RuntimeSpecializationBindingKey &binding : retargeted.bindings) {
            if (binding.value == NullSlot || binding.type == nullptr ||
                !binding.type->isGCTraced()) {
                continue;
            }
            for (const auto &[from, to] : moves) {
                if (binding.value == from) {
                    binding.value = to;
                    break;
                }
            }
        }
        kept.insert_or_assign(std::move(retargeted), graph);
    }
    specializationCache_ = std::move(kept);
}

bool RuntimeGraphDraftSession::specializationLivesInProgram(
    const RuntimeSpecializationKey &key) const {
    if (key.baseGraph == nullptr) {
        return false;
    }
    for (const RuntimeSpecializationBindingKey &binding : key.bindings) {
        // A type-only binding names a type (permanent, never moved); a value binding is a value
        // in the language's sense only when the type does not hold a GC-managed object.
        if (binding.value == NullSlot) {
            continue;
        }
        if (binding.type == nullptr || binding.type->isGCTraced()) {
            return false;
        }
    }
    return true;
}

ProgramSpecializationKey
RuntimeGraphDraftSession::programKeyOf(const RuntimeSpecializationKey &key) const {
    return ProgramSpecializationKey{
        .baseGraph    = key.baseGraph->id(),
        .baseRevision = key.baseGraph->revision(),
        .bindings     = key.bindings,
    };
}

GCGraph *RuntimeGraphDraftSession::findSpecialization(const RuntimeSpecializationKey &key) const {
    if (auto it = specializationCache_.find(key); it != specializationCache_.end()) {
        return it->second;
    }
    // What a session over the program the session before it produced already made (the export and
    // std::opt simplify in rounds): the program keeps the specializations of its graphs.
    if (!specializationLivesInProgram(key)) {
        return nullptr;
    }
    const ProgramSpecializationKey programKey = programKeyOf(key);
    GraphId specializedId                     = kInvalidGraphId;
    if (!work_->specializations().find(programKey, specializedId)) {
        return nullptr;
    }
    auto *specialized = work_->graph(specializedId);
    if (specialized == nullptr) {
        return nullptr; // the program no longer holds that graph: make the specialization again
    }
    if (!work_->holds(*key.baseGraph) || key.baseGraph->revision() != programKey.baseRevision) {
        return nullptr; // the callee has another version now; the entry was made for that one
    }
    // The commit binds the graphs the edited graph reaches, so a specialization whose callees the
    // program does not hold could not be used (and would make the commit fail its validation).
    for (const GCGraph *ref : specialized->refs()) {
        if (ref == nullptr || !work_->holds(*ref)) {
            return nullptr;
        }
    }

    return specialized;
}

void RuntimeGraphDraftSession::rememberSpecialization(
    RuntimeSpecializationKey key, GCGraph *graph) {
    ASSERT(graph != nullptr, "Runtime specialization cache cannot store a null graph.");
    if (specializationLivesInProgram(key)) {
        work_->specializations().remember(programKeyOf(key), graph->id());
    }
    specializationCache_.insert_or_assign(std::move(key), graph);
}

const ProgramSpecializationKey *
RuntimeGraphDraftSession::specializationOriginOf(GraphId graph) const {
    return work_->specializations().keyFor(graph);
}

uint64_t RuntimeGraphDraftSession::nextSpecializationNonce() {
    return work_->specializations().nextSpecializationNonce();
}

uint64_t RuntimeGraphDraftSession::nextLiftNonce() {
    return work_->specializations().nextLiftNonce();
}

size_t RuntimeGraphDraftSession::typeSpecializationCount(GraphId root) {
    if (!typeSpecializationCountsReady_) {
        // Earlier sessions (and earlier passes) leave their specializations in the program; the
        // bound is on what the program holds, so it is read from the program, not remembered.
        //
        // What the program holds is not the closure a commit walks: a closure is the graphs a
        // rewrite reaches from the session's root and the ones the program carries beside it, and
        // a type specialization the program keeps is held by being one (`Program::holders`: the
        // graph of each type specialization) whether or not a call of this session reaches it.
        // So the count is read from the program's kept graphs and from the graphs this session
        // made, and from here on each one this session makes is added (`noteTypeSpecialization`).
        typeSpecializationCountsReady_ = true;
        std::unordered_set<const GCGraph *> counted;
        for (const GCGraph *graph : camel::runtime::ProgramGraphHold(*program_).keptGraphs()) {
            if (counted.insert(graph).second && isValid(graph->typeSpecializationRoot())) {
                ++typeSpecializationCounts_[graph->typeSpecializationRoot()];
            }
        }
        for (const GCGraph *graph : madeGraphs_) {
            if (counted.insert(graph).second && isValid(graph->typeSpecializationRoot())) {
                ++typeSpecializationCounts_[graph->typeSpecializationRoot()];
            }
        }
    }
    const auto it = typeSpecializationCounts_.find(root);
    return it == typeSpecializationCounts_.end() ? 0 : it->second;
}

void RuntimeGraphDraftSession::noteTypeSpecialization(GraphId root) {
    (void)typeSpecializationCount(root);
    ++typeSpecializationCounts_[root];
}

std::vector<GCGraph *>
RuntimeGraphDraftSession::collectCommitClosure(bool withDrafts, size_t *rewrittenOut) const {
    std::vector<GCGraph *> closure;
    if (!runtimeRoot_) {
        return closure;
    }
    // The closure depends on what the drafts refer to and on the table the ids are read in, on the
    // graphs the transaction made: while none of those changed it is the one collected last.
    if (closureCache_.valid && closureCache_.epoch == *refsEpoch_ &&
        closureCache_.table == work_->version() && closureCache_.drafts == drafts_.size() &&
        closureCache_.made == madeGraphs_.size() && closureCache_.withDrafts == withDrafts &&
        closureCache_.root == runtimeRoot_) {
        if (rewrittenOut != nullptr) {
            *rewrittenOut = closureCache_.rewritten;
        }
        return closureCache_.graphs;
    }

    // Breadth first: the closure is the graphs in the order they are first reached. The queue is
    // of ids (a table holds one version of each), marked by id, and keeps beside each the graph
    // it resolved to so that the walk does not resolve it again.
    std::vector<uint8_t> visited(work_->tableSize(), 0);
    std::vector<GraphId> queue;
    std::vector<GCGraph *> queueGraphs;
    const auto reach = [&](GraphId id, GCGraph *graph) {
        const size_t index = toValue(id);
        if (index >= visited.size()) {
            visited.resize(index + 1, 0);
        }
        if (!visited[index]) {
            visited[index] = 1;
            queue.push_back(id);
            queueGraphs.push_back(graph);
        }
    };
    GCGraph *root = work_->graph(runtimeRoot_->id());
    reach(runtimeRoot_->id(), root);
    // What this transaction made is delivered too, and no draft has to name it (design 2.5: the
    // draft is `f`, the graphs `f` reaches, and the graphs this edit made). They are seeded before
    // the walk so that what they call is reached like anything else -- a made graph stands in the
    // program it is delivered into, and its callees have to be there beside it.
    for (auto *made : madeGraphs_) {
        reach(made->id(), work_->graph(made->id()));
    }
    // Breadth first over what the rewrite reaches: the runtime root and the graphs this session
    // made. A pass is handed the closure up to the carry below; a commit's delivery goes on from
    // the graphs the program keeps, after the rewritten prefix (see the end of this walk).
    size_t head          = 0;
    const auto walkQueue = [&]() {
        for (; head < queue.size(); ++head) {
            const GraphId id = queue[head];
            GCGraph *graph   = queueGraphs[head];
            if (graph == nullptr) {
                graph = work_->graph(id);
                if (graph == nullptr) {
                    graph = runtimeRoot_; // the root before the table knows it
                }
            }
            queueGraphs[head]  = graph;
            const size_t index = toValue(id);
            if (index < draftedGraphs_.size() && draftedGraphs_[index] != nullptr) {
                // The walk's entry for the id can be the version the table holds while the draft is
                // over another graph of that id (a module graph the pass made has the id of the
                // program's): what this commit encodes is the draft, and the id names the one graph
                // whose draft this session holds.
                graph             = draftedGraphs_[index];
                queueGraphs[head] = graph;
                const auto &refs = draftRefs(graph);
                for (const auto &[next, resolved] : refs) {
                    reach(next, resolved != nullptr ? resolved : work_->graph(next));
                }
                // A direct call by name has no graph id in the reference table: the environment
                // table is what turns its name into a graph, so the closure has to ask it too, or a
                // callee the rewrite reads would be left outside the graphs this commit delivers.
                const GraphDraft &draft = drafts_.at(graph)->transaction->graph();
                // The graph is the same for every node of this loop: ask the work program for its
                // table once.
                const EnvTable *table = work_->enclosingTable(*graph);
                for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
                    const DraftNodeHeader *header = draft.header(ref);
                    if (header == nullptr ||
                        (header->kind != GCNodeKind::Func && header->kind != GCNodeKind::Bind) ||
                        draft.calleeNameOf(ref) == camel::core::kEmptySym) {
                        continue;
                    }
                    if (GCGraph *target = draft.calleeGraphOf(ref)) {
                        reach(target->id(), work_->graph(target->id()));
                    }
                }
                // A graph is delivered with what its encoded version reads through the tables: the
                // names its nodes call by and the keys its reference table holds a function value
                // or a recorded dependency by, as the encode writes them
                // (`GraphDraft::forEachNamedReference`, live slots as `namedReferenceEntries`).
                // The nodes alone are not that list: a by-name function value is no node's callee,
                // and a recorded dependency (a rule maker's side) is no node's callee either. The
                // table of the program the graph runs in answers each name
                // (`Program::calleeOfName`), the same answer the encoding's reference read gives,
                // and every drafted graph walks them -- rewritten or carried alike, for the engine
                // closure and the commit's -- or a graph the delivery names would stand outside
                // the closure the commit encodes. A by-value reference is `draftRefs`'s part of
                // the same list.
                {
                    const std::vector<bool> live = liveStaticSlots(draft);
                    draft.forEachNamedReference(
                        [&](camel::core::SymId name) {
                            if (GCGraph *target = work_->calleeOfName(table, name)) {
                                reach(target->id(), work_->graph(target->id()));
                            }
                        },
                        &live);
                }
                continue;
            }
            // The graphs this one names, through the one listing of graph edges: the reference
            // table's by-value entries and the keys of its by-name entries (a function value, a
            // call, a bind target, a recorded dependency), each key resolved in the table of the
            // program the graph runs in and read as the by-value entry it replaced is read. A
            // by-name entry holds no graph id in the reference table itself, so walking that
            // table's ids alone would leave the graph a name resolves to outside this closure.
            for (const GraphEdge &edge :
                 graphEdges(work_, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
                if (GCGraph *found =
                        edge.target != nullptr ? work_->graph(edge.target->id()) : nullptr) {
                    reach(found->id(), found);
                }
            }
            // The same for a frozen caller: its by-name direct callee is in the work table, and the
            // target can change between commits without the caller's graph being re-encoded.
            if (graph->hasNodePayload()) {
                const EnvTable *table = work_->enclosingTable(*graph);
                for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                    if (graph->calleeNameOf(it.ref()) == camel::core::kEmptySym) {
                        continue;
                    }
                    if (GCGraph *target = work_->calleeOf(table, *graph, it.ref())) {
                        reach(target->id(), work_->graph(target->id()));
                    }
                }
            }
        }
    };
    walkQueue();
    // What the rewrite itself reaches is what this commit rewrote: the graphs before the carry.
    // `collectClosureAndCarried` asks its retraction question about these and not about the
    // carried ones -- a graph that came out of the program's table is not one this commit takes.
    const size_t rewrittenCount = queue.size();
    if (withDrafts) {
        // A commit delivers what the program's holders carry beside the walk: a declaration the
        // walk no longer reaches (a rewrite inlined the last call to it) is still the program's,
        // with the version the program holds, and the commit delivers it. So the commit's walk
        // goes on from what the program keeps (`ProgramGraphHold::keptGraphs`, the same list the
        // carry below holds): the callees those graphs name -- a specialization a carried graph
        // calls, a nested declaration it holds -- are delivered beside them and get a new version
        // when the callee did. They are the carry's, not the rewrite's, so they stand after the
        // rewritten prefix: a graph the program holds is not retracted by a commit that did not
        // rewrite it. A graph the root does not reach and nothing kept names is not made
        // reachable by this: the roots are the kept graphs, not every graph the table holds.
        for (GCGraph *kept : camel::runtime::ProgramGraphHold(*program_).keptGraphs()) {
            GCGraph *held = work_->graph(kept->id());
            reach(kept->id(), held != nullptr ? held : kept);
        }
        walkQueue();
    }
    closure.reserve(queue.size());
    for (size_t i = 0; i < queue.size(); ++i) {
        closure.push_back(queueGraphs[i] != nullptr ? queueGraphs[i] : runtimeRoot_);
    }

    closureCache_ = ClosureCache{
        .valid      = true,
        .epoch      = *refsEpoch_,
        .table      = work_->version(),
        .drafts     = drafts_.size(),
        .made       = madeGraphs_.size(),
        .withDrafts = withDrafts,
        .rewritten  = rewrittenCount,
        .root       = runtimeRoot_,
        .graphs     = closure,
    };
    if (rewrittenOut != nullptr) {
        *rewrittenOut = rewrittenCount;
    }
    return closure;
}

const std::vector<std::pair<GraphId, GCGraph *>> &
RuntimeGraphDraftSession::draftRefs(GCGraph *graph) const {
    const auto &draft = drafts_.at(graph)->transaction->graph();
    DraftRefs &refs   = draftRefs_[graph];
    if (!refs.valid || refs.revision != draft.revision() || refs.table != work_->version()) {
        refs.graphs.clear();
        visitDraftGraphs(
            context_,
            *drafts_.at(graph)->transaction,
            [&](GraphId ref, const Function *home) {
                GCGraph *found = work_->graph(ref);
                if (found == nullptr && home != nullptr) {
                    adoptFunction(*home);
                    found = work_->graph(ref);
                }
                refs.graphs.emplace_back(ref, found);
            },
            keepValueHeldFunctions_);
        refs.revision = draft.revision();
        refs.table    = work_->version();
        refs.valid    = true;
    }
    return refs.graphs;
}

std::vector<GCGraph *> RuntimeGraphDraftSession::collectReachableRuntimeGraphs() const {
    return collectCommitClosure(false);
}

size_t RuntimeGraphDraftSession::recordedEdits() const {
    size_t count = 0;
    for (const auto &entry : drafts_) {
        if (entry.second && entry.second->transaction) {
            count += entry.second->transaction->edit().editCount();
        }
    }
    return count;
}

std::vector<gc_node_ref_t> RuntimeGraphDraftSession::committedNodeRefs(GCGraph *graph) const {
    const auto found = drafts_.find(graph);
    if (found == drafts_.end() || found->second->transaction == nullptr) {
        return {};
    }
    return draftRuntimeNodeRefs(*found->second->transaction);
}

namespace {

/// Whether a commit reads back what it delivered against the draft it encoded
/// (`verifyDraftDelivery`, graph_build.h). On in a Debug build, off in a Release one until a test
/// asks for it: the check walks every edge of every graph a commit encodes, and a Release build is
/// measured. It is never an `ASSERT` -- what it reports is a value the caller can see, and a claim
/// that a graph holds what its draft holds has to hold in the build that ships too.
std::atomic<bool> draftDeliveryCheck =
#ifndef NDEBUG
    true;
#else
    false;
#endif

} // namespace

bool draftDeliveryCheckEnabled() { return draftDeliveryCheck.load(std::memory_order_relaxed); }

void setDraftDeliveryCheckEnabled(bool enabled) {
    draftDeliveryCheck.store(enabled, std::memory_order_relaxed);
}

void RuntimeGraphDraftSession::validateDraftPorts() const {
    for (const auto &[graph, entry] : drafts_) {
        if (entry == nullptr || entry->transaction == nullptr) {
            continue;
        }
        camel::runtime::validateDraftPortsForEncoding(entry->transaction->graph(), graph->name());
    }
}

const Program *RuntimeGraphDraftSession::commit(
    const camel::core::type::FunctionType *declaration, bool declarationStated,
    CommittedGraphs *out) {
    if (out != nullptr) {
        out->clear();
    }
    const Program *committed = runCommit(false, declaration, declarationStated);
    if (out != nullptr && committed != nullptr) {
        *out = committedGraphs_;
    }
    return committed;
}

const Program *RuntimeGraphDraftSession::prepared() { return runCommit(true); }

const Program *RuntimeGraphDraftSession::runCommit(
    bool staged, const camel::core::type::FunctionType *declaration, bool declarationStated) {
    if (!staged) {
        committedGraphs_.clear();
    }
    if (!runtimeRoot_) {
        return nullptr;
    }
    // A declaration the caller states writes the signature its value makes into the graph this
    // commit publishes (design `graph-editing` 1: the block head writes the type its value makes;
    // docs/design/graph-editing/edit.cn.md, the declaration of an edit). The signature the
    // declaration names -- its parameters, their types and the exit type -- is what the draft's
    // root graph takes from here on, so the encode publishes that function type and the commit's
    // port and returned-value checks judge the body against it. Its effect clause is not taken:
    // the published graph keeps the clause the function it was opened on declares, because the
    // commit's own effect question is asked of that function whatever the block states
    // (`resources.cpp`, `effectBeyondDeclaration`), and the declaration's clause is the promise
    // the block's value makes, asked as its own question (`asksDeclaration`). Writing the whole
    // declared type would turn the block's wider clause into the published graph's and let a body
    // reach past the function it edits; a declared graph stays within the opened function's
    // effects, and the two questions are still asked of two clauses. A caller that states no
    // declaration, or the type the graph already holds, writes nothing here.
    if (!staged && declarationStated && declaration != nullptr) {
        rootDraft().edit().setFuncType(
            declaration->withResources(rootDraft().edit().funcType()->resources()));
    }
    // The "commit" part of the phase table: how long a graph version takes to become a Program,
    // timed where every commit starts and not per call site. A profile build reports it as the
    // phase `commit`, which `--time-phases` writes beside the other phases; a Release build
    // carries no phase here, so the reader finds the key only in the build that can measure it
    // (`camel/core/build_mode.h`). Opening it after the guard keeps a commit that does nothing
    // out of the reading.
    std::optional<camel::utils::phase::Scope> commitPhase;
    if constexpr (camel::profile::kProfile) {
        commitPhase.emplace("commit");
    }
    // The state the validator judges the delivered graphs in follows the writings the graphs
    // carry, whatever the caller said: a function is in the Tabled state exactly when a value of
    // it has several writings (design `graph-editing`, writings 8), and an `equate` in an edit
    // block or in a rule action makes the function carry some without the caller being a pass
    // that knows about them. The session's default stays Executable for the callers that never
    // write an equivalence; a draft that holds one is delivered in the state the writings say.
    for (const auto &[graph, entry] : drafts_) {
        if (entry != nullptr && entry->transaction != nullptr &&
            entry->transaction->edit().carriesSeveralWritings()) {
            graphState_ = GraphState::Tabled;
            break;
        }
    }

    // A port written at a node the draft does not have cannot be encoded: the writer of the graph
    // version reads the node at that reference and there is none, which is a crash and not a
    // diagnostic. The check every pass ends with promises to refuse exactly this shape, and this is
    // what makes that promise keepable -- the graph has to exist in order to be judged.
    validateDraftPorts();

    auto *oldRuntimeRoot = runtimeRoot_;
    const Program *base  = program_;

    size_t rewrittenCount          = 0;
    std::vector<GCGraph *> closure = collectClosureAndCarried(rewrittenCount);

    closeDrafts(closure, staged);

    // The program after the commit holds every graph of the closure: the version it has now, or
    // the one this commit makes of it. A graph's by-value reference holds the target graph itself,
    // so a new version of a graph it names needs one of its own: the graph the program hands on
    // must name the version the program holds, or the back end cannot place the graph it names.
    // A graph gets a new version when it was edited, when the program did not hold it, and when
    // it refers (by value) to a graph that got a new version, directly or through the graphs it
    // reaches -- the version-holding walk below is over the closure's references, and a by-name
    // direct call is the one reference that resolves through the table of the program that runs it.
    CommitEncoding encoding;
    Program *committed = bindCommittedTable(closure, encoding);

    // What the program kept before this commit: `ProgramGraphHold::keptGraphs`, the one walk
    // (`Program::reachableFrom`) with the one root set -- the entry and the program's declarations,
    // `Program::holders` (a body an `#impl` names, a graph a static entry table names, the graph of
    // a specialization). A declaration is a root: the module declares the function, so its graph is
    // part of the program whether or not anything calls it, and a rewrite that walks the last
    // caller out of it has walked no reader out of the declaration itself. What the program keeps
    // after the commit is read the same way, once the table it delivers is the table it holds.
    //
    // `base` is the program this commit started from and the session holds it, so the walk reads a
    // program that is still there.
    const std::unordered_set<uint32_t> keptBeforeIds = keptGraphIds(base);

    encodeChangedGraphs(committed, base, closure, encoding);
    inheritDeliveredRevisions(encoding);

    if (!staged) {
        // The staged program is what `prepared` handed its caller; this run made its own, and
        // lets the staged one go only after the encode: the counts its pool holds of the values
        // `prepared` took from the drafts are what keeps those values alive for this encode,
        // which takes the new pools' counts before the staged pools give theirs back.
        staged_.reset();
    }

    if (staged) {
        // The encode and nothing after it: the program these drafts would deliver, before the
        // checks that judge it and before anything is delivered. A pass that has to state the type
        // its own edit needs -- `tiles`, whose bodies now hold a device submission and so reach the
        // ambient `tiles:driver` -- reads the body here, through the same `bodySignature` the
        // commit's check reads, and states the widened type on the draft before the commit that
        // judges it ( the pass declares the widened type at
        // the commit). A staged run delivers nothing and makes no revision: the program of this
        // session is still the one it was opened over, and only the encode's copies are new.
        camel::runtime::ProgramGraphHold(*committed).recordMadeCommit();
        staged_.reset();
        staged_ = ProgramHold(*context_, committed);
        return staged_.get();
    }

    // The promise a graph makes twice: its ports are the parameters its own signature declares
    // (`validateRuntimeGraphPortTypes`, src/kernel/runtime/graph_edges.cpp). Asked of every graph
    // this commit encoded, as the two checks above are, and not only of a graph it edited: a graph
    // that is wrong from the moment it is made is exactly what a check placed only on graphs
    // delivered again misses -- which is how the compiler's own specializations carried a shifted
    // port list unseen until a check was pointed at them.
    validateEncodedGraphs(committed, encoding);

    retainNamedGraphs(committed, closure, encoding);

    const std::unordered_set<uint32_t> keptAfterIds =
        bindDeclarations(committed, base, oldRuntimeRoot);

    // What the commit delivered, read back against the draft it encoded (`verifyDraftDelivery`,
    // src/kernel/runtime/graph_build.h): the graph the program is about to hold, edge by edge, both
    // ways. A commit is the last place that knows both sides, and a graph that does not hold an
    // edge its draft holds is an edit the caller wrote and will never see -- the shape this
    // replaces, where a comparison of encodings decided what was delivered and answered "the same
    // graph" for an edit whose only trace was an edge the comparison did not read. On in a Debug
    // build, and in a test that asks for it (`setDraftDeliveryCheckEnabled`), because it walks
    // every edge of every graph the commit encoded; a graph that is not one of those is not one
    // this commit changed.
    verifyDeliveredGraphs(committed, encoding);

    askCommitChecks(committed, base, closure, encoding, declaration, declarationStated);

    retractUnreachedGraphs(committed, closure, rewrittenCount, keptBeforeIds, keptAfterIds);
    pruneSpecializations(committed);
    // The graph objects this commit replaced and delivered. A fact anchored on an old version
    // belongs to that version; a reader carrying it to the committed one reads this pair, not the
    // graph id, because the old and new programs hold different graphs under one id.
    committedGraphs_.clear();
    if (committed != nullptr) {
        std::unordered_set<const GCGraph *> delivered;
        for (GCGraph *graph : committed->graphs()) {
            delivered.insert(graph);
        }
        for (const auto &[source, copy] : encoding.fresh) {
            if (delivered.contains(copy)) {
                committedGraphs_.emplace(source, copy);
            }
        }
    }
    camel::runtime::ProgramGraphHold(*committed).recordMadeCommit();
    resetAfterCommit(committed, encoding);
    // The commit's program is now the session's program and has its tables and root in place; no
    // writer follows. Publish it once, so a reader of a graph as a value answers this commit
    // instead of the program it replaced. A staged run returned above and is not published: it
    // delivers nothing.
    camel::core::context::ContextRuntimeFacts(*context_).publishRuntimeProgram(committed);
    return program_;
}

std::vector<GCGraph *> RuntimeGraphDraftSession::collectClosureAndCarried(size_t &rewritten) {
    size_t walkRewritten           = 0;
    std::vector<GCGraph *> closure = collectCommitClosure(true, &walkRewritten);
    ASSERT(!closure.empty(), "Runtime draft commit received an empty closure.");
    // What this commit rewrote: the graphs the rewrite made, before the carry below adds the ones
    // the program merely holds. The retraction at the end of the commit asks its question about
    // these and not about the carried ones -- a carried graph came out of the program, and what
    // such a graph refers to nested (the body of an `#impl` function, a callee behind that entry)
    // is read on demand rather than reached by the walk an ordinary pass takes, so asking a carried
    // graph's neighbours whether the new program still reaches them answers no for graphs that are
    // still read.
    rewritten = walkRewritten;
    {
        // A commit hands back a program of the graphs its closure named, and a program holds more
        // than the root reaches: the semantic body of an `#impl` function, the graph of a type
        // specialization, and the graphs a static entry table names are read on demand rather than
        // called from the root (design principles 8.8), so no walk from the root reaches them. A
        // program that loses them loses what a consumer that looks inside reads -- `jvp` and
        // `pullback` expand a body when they need it, and a pass that handed on a program without
        // the bodies made the next pass answer from the kernel instead. `Program::holders` is the
        // one list of the graphs that hold what the program holds (the root included), so the
        // commit carries what each of them reaches.
        std::unordered_set<uint32_t> carried;
        carried.reserve(closure.size());
        for (const auto *graph : closure) {
            carried.insert(toValue(graph->id()));
        }
        for (GCGraph *holder : program_->holders()) {
            for (GCGraph *graph : camel::runtime::ProgramGraphHold(*program_).heldGraphs(holder)) {
                if (carried.insert(toValue(graph->id())).second) {
                    closure.push_back(graph);
                }
            }
        }
    }
    return closure;
}

namespace {

/// Closes one draft for a commit: the walks a rewrite leaves work for -- the chain places a pure
/// value left in the middle of a chain, the GATEs that wait on nothing, the order edges whose ends
/// a rewrite left in different control regions (docs/design/graph-model/model.cn.md 5.2 and 5.3).
/// Both commit surfaces run it on each draft they deliver: the session commit
/// (`RuntimeGraphDraftSession::closeDrafts`, the old surface) and a group's encode
/// (`GraphDraftGroup::encode`, the new one), so a graph is closed the same way whichever built the
/// draft.
///
/// `close` is whether the commit delivers the draft's version at all: a session draft nothing was
/// written into, decoded from the version the program holds, delivers that version and has nothing
/// to close. `normalizeChainPlaces` is only for a draft with no writings (draft.h): it edits the
/// nodes, and a draft that still holds the equivalences of several writings refuses that. The other
/// two walk the edges and gates and run over any draft. Returns whether any of the three found
/// anything to close.
bool closeDraftAtCommit(GraphDraft &draft, bool close) {
    if (!close) {
        return false;
    }
    bool closed = false;
    if (draft.writings().empty() && draft.normalizeChainPlaces() > 0) {
        closed = true;
    }
    if (draft.dissolveUnorderedGates() > 0) {
        closed = true;
    }
    // An order edge whose two ends a rewrite left in different control regions is written on the
    // node that owns the region the deeper end runs in (docs/design/graph-model/model.cn.md 5.2).
    // It is the last thing a commit does to the edges: dissolving gates above splices order edges
    // over the nodes it removes.
    if (draft.rehomeOrderEdges() > 0) {
        closed = true;
    }
    return closed;
}

} // namespace

void RuntimeGraphDraftSession::closeDrafts(const std::vector<GCGraph *> &closure, bool staged) {
    for (auto *graph : closure) {
        // Rewrites may leave gates that wait on nothing; they are plain forwarding.
        const bool drafted = drafts_.contains(graph);
        // A graph this session never asked to edit (`edited_` is what `edit` writes) and that the
        // program already holds carries nothing of this commit: the three walks below close what a
        // rewrite of *this* session left behind, and a graph an earlier commit delivered had that
        // done to it then. Decoding it here walked the whole program on every commit for graphs
        // this commit cannot change.
        if (!drafted && !edited_.contains(graph) && holdsGraphVersion(graph)) {
            continue;
        }
        (void)ensureDraft(graph);
        DraftEntry &entry = *drafts_.at(graph);
        auto &draft       = entry.transaction->edit();
        // What the session left in this draft, read before the commit closes it: `mutations` counts
        // the calls that may have changed a draft since it was decoded, and everything below is one
        // of them whatever it finds. This is the draft's own answer to "is the graph this draft was
        // decoded from still this draft", and it is the answer the commit acts on. The encoder's
        // answer is not asked: an encoding that dropped an edge made an edit look like no edit, and
        // a write somewhere else in the same transaction could flip that reading back (the graph
        // this commit made, then read against the draft, is what `verifyDraftDelivery` checks).
        // Measured against the count the last commit left, so a second commit over the same draft
        // is not read as a write of its own closing.
        const bool written = draft.mutations() > entry.deliveredMutations;
        // A draft nothing was written into, decoded from the version the program holds, is the
        // graph a commit delivered: that commit closed the draft before it encoded the version, so
        // there is nothing in it to close now and the walks would find nothing.
        const bool close = written || !holdsGraphVersion(graph);
        // The closing a commit gives a draft is one function, shared with the new commit surface
        // (`GraphDraftGroup::encode`): a rewrite's leftovers are closed the same way whichever
        // committed the graph.
        const bool closed = closeDraftAtCommit(draft, close);
        if (written || closed) {
            edited_.insert(graph);
        } else {
            // The draft wrote nothing and the commit found nothing to close in it: it is the graph
            // it was decoded from, so the graph keeps its version.
            edited_.erase(graph);
            if (!drafted) {
#ifndef NDEBUG
                // Before the draft is destroyed: the Debug record must never name a freed draft.
                noteDraftClosed(*debugRoots_, *drafts_.at(graph)->transaction);
#endif
                drafts_.erase(graph);
                {
                    const size_t index = toValue(graph->id());
                    if (index < draftedGraphs_.size() && draftedGraphs_[index] == graph) {
                        draftedGraphs_[index] = nullptr;
                    }
                }
                draftRefs_.erase(graph);
                continue;
            }
        }
        // The draft keeps the count this commit read, whatever it did to the draft: what comes next
        // is the session's writing, not this commit's closing. A staged run is not a commit: it
        // hands its caller a program it keeps out of the record and delivers nothing, so it must
        // not leave this count behind either. Left behind, the commit that follows reads the pass's
        // own writes as already delivered, finds nothing to encode, and delivers the version the
        // program held -- the old graph, without the edits (an explicit download the closure needs,
        // for one) that the staged program and its caller had measured.
        if (!staged) {
            entry.deliveredMutations = draft.mutations();
        }
    }
}

Program *RuntimeGraphDraftSession::bindCommittedTable(
    const std::vector<GCGraph *> &closure, CommitEncoding &encoding) {
    Program *committed = context_->reserveProgram();
    for (auto *graph : closure) {
        camel::runtime::ProgramGraphHold(*committed).bindIfMissing(graph);
    }
    // The program this commit produces carries the specializations the session made (and the ones
    // it found in the program it started from), so the next session over it finds them again.
    // The table a commit encodes against has to answer for every id its graphs name -- a FUNC
    // node's callee, a payload graph a rewrite reached: a graph delivered that names an id the
    // program does not hold cannot be run. So the session table is bound here, whole, and what the
    // delivery turns out to name is kept when the encoding is done (below): the program handed on
    // holds the ids its graphs name and no other.
    for (GCGraph *graph : work_->graphs()) {
        bool bound = false;
        camel::runtime::ProgramGraphHold(*committed).bindIfMissing(graph, &bound);
        if (bound) {
            encoding.tableBound.push_back(toValue(graph->id()));
        }
    }
    committed->specializations() = work_->specializations();
    return committed;
}

std::unordered_set<uint32_t> RuntimeGraphDraftSession::keptGraphIds(const Program *program) const {
    std::unordered_set<uint32_t> ids;
    for (const auto *graph : camel::runtime::ProgramGraphHold(*program).keptGraphs()) {
        ids.insert(toValue(graph->id()));
    }
    return ids;
}

bool RuntimeGraphDraftSession::holdsGraphVersion(const GCGraph *graph) const {
    return program_->holds(*graph);
}

void RuntimeGraphDraftSession::encodeChangedGraphs(
    Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
    CommitEncoding &encoding) {
    // The module root's nested graphs are the module's declarations: a graph nothing calls is kept
    // by the root naming it, so the encoding of the root must not filter them out
    // (`collectDraftSubGraphs`). The draft opened over the root is the one that answers this
    // (`GraphDraft::isModuleRoot`, set by `ensureDraft`); no caller passes it.
    std::unordered_set<const GCGraph *> builtCopies;
    std::unordered_set<const GCGraph *> copiesBeingEncoded;
    std::unordered_set<const GCGraph *> boundCopies;
    struct UnboundCopiesGuard {
        const std::unordered_map<GCGraph *, GCGraph *> *fresh = nullptr;
        const std::unordered_set<const GCGraph *> *built      = nullptr;
        const std::unordered_set<const GCGraph *> *encoding   = nullptr;
        const std::unordered_set<const GCGraph *> *bound      = nullptr;
        ~UnboundCopiesGuard() {
            if (fresh == nullptr || std::uncaught_exceptions() == 0) {
                return;
            }
            for (const auto &[source, copy] : *fresh) {
                (void)source;
                if (copy == nullptr || bound->contains(copy) || encoding->contains(copy)) {
                    continue;
                }
                GCGraphBuildAccess::discard(copy, built->contains(copy));
            }
        }
    };
    UnboundCopiesGuard copiesGuard{
        &encoding.fresh,
        &builtCopies,
        &copiesBeingEncoded,
        &boundCopies};

    const auto allocate = [&](GCGraph *graph) {
        ensureDraft(graph);
        const DraftEntry &entry = *drafts_.at(graph);
        const size_t bytes =
            draftGraphBytes(context_, *entry.transaction, graph, keepValueHeldFunctions_);
        auto *copy = allocateGraph(context_, entry.identity, *entry.transaction, bytes);
        encoding.fresh.emplace(graph, copy);
        encoding.bytes.emplace(graph, bytes);
        encoding.order.push_back(graph);
    };
    const auto encode = [&](GCGraph *graph) {
        const DraftEntry &entry = *drafts_.at(graph);
        GCGraph *copy           = encoding.fresh.at(graph);
        copiesBeingEncoded.insert(copy);
        encodeDraftGraph(
            context_,
            entry.identity,
            *entry.transaction,
            committed,
            copy,
            encoding.bytes.at(graph),
            keepValueHeldFunctions_,
            {},
            &encoding.fresh,
            nullptr);
        copiesBeingEncoded.erase(copy);
        builtCopies.insert(copy);
    };

    // A version is the commit's until `committed` binds it, and the commit is the one that gives
    // it back when the commit is refused: a block the encoder has not reached yet, or a graph the
    // encoder built and no program holds. The copy whose encode is running is the encoder's own
    // (`AllocatedGraphGuard` in `encodeDraftGraph`), and a copy already bound belongs to the
    // commit's program, which the session settles.
    for (auto *graph : closure) {
        // `edited_` is what the draft said: a rewrite wrote into it, or the commit's own closing of
        // it did (the loop above). A graph the draft holds as the graph it was decoded from is not
        // one of them, and keeps the version it has.
        if (!holdsGraphVersion(graph) || edited_.contains(graph)) {
            encoding.changed.push_back(graph);
            allocate(graph);
        }
    }

    // The graphs that have a new version where the program had one. What is delivered is not a
    // question a comparison of encodings may answer: a graph that got here has a draft whose
    // content is not the graph the program holds, and that draft's encoding is the version. The
    // comparison this replaces (`sameContent(old, encoded)`) did answer it, and an encoding that
    // carried less than the draft made an edit look like no edit: the commit released the copy it
    // had just encoded and handed back the graph the edit never reached. Whether a write somewhere
    // else in the transaction happened to change the encoding decided whether the edge lived.
    // `sameContent` still answers the other question -- whether the version needs a new revision
    // (`changed`, below) -- and `verifyDraftDelivery` checks the encoding against the draft itself.
    std::vector<GCGraph *> replaced;
    for (auto *graph : encoding.changed) {
        if (!holdsGraphVersion(graph)) {
            continue;
        }
        replaced.push_back(graph);
    }
    std::vector<GCGraph *> holders;
    if (!encoding.fresh.empty()) {
        // A function value names a graph in the program it was made in, and runs what that
        // program holds of everything the graph calls. So a graph that reaches a graph with a
        // new version -- by calling it, or by holding a function value of it -- needs a new
        // version too, whichever graph of the closure it is: entered from the program this
        // commit hands back, such a graph would otherwise be the version the old program holds
        // (it is one graph version in two programs), and its calls would name the old callees
        // there. The graphs that reach a new version are found backwards over the calls and the
        // function values of the closure.
        //
        // A by-name direct call is different in one respect: the caller keeps its graph and its
        // old holder and resolves the callee through the table of the program that runs it, so
        // replacing the binding must not give the caller a new graph version. Its holder is
        // another matter. A graph that holds a function value of the caller runs the caller in
        // the program the value was made in, and that program's table still names the old callee;
        // such a holder does need a new version, made in the new program, or the by-name call it
        // reaches would never see the replacement. So a by-name call passes the reach backwards
        // to the caller without versioning it, and the value-holding references pass it on to the
        // graphs that hold that caller.
        constexpr uint32_t kNone = UINT32_MAX;
        uint32_t maxId           = 0;
        for (auto *graph : closure) {
            maxId = std::max(maxId, static_cast<uint32_t>(toValue(graph->id())));
        }
        std::vector<uint32_t> indexOf(static_cast<size_t>(maxId) + 1, kNone);
        for (size_t i = 0; i < closure.size(); ++i) {
            indexOf[toValue(closure[i]->id())] = static_cast<uint32_t>(i);
        }
        const auto indexOfId = [&](GraphId id) {
            return toValue(id) < indexOf.size() ? indexOf[toValue(id)] : kNone;
        };
        constexpr uint8_t kValueRoles = kGraphRefStatic | kGraphRefRule;
        // Incoming edges of each graph, split by what the edge says about the caller: any by-value
        // reference holds the callee graph itself -- a call, a static entry, a rule, or a graph
        // held as a value (a lambda, a branch arm, a nested declaration) -- and makes the caller's
        // program depend on the callee; a value-holding reference makes the caller's function
        // value run in this program; and a reference resolved by name works only through the table
        // the running program holds. A function value written by name is a value-holding reference
        // too: the reference table holds its key, not a graph id, so the edge is read through the
        // one listing of graph edges, which resolves the key in the table of the program the graph
        // runs in. A graph that holds such a value reaches the graph the key names exactly as a
        // by-value holder reaches its graph: the value names one graph version, and the holder
        // must be a new version for the value to follow a replaced graph.
        //
        // `GraphEdge::byName` tells the two apart. A by-name call and a by-name callee or rule
        // reference entry (a recorded dependency, a rule maker's side) are answered by the table:
        // their caller keeps its version and only passes the reach backwards. A reference that
        // names the graph itself (by value, or a by-name static function value) versions the
        // caller that reaches the new version.
        struct Edges {
            std::vector<uint32_t> first;
            std::vector<uint32_t> from;
            std::vector<uint32_t> filled;

            void add(uint32_t at, uint32_t caller) { from[filled[at]++] = caller; }
            uint32_t begin(uint32_t at) const { return first[at]; }
            uint32_t end(uint32_t at) const { return first[at + 1]; }
        };
        const auto buildEdges = [&](auto &&forEach) {
            Edges edges;
            edges.first.assign(closure.size() + 1, 0);
            forEach([&](uint32_t, uint32_t to) { ++edges.first[to + 1]; });
            for (size_t i = 0; i < closure.size(); ++i) {
                edges.first[i + 1] += edges.first[i];
            }
            edges.from.resize(edges.first.back());
            edges.filled.assign(edges.first.begin(), edges.first.end() - 1);
            forEach([&](uint32_t from, uint32_t to) { edges.add(to, from); });
            return edges;
        };
        const Edges callers      = buildEdges([&](auto &&visit) {
            for (uint32_t from = 0; from < closure.size(); ++from) {
                auto *graph = closure[from];
                for (const GraphEdge &edge :
                     graphEdges(program_, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
                    if (edge.byName && (edge.roles & kGraphRefStatic) == 0) {
                        continue; // read through the table: namedCallers passes the reach backwards
                    }
                    if (edge.target != nullptr) {
                        if (const uint32_t to = indexOfId(edge.target->id()); to != kNone) {
                            visit(from, to);
                        }
                    }
                }
            }
        });
        const Edges valueCallers = buildEdges([&](auto &&visit) {
            for (uint32_t from = 0; from < closure.size(); ++from) {
                auto *graph = closure[from];
                for (const GraphEdge &edge :
                     graphEdges(program_, *graph, {kEdgeStatic, kEdgeRule})) {
                    if ((edge.roles & kValueRoles) != 0 && edge.target != nullptr) {
                        if (edge.byName && (edge.roles & kGraphRefStatic) == 0) {
                            continue; // a by-name rule: the table answers it, namedCallers passes
                                      // on
                        }
                        if (const uint32_t to = indexOfId(edge.target->id()); to != kNone) {
                            visit(from, to);
                        }
                    }
                }
            }
        });
        // A by-name call is a node, not a reference-table id: the callee is the entry the
        // program this session started from names for the call's key. A key that program does
        // not name is a callee this commit adds, so its caller's program changed as well. A
        // by-name callee or rule reference entry is answered by that same table: a recorded
        // dependency and a rule maker's side no node calls reach the graph only through the
        // table, so their caller keeps its version too and only its holder follows the new one.
        // A by-name function value is a value-holding reference and stays in `callers` and
        // `valueCallers` (`graphEdges` reads the table's names), and a value names the row of a
        // function that program already names -- a commit adds no new function name.
        std::vector<uint32_t> addedCallers;
        const Edges namedCallers = buildEdges([&](auto &&visit) {
            for (uint32_t from = 0; from < closure.size(); ++from) {
                auto *graph = closure[from];
                for (const GraphEdge &edge :
                     graphEdges(program_, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
                    if (edge.byName && (edge.roles & kGraphRefStatic) == 0 &&
                        edge.target != nullptr) {
                        if (const uint32_t to = indexOfId(edge.target->id()); to != kNone) {
                            visit(from, to);
                        }
                    }
                }
                if (!graph->hasNodePayload()) {
                    continue;
                }
                for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                    const camel::core::SymId name = graph->calleeNameOf(it.ref());
                    if (name == camel::core::kEmptySym) {
                        continue;
                    }
                    const GCGraph *target =
                        program_->calleeOfName(program_->enclosingTable(graph), name);
                    if (target == nullptr) {
                        addedCallers.push_back(from);
                        continue;
                    }
                    const uint32_t to = indexOfId(target->id());
                    if (to != kNone) {
                        visit(from, to);
                    }
                }
            }
        });
        std::vector<uint8_t> reaches(closure.size(), 0), reencode(closure.size(), 0);
        std::vector<uint32_t> work;
        const auto markReaches = [&](uint32_t at) {
            if (!reaches[at]) {
                reaches[at] = 1;
                work.push_back(at);
            }
        };
        const auto markReencode = [&](uint32_t at) {
            if (!reencode[at]) {
                reencode[at] = 1;
                markReaches(at);
            }
        };
        for (auto *graph : replaced) {
            if (const uint32_t at = indexOfId(graph->id()); at != kNone) {
                markReencode(at);
            }
        }
        for (const auto &[oldGraph, newGraph] : encoding.fresh) {
            (void)newGraph;
            // A graph this commit encoded is where the new call targets are; a caller that
            // reaches it must be told, but the graph itself is already encoded.
            if (const uint32_t at = indexOfId(oldGraph->id()); at != kNone) {
                markReaches(at);
            }
        }
        for (const uint32_t from : addedCallers) {
            markReaches(from);
        }
        while (!work.empty()) {
            const uint32_t at = work.back();
            work.pop_back();
            // A caller whose callee has a new version needs one too, and so does a holder of a
            // function value whose program changed; a by-name caller only learns that its
            // program changed, because it resolves the callee through the table.
            for (uint32_t k = callers.begin(at); k < callers.end(at); ++k) {
                if (reencode[at]) {
                    markReencode(callers.from[k]);
                } else {
                    markReaches(callers.from[k]);
                }
            }
            for (uint32_t k = valueCallers.begin(at); k < valueCallers.end(at); ++k) {
                markReencode(valueCallers.from[k]);
            }
            for (uint32_t k = namedCallers.begin(at); k < namedCallers.end(at); ++k) {
                markReaches(namedCallers.from[k]);
            }
        }
        for (auto *holder : closure) {
            if (encoding.fresh.contains(holder)) {
                continue;
            }
            const uint32_t at = indexOfId(holder->id());
            if (at == kNone || !reencode[at]) {
                continue;
            }
            allocate(holder);
            holders.push_back(holder);
        }
    }
    // The tables of this program version name the graph versions the commit made, and they are
    // attached before any graph is encoded: a graph version's static function values are made in
    // the encode, over the version the commit gives them and the table this set derives for it.
    // The old program and its tables are not touched.
    rebuildCommittedEnvTables(committed, base, closure, encoding);
    // Every graph of this commit is encoded before any of them is bound into the program: a graph
    // is built in graph-space memory nothing holds yet, and the encoder resolves the new version
    // of a graph it names through `encoding.fresh` (by the graph, in `cloneStaticSlot`, and by its
    // id, in `encodeDraftGraph`), not through the program's table. Only when every copy is built
    // does the program's table hold them, all at once. A changed graph's copy may name a holder's
    // and a holder's a changed graph's; binding after the encodings run covers both, and a
    // function value a holder carries is made in an encode whose new versions resolve through
    // `fresh` too.
    for (auto it = encoding.changed.rbegin(); it != encoding.changed.rend(); ++it) {
        encode(*it);
    }
    for (auto *holder : holders) {
        encode(holder);
    }
    for (GCGraph *graph : encoding.order) {
        GCGraph *copy = encoding.fresh.at(graph);
        // In `boundCopies` before the bind: a bind that throws after noting the graph (the
        // manager has it, the program may not) leaves memory another owner knows of, and only the
        // copies nothing was told of are the commit's to give back.
        boundCopies.insert(copy);
        committed->bind(copy->id(), copy);
    }
}

/// The content a commit's table rebuild reads: the draft of every graph whose version the commit
/// is replacing (the walk knows a graph by the old version it holds), and the graph itself for the
/// graphs that keep the version they have. The tables are rebuilt before the encode, so a copy has
/// no graph yet to read; the draft is the content the commit is delivering.
class RuntimeGraphDraftSession::CommitTableContent final : public EnvTableGraphContent {
  public:
    explicit CommitTableContent(const RuntimeGraphDraftSession &session) : session_(session) {}

    void eachNamedReference(
        const GCGraph *content, const std::function<void(std::string_view)> &visit) const override {
        if (const GCGraph *source = draftSource(content); source != nullptr) {
            const GraphDraft &draft =
                session_.drafts_.at(const_cast<GCGraph *>(source))->transaction->graph();
            const std::vector<bool> live = liveStaticSlots(draft);
            draft.forEachNamedReference(
                [&](const camel::core::SymId name) { visit(camel::core::symbolText(name)); },
                &live);
            return;
        }
        if (content == nullptr) {
            return;
        }
        content->forEachNamedReference(
            [&](const camel::core::SymId name) { visit(camel::core::symbolText(name)); });
    }

  private:
    /// The graph whose draft holds the content the walk reads for `content`: `content` itself when
    /// a draft is open over it, and null when the graph the program holds answers for itself.
    const GCGraph *draftSource(const GCGraph *content) const {
        if (content == nullptr) {
            return nullptr;
        }
        return session_.drafts_.contains(const_cast<GCGraph *>(content)) ? content : nullptr;
    }

    const RuntimeGraphDraftSession &session_;
};

void RuntimeGraphDraftSession::rebuildCommittedEnvTables(
    Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
    const CommitEncoding &encoding) {
    const EnvTableSet *oldTables = base != nullptr ? base->envTables() : nullptr;
    if (oldTables == nullptr || committed == nullptr) {
        return;
    }
    std::unordered_map<const GCGraph *, GCGraph *> fresh;
    fresh.reserve(encoding.fresh.size());
    for (const auto &[oldGraph, newGraph] : encoding.fresh) {
        if (oldGraph != nullptr && newGraph != nullptr) {
            fresh.emplace(oldGraph, newGraph);
        }
    }
    // The table each graph of this delivery reads its names in, by the one rule the delivered
    // program answers (`enclosingTableBy`, which `Program::enclosingTable` asks; the call below is
    // that same rule, not a second one): the table whose entries name the graph, else the table of
    // the nearest graph its outer chain names as an entry, else the root table. The rebuild starts
    // from the old tables, so its entry lookup is the old set's `tableOwning` -- a commit's
    // versions keep the graph's id and an entry it replaced names the delivered version of the
    // same graph -- and its outer chains are the drafts' (the chains the delivered versions have).
    // The rebuild cannot take the table a graph is reached with by value: a nested graph a caller
    // or a by-value referrer reaches may have been made by another module's code and still reads
    // its names where its outer chain puts it.
    const auto deliveredOuter = [&](const GCGraph *graph) -> GraphId {
        const size_t index = toValue(graph->id());
        if (index < draftedGraphs_.size() && draftedGraphs_[index] != nullptr) {
            if (const auto found = drafts_.find(draftedGraphs_[index]); found != drafts_.end()) {
                return found->second->transaction->graph().outerGraphId();
            }
            return draftedGraphs_[index]->outerGraphId();
        }
        return graph->outerGraphId();
    };
    std::vector<EnvTableNamedGraph> namedGraphs;
    namedGraphs.reserve(closure.size());
    for (const GCGraph *graph : closure) {
        if (graph == nullptr) {
            continue;
        }
        const EnvTable *home = enclosingTableBy(
            base->rootTable(),
            base->root() != nullptr ? base->root()->id() : kInvalidGraphId,
            graph,
            [&](const GCGraph *candidate) { return oldTables->tableOwning(candidate); },
            [&](GraphId id) { return static_cast<const GCGraph *>(work_->graph(id)); },
            deliveredOuter);
        if (home != nullptr) {
            namedGraphs.push_back(EnvTableNamedGraph{graph, home->moduleKey()});
        }
    }
    // The rebuilt tables are objects of the graph space and the committed program carries the
    // set only after the attach below; no collection may run in between.
    camel::core::mm::NoCollectionScope noCollection;
    const CommitTableContent content(*this);
    EnvTableSet *tables = remapEnvTableGraphs(*oldTables, fresh, namedGraphs, &content);
    if (tables == nullptr) {
        throw std::runtime_error(
            "the committed program's environment tables could not be rebuilt from the old ones");
    }
    // The set is the program's from here on: the program is provisional and its settlement frees
    // what it carries. The committed program's root table is the base's root table mapped into the
    // rebuilt set; every other graph's table is derived from the rebuilt tables and the graphs
    // (`enclosingTable`), so the commit remaps tables and records no per-graph table of its own.
    const EnvTable *baseRoot = base->rootTable();
    const EnvTable *mappedRoot =
        baseRoot != nullptr ? tables->table(baseRoot->moduleKey()) : nullptr;
    camel::runtime::ProgramEnvTables(*committed).setEnvTables(tables, mappedRoot);
}

void RuntimeGraphDraftSession::inheritDeliveredRevisions(const CommitEncoding &encoding) const {
    // The copy is the same graph to the fact store; a new revision only for a graph that was
    // edited and not encoded back to the same content (what a graph refers to is the fact
    // engine's business: closureRevision). This is all `sameContent` decides: a revision is a
    // number about the content that was delivered, and the content is the copy.
    //
    // It is made before the staged return and not after it, because a revision is what every
    // reading of a body is keyed by: `footprintOf` caches by `(closureRevision(program, graph),
    // epoch)`, so a staged copy left at the revision of the graph it was encoded from answers a
    // later round with the footprint of a body it no longer has -- the same key, a different body.
    // This is another defect met on the way and fixed here; it is not the cause of the two red
    // cases this branch follows: the staged measurement of the same program still reproduces them.
    for (const auto &[graph, copy] : encoding.fresh) {
        const bool changed = edited_.contains(graph) && !sameGraphContentImpl(*graph, *copy);
        GCGraphBuildAccess::inheritRevision(copy, graph, changed);
    }
}

void RuntimeGraphDraftSession::validateEncodedGraphs(
    Program *committed, const CommitEncoding &encoding) {
    for (auto *graph : encoding.order) {
        if (auto it = encoding.fresh.find(graph); it != encoding.fresh.end()) {
            camel::runtime::validateGraphForEdit(
                *committed,
                it->second,
                camel::runtime::GraphValidationTier::Values);
        }
    }
    for (auto *graph : encoding.order) {
        if (auto it = encoding.fresh.find(graph); it != encoding.fresh.end()) {
            camel::runtime::validateGraphForEdit(
                *committed,
                it->second,
                camel::runtime::GraphValidationTier::Structure,
                graphState_);
        }
    }
    for (auto *graph : encoding.order) {
        if (auto it = encoding.fresh.find(graph); it != encoding.fresh.end()) {
            camel::runtime::validateGraphForEdit(
                *committed,
                it->second,
                camel::runtime::GraphValidationTier::Whole,
                graphState_);
        }
    }
}

void RuntimeGraphDraftSession::retainNamedGraphs(
    Program *committed, std::vector<GCGraph *> &closure, const CommitEncoding &encoding) {
    // Only what the delivery names stays: the table above was bound so that the encoding could
    // resolve every id, and a graph nothing in the delivery names is not one the program holds. The
    // walk is a fixpoint over the ids the encoded graphs carry -- reflections through `refs()` and
    // through a FUNC node's callee -- and it reads the version this commit encodes where there is
    // one.
    std::unordered_set<uint32_t> named;
    std::vector<GCGraph *> worklist;
    const auto nameIds = [&](std::span<const GraphId> ids) {
        std::vector<GraphId> fresh;
        fresh.reserve(ids.size());
        for (const GraphId id : ids) {
            if (isValid(id) && named.insert(toValue(id)).second) {
                fresh.push_back(id);
            }
        }
        for (GCGraph *graph : committed->resolve(fresh)) {
            worklist.push_back(graph);
        }
    };
    for (GCGraph *graph : closure) {
        if (graph == nullptr) {
            continue;
        }
        const auto at = encoding.fresh.find(graph);
        worklist.push_back(at != encoding.fresh.end() ? at->second : graph);
        named.insert(toValue(graph->id()));
    }
    for (size_t head = 0; head < worklist.size(); ++head) {
        GCGraph *graph = worklist[head];
        if (graph == nullptr || !graph->hasNodePayload()) {
            continue;
        }
        std::vector<GraphId> refIds;
        refIds.reserve(graph->refs().size());
        // The graphs this one names: the reference table's by-value ids and the graphs the keys
        // of its by-name static references resolve to in the delivered program's tables. A key
        // resolves through the table, so the target is read through `graphEdges` rather than the
        // reference table, which holds no id for a by-name entry.
        for (const GraphEdge &edge :
             graphEdges(committed, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
            refIds.push_back(edge.target != nullptr ? edge.target->id() : kInvalidGraphId);
        }
        nameIds(refIds);
        const EnvTable *table = committed->enclosingTable(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if (const auto *node = graph->node(it.ref());
                node != nullptr && node->kind == GCNodeKind::Func) {
                if (const GraphId callee = graph->calleeIdOf(it.ref()); isValid(callee)) {
                    nameIds(std::span(&callee, 1));
                } else if (const GCGraph *target = committed->calleeOf(table, *graph, it.ref())) {
                    // A direct call by name carries no graph id; the environment table of the
                    // committed program is what names the graph the delivery keeps.
                    const auto targetId = target->id();
                    nameIds(std::span(&targetId, 1));
                }
            }
        }
    }
    for (const uint32_t id : encoding.tableBound) {
        if (named.contains(id)) {
            continue;
        }
        // A graph the delivery does not name was bound so the encoding could resolve it. The table
        // it hands on holds only what this commit delivered, and the declarations it keeps are
        // bound below, from the program it started from. What the rewrite left without a reader is
        // the retraction block's question, not this one's.
        committed->bind(static_cast<GraphId>(id), nullptr);
    }
}

std::unordered_set<uint32_t> RuntimeGraphDraftSession::bindDeclarations(
    Program *committed, const Program *base, const GCGraph *root) {
    committed->setRoot(committed->versionOf(*root));
    // The declarations of the program this commit started from are roots of what the program keeps
    // (`Program::holders`), and a commit delivers them: a function the module declares is part of
    // the program whether or not anything calls it, so the version the program held is bound into
    // the table this commit hands on, where it was. Only deleting the declaration takes it away,
    // and a rewrite is not a deletion.
    std::vector<GCGraph *> keptRoots;
    for (GCGraph *root : base->holders()) {
        if (GCGraph *held = camel::runtime::ProgramGraphHold(*committed).bindIfMissing(root)) {
            keptRoots.push_back(held);
        }
    }
    // What the program keeps now: the same walk, over the table this commit delivers (`keptGraphs`
    // asks this question of a program, and this is that question asked of a program still being
    // built -- the roots above, and every graph they reach among the graphs it holds).
    std::unordered_set<uint32_t> keptAfterIds;
    for (const auto *graph : committed->reachableFrom(keptRoots)) {
        keptAfterIds.insert(toValue(graph->id()));
    }
    return keptAfterIds;
}

void RuntimeGraphDraftSession::verifyDeliveredGraphs(
    Program *committed, const CommitEncoding &encoding) const {
    if (!draftDeliveryCheckEnabled()) {
        return;
    }
    std::vector<GCGraph *> delivered(encoding.changed);
    std::unordered_set<GCGraph *> seen(encoding.changed.begin(), encoding.changed.end());
    for (auto *graph : encoding.order) {
        if (seen.insert(graph).second) {
            delivered.push_back(graph);
        }
    }
    for (auto *graph : delivered) {
        const auto draft = drafts_.find(graph);
        if (draft == drafts_.end() || draft->second->transaction == nullptr) {
            continue;
        }
        const auto *installed = committed->versionOf(*graph);
        if (installed == nullptr) {
            continue;
        }
        camel::runtime::validateDeliveredDraft(
            *draft->second->transaction,
            *installed,
            draft->second->identity.name);
    }
}

void RuntimeGraphDraftSession::askCommitChecks(
    Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
    const CommitEncoding &encoding, const camel::core::type::FunctionType *declaration,
    bool declarationStated) {
    // The commit checks of the effect analysis and of the calculus
    // (docs/design/evaluation/effect-facts.cn.md 4), asked of every graph this commit changed,
    // through the one function every commit path uses (`camel::runtime::commitViolation`): a pass
    // written in Camel reaches a rewrite only through the graph module, and the graph module's
    // `commit` is this commit, so this is the single place both paths answer the same question. A
    // rewrite through the draft API that splices nodes in reaches it here too.
    //
    // Asked by what the draft added, not by what the build is:
    // a draft that added an access is asked the effect and order
    // checks in every build, and a draft that added none owes no answer about them in any build --
    // the public edits of the graph module (`replace`, `erase`, `add_constant`, `eval`) make no
    // node that carries an access, and `replace` promises that what the node it removed ordered
    // stays ordered (stdlib/graph.cml). The exit check and the seal's acyclicity check are asked of
    // every commit, from the seal this commit runs just below (`validateRuntimeGraphPayload`): they
    // are properties of the graph delivered, not of what the commit added.
    //
    // What is judged is what the commit made: a node whose reference the graph the draft was
    // decoded from does not have. The regions it answers for are those nodes' regions and every
    // region around them (`commitViolation`), because an owner node stands for what is under it and
    // a splice deep inside a branch changes what the branch carries outside.
    // `--commit-check all`: every graph of the program this commit produces answers every
    // question, the ones this commit did not encode too (and without the tier of the edit record).
    // The graph a commit left as it was is read as a graph made whole (`owned`): it has nothing to
    // be compared against and no draft that says what was edited in it.
    const bool checkAll = context_->commitChecksAll();
    std::vector<std::pair<GCGraph *, const GCGraph *>> asked(
        encoding.fresh.begin(),
        encoding.fresh.end());
    // A commit that edits nothing still delivers a function, and a block that states a type
    // answers for it (`graph-editing` design 2 and 8: the declaration is a claim about what the
    // block declares, not about what the edit did). The graphs above are the ones the draft's
    // record names, so a block whose body only reads -- no edit, no graph in `fresh` -- would be
    // asked nothing at all; the graph the draft was opened on is asked here, as a graph the commit
    // makes whole (nothing was edited in it, so every node of it is what the commit delivers).
    if (declarationStated) {
        const GraphId deliveredId = runtimeRoot_->id();
        const bool askedAlready =
            std::any_of(asked.begin(), asked.end(), [deliveredId](const auto &entry) {
                return entry.first != nullptr && entry.first->id() == deliveredId;
            });
        if (!askedAlready) {
            if (const GCGraph *delivered = committed->root(); delivered != nullptr) {
                asked.emplace_back(nullptr, delivered);
            }
        }
    }
    // The program version this commit produces: the one it was made on top of, with the versions it
    // delivers bound over it. `committed` holds the graphs this commit re-encoded and what the
    // commit's closure reached beside them, which for a session over one function of a wide program
    // is little more than the graph it rewrites; the option below is about the whole program, so
    // the table it is asked of is this one. It is assembled here from the program this session
    // started from and the versions this commit encoded, and only when the closure is smaller than
    // the program -- otherwise `committed` holds the whole of it already and the commit is asked
    // there, as it always was.
    //
    // The counts line below names the same program for either reading of the option (the count is a
    // reading of the program; the option only changes how many graphs of it are asked), so a run
    // that asks for the line assembles it too.
    bool wholeWanted = checkAll;
    if constexpr (camel::profile::kProfile) {
        wholeWanted = wholeWanted || camel::profile::commitCheckCounts();
    }
    const Program *checked = committed;
    ProgramHold whole;
    if (wholeWanted && committed->graphs().size() < base->graphs().size()) {
        whole  = ProgramHold(*context_, context_->reserveProgram());
        *whole = *base;
        for (const auto &[graph, copy] : encoding.fresh) {
            whole->bind(graph->id(), copy);
        }
        if (const GCGraph *root = committed->root(); root != nullptr) {
            whole->setRoot(whole->graph(root->id()));
        }
        checked = whole.get();
    }
    if (checkAll) {
        std::unordered_set<const GCGraph *> encoded;
        for (const auto &entry : encoding.fresh) {
            encoded.insert(entry.second);
        }
        for (const GCGraph *held : checked->graphs()) {
            if (!encoded.contains(held)) {
                asked.emplace_back(nullptr, held);
            }
        }
    }
    // A reading, not a check: how many graphs this commit actually asks, against how many the
    // program it produces holds (`--commit-check all` is the option under test, and a count is
    // the only thing that tells "all asked every graph" from "all asked what tiered asks").
    //
    // It is off unless `std::profile commit_check_counts=true` asks for it, which is the
    // parameter's declared default (`src/stdlib/std.cml`): a run that never names the parameter
    // writes nothing, and a reader can read this block as a reading of its own rather than as part
    // of every profile run's stderr. `kProfile` is the second, independent condition -- a Release
    // or Debug build has no counters to print and discards the block, so the flag stays in every
    // build while only one build can act on it.
    //
    // The numbers answer the question the paper's table cannot, with no timing in them:
    //   tier       the option's reading for this commit;
    //   committed  graphs the program this commit produces holds (`Program::graphs`, every graph by
    //              id, with the versions this commit delivers bound over the program it started
    //              from: `checked`, which is `committed` unless the commit's closure is narrower);
    //   before     graphs the program this session started from held (the same count, before the
    //              commit: a commit that delivers one graph out of a wide program shows up here);
    //   encoded    graphs this commit re-encoded (`fresh`);
    //   asked      entries the check loop below walks.
    if constexpr (camel::profile::kProfile) {
        if (camel::profile::commitCheckCounts()) {
            const Program *before = program_.get();
            std::fprintf(
                stderr,
                "[commit-check-count] tier=%s committed_graphs=%zu before_graphs=%zu encoded=%zu "
                "asked=%zu\n",
                checkAll ? "all" : "tiered",
                checked->graphs().size(),
                before != nullptr ? before->graphs().size() : 0,
                encoding.fresh.size(),
                asked.size());
        }
    }
    // The walks this commit's questions share (`CommitCheckWalks`, resources.h): a commit that
    // changed several graphs asks each of them the same two questions, and the callees' footprints
    // under them are the same reads. One walk for the commit, and every ask below reuses it; a
    // commit that asks about one graph passes nothing and gets the one walk it always had.
    std::optional<CommitCheckWalks> sharedWalks;
    const camel::runtime::ResourceOwner committedOwner =
        camel::runtime::frozenResourceOwner(*committed);
    const camel::runtime::ResourceOwner checkedOwner =
        camel::runtime::frozenResourceOwner(*checked);
    std::optional<camel::runtime::ResourceOwner> beforeOwner;
    if (program_) {
        beforeOwner.emplace(camel::runtime::frozenResourceOwner(*program_));
    }
    if (asked.size() > 1) {
        sharedWalks.emplace(committedOwner, beforeOwner ? &*beforeOwner : nullptr);
    }
    for (const auto &[graph, copy] : asked) {
        // A graph this commit made has no version in the program it started from and no draft that
        // recorded an edit of it: every node in it is one this commit put there, so the whole graph
        // is what the checks answer for. `owned` is that reading. Leaving these graphs out asked
        // nothing about the one shape nobody had vouched for yet, and a new graph is exactly where
        // two conflicting writes can stand in one region with nothing explaining their order.
        const bool owned = graph == nullptr || !holdsGraphVersion(graph);
        if (!checkAll && !owned && !edited_.contains(graph)) {
            continue;
        }
        std::vector<gc_node_ref_t> made;
        if (owned) {
            for (gc_node_ref_t ref = 0; ref < copy->nodeCount(); ++ref) {
                if (copy->node(ref) != nullptr) {
                    made.push_back(ref);
                }
            }
        } else {
            for (gc_node_ref_t ref = 0; ref < copy->nodeCount(); ++ref) {
                if (graph == nullptr || ref >= graph->nodeCount() || graph->node(ref) == nullptr) {
                    made.push_back(ref);
                }
            }
        }
        // The other half of the tier (docs/design/evaluation/effect-facts.cn.md 4): the existing
        // nodes the draft changed in place through the low-level interface -- an operand added or
        // taken away, an operator swapped -- which owes the effect and the order checks although it
        // made no node at all. `made` alone cannot see it, and a commit that read only `made`
        // published an edit that dropped an ordering without asking anything.
        std::vector<gc_node_ref_t> changed;
        // The tier the record owes (GraphDraft::editTier): the kinds this draft used, read off the
        // edit record both entries write (src/kernel/runtime/draft_edit.cpp). A draft whose record
        // names only edits that keep both promises passes neither flag and is not asked either
        // question, which is the table of docs/design/evaluation/effect-facts.cn.md 4 read as the
        // rule it is -- the tier is a fact about *which edit was used*, not about whether a node
        // was made. A draft this commit cannot read the record of owes both, as every commit did
        // before the record existed: no record is no promise.
        EditTier tier{.effects = true, .order = true};
        // The edit record, for the one thing a refusal needs from it that no other reading answers:
        // the position of the edit that made the node the check names (design 8.3, `EditNote`).
        std::span<const EditNote> notes;
        if (!owned) {
            if (const auto at = drafts_.find(graph);
                at != drafts_.end() && at->second->transaction) {
#ifndef NDEBUG
                // docs/design/evaluation/effect-facts.cn.md 4: a debug build asks all six questions
                // whatever the record names -- the test layer runs on a debug build, and a check
                // whose only caller is a run that may skip it is not checked. No switch turns this
                // off, and the `#else` branch is the line that stood here, so the release path is
                // unchanged to the character.
                tier = EditTier{.effects = true, .order = true};
#else
                if (!checkAll) {
                    tier = at->second->transaction->edit().editTier();
                }
#endif
                const std::span<const gc_node_ref_t> edits =
                    at->second->transaction->edit().lowLevelEdits();
                changed.assign(edits.begin(), edits.end());
                notes = at->second->transaction->edit().editNotes();
            }
        }
        // `graph` is the version this session started from, and `program_` is the program that
        // holds it: the reading of what the commit started from is taken there and not in the
        // program the commit produces (`resources.h`, `beforeProgram`), because this commit is
        // delivering new declarations for the callees it rewrote. Under `--commit-check all` a
        // callee is resolved in the program this commit produces (a graph the commit left as it was
        // may call a version it publishes); the tiered reading resolves it in `committed`, as it
        // always has.
        if (const auto violation = commitViolation(
                checkAll ? checkedOwner : committedOwner,
                *copy,
                made,
                changed,
                owned ? nullptr : graph,
                beforeOwner ? &*beforeOwner : nullptr,
                tier.effects,
                tier.order,
                notes.data(),
                notes.size(),
                sharedWalks ? &*sharedWalks : nullptr,
                declaration,
                declarationStated)) {
            throw GraphCommitRefused(*violation);
        }
    }
}

void RuntimeGraphDraftSession::retractUnreachedGraphs(
    Program *committed, std::vector<GCGraph *> &closure, size_t rewritten,
    const std::unordered_set<uint32_t> &keptBefore, const std::unordered_set<uint32_t> &keptAfter) {
    // The graphs this session's closure claimed and no holder of the encoded program reaches are
    // retracted: a rewrite that removed the last reader of a graph leaves the graph in the
    // session's table with nothing referring to it, and the declarations a program carries are the
    // ones its graphs make. The walk is of the graphs this commit encoded, not of the drafts it
    // read: the drafts say what the rewrite meant, the encoded graphs say what it did.
    //
    // SUP-1: `std::macro` folds a configuration read into a constant; the graph that read the file
    // (`fs::read_text`) stayed in the published table with nothing calling it, and carried its
    // `fs (read)` declaration there. The optimizer's boundary check reads a program's table,
    // referenced or not, so `std::opt` -- which publishes the closure its own rewrite reaches --
    // was refused for removing a resource this program no longer touched. Retracting what nothing
    // reaches is what keeps a program's declarations equal to the program.
    //
    // Reachable from the root is not reachable at all: the walk from the root skips a graph only
    // a nested reference leads to (design principles 8.8), and a program that holds such a graph
    // still reads it on demand. So what is asked of each claimed graph is whether the program keeps
    // it, and the program is asked through the one list of its holders (`Program::holders`: the
    // root, the semantic body of each `#impl` function, the graph of each type specialization, the
    // graphs a static entry table names) -- what the program holds is not this commit's to take.
    // The judgement is the holder, not the kind of graph, and there is one such judgement.
    // A graph is claimed when this commit rewrote it -- the closure before the carry -- and not
    // because the program holds it: the carry widens the program's own table, and a graph that
    // came out of that table is not one of this commit's to take.
    std::unordered_set<uint32_t> claimed;
    claimed.reserve(rewritten);
    for (size_t i = 0; i < rewritten; ++i) {
        claimed.insert(toValue(closure[i]->id()));
    }
    // What the program keeps after this commit, read the way the before set was read
    // (`keptAfterIds`: the walk from the entry and the program's declarations, over the table
    // this commit publishes). A graph a rewrite leaves with no reader is one the program kept
    // before and does not keep now, and only those are this commit's to give up.
    //
    // A declaration is a root in both sets -- the module declares the function, so nothing has
    // to call it for the program to hold it -- so the commit does not take it, and a pass that
    // walked it before the commit finds it after (`test::rules` reports such a function). A
    // graph the program never kept is not one a rewrite left without a reader: it was not there
    // before.
    std::vector<uint32_t> candidates;
    for (const uint32_t id : claimed) {
        if (keptAfter.contains(id) || !keptBefore.contains(id)) {
            continue;
        }
        if (committed->holdsId(static_cast<GraphId>(id))) {
            candidates.push_back(id);
        }
    }
    // The program gives up the graph: a table that holds a version of it with nothing
    // referring to it is the shape a commit exists to end. Binding nothing is how the table
    // loses an entry (Program::bind, `graphs()` skips what is not bound).
    std::vector<uint32_t> retracted;
    for (const uint32_t id : candidates) {
        if (keptAfter.contains(id)) {
            continue;
        }
        committed->bind(static_cast<GraphId>(id), nullptr);
        retracted.push_back(id);
    }
    if (!retracted.empty()) {
        // A function value names the program it resolves in, and that program holds the graph the
        // value names: what this commit keeps reaches only graphs it still holds, so a graph
        // given up here is named by no function value the program keeps.
        std::erase_if(closure, [&](GCGraph *graph) {
            return std::ranges::find(retracted, toValue(graph->id())) != retracted.end();
        });
    }
}

void RuntimeGraphDraftSession::pruneSpecializations(Program *committed) {
    // The table is a cache, not an owner (specializations.h): an entry whose specialization the
    // program does not hold names a graph the snapshot collected, and an entry whose callee got a
    // new version names one this program no longer has. Neither resolves in a later session, so
    // the program forgets them: it keeps the specializations its root reaches, and a session that
    // needs another makes that one again. Nothing here binds a graph the closure does not reach,
    // so a specialization nothing calls is collected with the snapshot it was in.
    committed->specializations().eraseIf([&](const ProgramSpecializationKey &key, GraphId id) {
        const auto *specialized = committed->graph(id);
        if (specialized == nullptr) {
            return false;
        }
        const auto *base = committed->graph(key.baseGraph);
        return base != nullptr && base->revision() == key.baseRevision;
    });
}

void RuntimeGraphDraftSession::resetAfterCommit(
    const Program *committed, const CommitEncoding &encoding) {
    // A made graph is named by the version the program holds after the commit, not by the work
    // table's graph the commit encoded: the record on the committed program names the copy, so
    // the session's own books move to the copies that are held and give up the graphs that are
    // not. The old graphs are still in the base this commit read, so their addresses can be
    // resolved through `encoding.fresh` before `program_` is replaced.
    std::unordered_set<const GCGraph *> held;
    if (committed != nullptr) {
        for (GCGraph *graph : committed->graphs()) {
            held.insert(graph);
        }
    }
    std::vector<GCGraph *> made;
    made.reserve(madeGraphs_.size());
    for (GCGraph *graph : madeGraphs_) {
        const auto fresh   = encoding.fresh.find(graph);
        GCGraph *installed = fresh != encoding.fresh.end() ? fresh->second : graph;
        if (held.contains(installed)) {
            made.push_back(installed);
        }
    }
    madeGraphs_ = std::move(made);

    // The commit hands the program to its caller and remembers what it was made from; it does
    // not install it, and the session holds it through `program_` until the caller's function
    // value or the next commit stands in its place.
    program_     = ProgramHold(*context_, committed);
    runtimeRoot_ = program_->root();
    work_        = ProgramHold(*context_, context_->reserveProgram());
    *work_       = *program_;
    camel::runtime::ProgramEnvTables(*work_).adoptEnvironmentTables(*program_);
    closureCache_.valid = false;
#ifndef NDEBUG
    noteDraftsCleared(*debugRoots_);
#endif
    // A draft goes with the commit that settled it: the counts it still holds are for values
    // the commit's graph did not take from the draft's slots as they stood (a slot the encoder
    // replaced by a copy, a dead slot, a slot of a graph the commit left out), and the draft
    // gives them back where it gives up its slots.
    for (auto &entry : drafts_) {
        if (entry.second != nullptr && entry.second->transaction != nullptr) {
            entry.second->transaction->edit().releaseStaticSlotCounts();
        }
    }
    drafts_.clear();
    draftedGraphs_.clear();
    draftRefs_.clear();
    edited_.clear();
}

bool judgeImplBodyEffects(const Program &program, const core::context::context_ptr_t &ctx) {
    if (ctx == nullptr) {
        return true;
    }
    if (ctx->rtmDiags()->hasErrors()) {
        return false;
    }
    const camel::runtime::Program *judged = &program;
    const camel::runtime::ResourceOwner owner = camel::runtime::frozenResourceOwner(*judged);
    for (GCGraph *body : judged->implBodies()) {
        if (body == nullptr || !body->hasNodePayload()) {
            continue;
        }
        const std::string &uri = body->implKernelUri();
        if (uri.empty()) {
            continue;
        }
        // The declaration the body owes is the one its operator states. An operator the table
        // says nothing about here is not judged: "no declaration readable" is not the same as
        // "declares nothing" (that is an empty spec, below).
        const core::OperId oper                   = core::OperatorTable::instance().intern(uri);
        const core::sem::OperatorSemantics *facts = core::OperatorTable::instance().semantics(oper);
        if (facts == nullptr || !facts->resources) {
            continue;
        }
        const core::sem::ResourceSpec &declared = *facts->resources;
        // An operator whose effect is the function handed to it says what the promise is at the
        // operand, not here: the body's own accesses are then not the whole answer.
        if (!declared.functionSlots.empty()) {
            continue;
        }
        const GraphFootprint footprint = footprintOf(owner, *body);
        std::vector<core::sem::Resource> allocated;
        for (auto it = body->nodes().begin(); it != body->nodes().end(); ++it) {
            const NodeResources made = resourcesOf(owner, *body, it.ref());
            if (made.allocates) {
                allocated.push_back(*made.allocates);
            }
        }
        const std::vector<BeyondDeclaration> beyond =
            effectsBeyondDeclaration(footprint, declared, allocated);
        if (beyond.empty()) {
            continue;
        }
        std::string detail;
        for (const BeyondDeclaration &one : beyond) {
            if (!detail.empty()) {
                detail += "; ";
            }
            detail += std::format("{}: {}", one.cls, one.detail);
        }
        ctx->rtmDiags()
            ->of(core::error::RuntimeDiag::ImplBodyBeyondDeclaration)
            .commit(body->name(), uri, detail);
    }
    return !ctx->rtmDiags()->hasErrors();
}

GraphDraftGroup::GraphDraftGroup(
    const camel::core::context::context_ptr_t &context, const Program *base)
    : context_(context) {
    ASSERT(context_ != nullptr, "Graph draft group requires a valid context.");
    ASSERT(base != nullptr, "Graph draft group requires the program it is made over.");
    // The group holds its program in C++, not through a value the collector can reach, and a group
    // made while a program runs is reserved while `running_` is not zero -- which is the branch of
    // reserve() that does not root what it makes. So the holder roots it, through ProgramHold,
    // from the reservation itself: without this the graphs of the group are graphs the collector
    // never traces, and a safepoint that falls between the reservation and the bind into a
    // program the context knows leaves the old addresses of their static values in the slots
    // (--gc-check poison reports it as a use-after-safepoint; measured on the two `modules.nn`
    // large-bytecode cases, whose rule expansion runs a group per instantiated rule). The copy
    // from `base` happens with that root already taken: it binds graphs into the program.
    program_  = ProgramHold(*context_, context_->reserveProgram());
    *program_ = *base;
    // The group holds the base program's graphs: a rule body or a lifted function the transform
    // reads has direct calls written by name, and the group's program is the one a reader asks
    // for a graph it holds. It shares the load's immutable tables, exactly as a working copy
    // does, so those names resolve while the transform runs.
    camel::runtime::ProgramEnvTables(*program_).adoptEnvironmentTables(*base);
    camel::runtime::ProgramGraphHold(*program_).makeSatellite();
    // A copy does not carry that a commit recorded made graphs (`Program::operator=`), but a group
    // is made over the program an earlier transform of the same pass handed on -- the cut of a
    // lifted function, the transpose of a cut -- and the graphs that transform made (a rule's
    // instance among them) are still the pass's own edits one step later: the record is carried on,
    // and the graphs themselves keep the made flag they carry.
    if (camel::runtime::ProgramGraphHold(*base).hasMadeRecord()) {
        for (const GCGraph *graph : base->graphs()) {
            if (graph != nullptr && graph->madeByPass()) {
                camel::runtime::ProgramGraphHold(*program_).recordMadeCommit();
                break;
            }
        }
    }
}

GraphDraftGroup::GraphDraftGroup(
    const camel::core::context::context_ptr_t &context, const Function *base, const Program *owner)
    : context_(context) {
    ASSERT(context_ != nullptr, "Graph draft group requires a valid context.");
    ASSERT(base != nullptr, "Graph draft group requires the function value it is made over.");
    ProgramHold ownerHold(*context_, owner);
    program_ = ProgramHold(*context_, context_->reserveProgram());
    camel::runtime::ProgramGraphHold(*program_).holdClosureOf(*base);
    program_->setContext(context_->handle());
    // A group is made over the function value an earlier transform of the same pass handed on --
    // the cut of a lifted function, the transpose of a cut -- and the graphs a commit made carry
    // the record on themselves (`GCGraph::madeByPass`). A value carries no program record of its
    // own, so the group carries the record when one of the closure's graphs is a graph a commit
    // made: the graphs stay the pass's own edits one step later, as they did when the group
    // copied the record off the base program.
    for (GCGraph *graph : collectReachableGraphs(*base, ownerHold.get())) {
        if (graph != nullptr && graph->madeByPass()) {
            camel::runtime::ProgramGraphHold(*program_).recordMadeCommit();
            break;
        }
    }
}

GraphDraftGroup::~GraphDraftGroup() = default;

GraphId
GraphDraftGroup::reserve(std::string mangledName, std::string name, bool nameComesFromSource) {
    const GraphId id    = context_->graphIds().allocate();
    auto member         = std::make_unique<Member>();
    member->transaction = GraphTransaction::open(id);
    member->transaction->edit().setProgram(program_.get());
    // A reserved graph has no source graph to inherit the fact from (`sourceGraph` below is null),
    // so the caller says it here: true when the name traces to a source spelling, false when the
    // code it stands for was named by the compiler.
    member->transaction->edit().setNameComesFromSource(nameComesFromSource);
    member->identity = RuntimeDraftIdentity{
        .sourceGraph = nullptr,
        .mangledName = std::move(mangledName),
        .name        = std::move(name),
    };
    members_.emplace(id, std::move(member));
    order_.push_back(id);
    return id;
}

GraphId GraphDraftGroup::openVersion(const GCGraph &graph) {
    const GraphId id    = context_->graphIds().allocate();
    auto member         = std::make_unique<Member>();
    member->transaction = GraphTransaction::decode(*program_, &graph);
    member->transaction->edit().setId(id);
    member->transaction->edit().setProgram(program_.get());
    // The version stands for the graph: its static values are the graph's, so the static data type
    // is derived from the graph and the graph itself is named for diagnostics and versioning.
    member->identity = RuntimeDraftIdentity{
        .sourceGraph = const_cast<GCGraph *>(&graph),
        .mangledName = std::string(graph.mangledName()),
        .name        = std::string(graph.name()),
    };
    members_.emplace(id, std::move(member));
    order_.push_back(id);
    return id;
}

GraphTransaction &GraphDraftGroup::transaction(GraphId id) { return *member(id).transaction; }

void GraphDraftGroup::define(GraphId id, std::unique_ptr<GraphTransaction> transaction) {
    ASSERT(transaction != nullptr, "Graph draft group member transaction cannot be null.");
    auto &draft = transaction->edit();
    draft.setId(id);
    draft.setProgram(program_.get());
    member(id).transaction = std::move(transaction);
}

gc_node_ref_t GraphDraftGroup::materializeFunctionValue(
    GraphId owner, GraphId graph, camel::core::type::FunctionType *type,
    const camel::core::type::TupleType *closureType) {
    ASSERT(
        members_.find(owner) != members_.end(),
        "Graph draft group does not contain the member the function value is placed in.");
    // The value names a member of the group: a graph the group does not build is not a graph
    // that exists to hold yet.
    (void)member(graph);
    GraphDraft &draft        = member(owner).transaction->edit();
    const gc_node_ref_t node = draft.materializeStaticValue(NullSlot, type);
    pendingFunctions_.push_back(
        PendingFunction{owner, graph, draft.staticSlots().size() - 1, closureType});
    return node;
}

void GraphDraftGroup::adopt(const Program &program) {
    // The graphs adopted here are the ones the transformation asked for on the way (a rule's
    // instance, a nested cut): the group made them, and its program records them as made, so the
    // pass boundary does not read them as graphs the pass was handed.
    for (GCGraph *graph : program.graphs()) {
        if (program.owns(graph->id())) {
            camel::runtime::ProgramGraphHold(*program_).bindTakenIfMissing(graph, true);
        }
    }
}

void GraphDraftGroup::encode() {
    ASSERT(!encoded_, "Graph draft group was already encoded.");
    // The graphs the members' pending function values will name, by the member whose slot holds
    // each. The value is not in its slot until the graphs exist, so the draft's bytes, its
    // reference table and its subgraphs take these from the group: a draft sized without them
    // would be built for fewer references than encode() writes into it.
    std::unordered_map<GraphId, std::vector<PendingStaticGraphRef>> pendingRefs;
    for (const PendingFunction &pending : pendingFunctions_) {
        pendingRefs[pending.owner].push_back(PendingStaticGraphRef{pending.slot, pending.member});
    }
    for (auto &[owner, refs] : pendingRefs) {
        std::sort(
            refs.begin(),
            refs.end(),
            [](const PendingStaticGraphRef &a, const PendingStaticGraphRef &b) {
                return a.slot < b.slot;
            });
    }
    static const std::vector<PendingStaticGraphRef> kNoPendingRefs;
    const auto pendingOf = [&](GraphId id) -> const std::vector<PendingStaticGraphRef> & {
        const auto found = pendingRefs.find(id);
        return found != pendingRefs.end() ? found->second : kNoPendingRefs;
    };
    std::unordered_map<GraphId, size_t> bytes;
    try {
        for (GraphId id : order_) {
            Member &m   = member(id);
            auto &graph = m.transaction->edit();
            // The closing a commit gives a draft before it encodes it, the same one a session
            // commit runs (`closeDraftAtCommit`): a member can be a version of a graph an inline or
            // a clone of a builder-made graph carried in -- an order-only gate, an order edge whose
            // ends are in different control regions -- and the encoder refuses a gate nothing waits
            // on.
            (void)closeDraftAtCommit(graph, true);
            bytes.emplace(
                id,
                draftGraphBytesWithPending(context_, *m.transaction, nullptr, pendingOf(id)));
            m.encoded = allocateGraph(context_, m.identity, *m.transaction, bytes.at(id));
        }
    } catch (...) {
        // The memory allocated for the members so far is the group's, and no graph was built in
        // any of it: the group gives it back.
        for (GraphId id : order_) {
            if (member(id).encoded != nullptr) {
                GCGraphBuildAccess::discard(member(id).encoded, false);
                member(id).encoded = nullptr;
            }
        }
        throw;
    }
    // The members form a program with the graphs of the one the group is made over. Their graphs
    // are built in memory the group owns: the encoder resolves a reference to a member through
    // `freshVersions` (id -> the member's graph) and the group's program, which holds the base's
    // graphs. No member is bound into the program until every member is built.
    std::unordered_map<GraphId, GCGraph *> freshVersions;
    freshVersions.reserve(order_.size());
    for (GraphId id : order_) {
        freshVersions.emplace(id, member(id).encoded);
    }
    // A member's function value takes the graph it holds now that the graph exists. The slot
    // stays Null until here: the static-reference walks, the bytes of a draft and the draft's
    // relocation all ran before this point and skipped it; the walks above counted the graph
    // through pendingRefs, where the value now stands.
    for (const PendingFunction &pending : pendingFunctions_) {
        // A constant of the graph's pool: the group's program is held by `program_` and the value
        // takes no hold of its own. The group's root holds every member graph, so a member graph
        // is taken in with the root table the group's program records for its root.
        GCGraph *held = member(pending.member).encoded;
        // The value over a member names the table of the group that made the member. The member
        // graph's record is made once, after every member is bound into the program; until then
        // the group's root table is the table the value carries.
        const EnvTable *table = program_->rootTable();
        auto *function =
            ::Function::createConstant(held, pending.closureType, mm::autoSpace(), table);
        member(pending.owner).transaction->edit().setStaticSlot(pending.slot, toSlot(function));
    }
    // The group's memory is its own until each member is bound: the member whose encode was
    // refused was given back by the encoder, the members not encoded yet are blocks, and the ones
    // already built are given back here.
    size_t next = 0;
    try {
        for (; next < order_.size(); ++next) {
            const GraphId id = order_[next];
            const Member &m  = member(id);
            encodeDraftGraph(
                context_,
                m.identity,
                *m.transaction,
                program_.get(),
                member(id).encoded,
                bytes.at(id),
                false,
                pendingOf(id),
                nullptr,
                &freshVersions);
        }
    } catch (...) {
        for (size_t i = 0; i < order_.size(); ++i) {
            if (i == next) {
                // The encoder's own guard gave the failed member back.
                member(order_[i]).encoded = nullptr;
                continue;
            }
            GCGraphBuildAccess::discard(member(order_[i]).encoded, i < next);
            member(order_[i]).encoded = nullptr;
        }
        throw;
    }
    // Each member graph a group makes is taken into the group's program here. It is no entry of
    // a module table: a generated graph reads its names in the table of the group that made it,
    // never in a table borrowed from a callee, and that table is the group program's root table
    // (`enclosingTable`); no per-graph record is kept.
    for (GraphId id : order_) {
        camel::runtime::ProgramGraphHold(*program_).bindOwn(id, member(id).encoded);
    }
    if (!order_.empty()) {
        program_->setRoot(member(order_.front()).encoded);
    }
    for (GraphId id : order_) {
        camel::runtime::validateGraphForEdit(
            *program_,
            member(id).encoded,
            camel::runtime::GraphValidationTier::Values);
    }
    for (GraphId id : order_) {
        camel::runtime::validateGraphForEdit(
            *program_,
            member(id).encoded,
            camel::runtime::GraphValidationTier::Structure);
    }
    // The third promise, asked of every graph a commit encodes (the session commit asks it beside
    // the two above, and the two above are asked here for the same reason): a graph's ports are
    // the parameters its own signature declares. A graph a transform builds is published by this
    // encode and by no session commit, so a specialization the transform made with a port list
    // one entry short of the signature it publishes would reach a caller with nothing having
    // asked. The state is the one the calls check two lines up asks it in (`graph_build.h`'s
    // default), which is also the state this question is independent of: `checkPortTypes` reads
    // the port nodes against the signature, and only the writing and cycle checks of the same
    // walk read the state.
    for (GraphId id : order_) {
        camel::runtime::validateGraphForEdit(
            *program_,
            member(id).encoded,
            camel::runtime::GraphValidationTier::Whole);
    }
    // The commit checks of a session commit (effect and order, `commitViolation`), asked of a group
    // the same way: every graph of a group is one the program has never held, so every node in it
    // is one this edit made and the whole graph is what the two questions answer for. A graph a
    // transform builds is published through here, and a transform that built a body reaching past
    // its own type, or two conflicting accesses nothing orders, would otherwise be published
    // without a question. Asked where a session asks its own (`draftDeliveryCheckEnabled`: on in a
    // debug build, and in a test that asks for it).
    if (draftDeliveryCheckEnabled()) {
        // The same sharing as the session commit above: every graph of the group is published by
        // this one commit, so one walk answers all of them (none when the group holds one graph).
        std::optional<CommitCheckWalks> sharedWalks;
        const camel::runtime::ResourceOwner programOwner =
            camel::runtime::frozenResourceOwner(*program_);
        if (order_.size() > 1) {
            sharedWalks.emplace(programOwner);
        }
        for (GraphId id : order_) {
            const GCGraph &graph = *member(id).encoded;
            std::vector<gc_node_ref_t> made;
            for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
                if (graph.node(ref) != nullptr) {
                    made.push_back(ref);
                }
            }
            if (const auto violation = commitViolation(
                    programOwner,
                    graph,
                    made,
                    {},
                    nullptr,
                    nullptr,
                    true,
                    true,
                    nullptr,
                    0,
                    sharedWalks ? &*sharedWalks : nullptr)) {
                throw GraphCommitRefused(*violation);
            }
        }
    }
    // The group's graphs are published: a count a member draft still holds is for a static slot
    // the graph did not take as the draft had it (a value cloned into it, a dead slot), and the
    // draft gives it back as it is done (`GraphDraft::holdsStaticSlotCounts`).
    for (GraphId id : order_) {
        member(id).transaction->edit().releaseStaticSlotCounts();
    }
    encoded_ = true;
    // The group's program is finished and read-only now, and the facts store resolves facts about
    // the graphs a transform built in it through this program. It is not committed: this is the
    // facts-only visibility, not `programOf`.
    camel::core::context::ContextRuntimeFacts(*context_).noteFactsRuntimeProgram(program_.get());
}

GCGraph *GraphDraftGroup::encoded(GraphId id) const {
    auto it = members_.find(id);
    ASSERT(it != members_.end(), "Graph draft group does not contain the requested graph.");
    ASSERT(encoded_, "Graph draft group was not encoded yet.");
    return it->second->encoded;
}

GraphDraftGroup::Member &GraphDraftGroup::member(GraphId id) {
    auto it = members_.find(id);
    ASSERT(it != members_.end(), "Graph draft group does not contain the requested graph.");
    return *it->second;
}

const GraphDraftGroup::Member &GraphDraftGroup::member(GraphId id) const {
    auto it = members_.find(id);
    ASSERT(it != members_.end(), "Graph draft group does not contain the requested graph.");
    return *it->second;
}

} // namespace camel::runtime
