// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Rebuilding a graph under a type substitution (see retype.h).
 *
 * The rebuild rides on the decode/encode pair the runtime rewrites already use: `decode` copies
 * every column of a frozen graph into a draft, `encode` (through the session's commit) writes a
 * draft back as a new version, checking it with the same validators every commit runs. What this
 * file adds is the one thing neither knows: the types. They live in three places at once -- the
 * node records, the slot layouts (a node without a type of its own takes the slot's), and the
 * graph's own signature (function type, closure, and the form ports of its regions) -- and a
 * substitution that changed one of the three would leave the graph disagreeing with itself.
 */

#include "camel/runtime/retype.h"

#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace camel::runtime {

using namespace camel::core::type;

namespace {

FunctionType *rebuildFunctionType(FunctionType *func, const GraphTypeSubstitution &types) {
    std::vector<Type *> with(func->withTypesSpan().begin(), func->withTypesSpan().end());
    std::vector<Type *> norm(func->normTypesSpan().begin(), func->normTypesSpan().end());
    std::vector<bool> changedWith(with.size(), false);
    std::vector<bool> changedNorm(norm.size(), false);
    for (size_t i = 0; i < with.size(); ++i) {
        Type *mapped = types.apply(with[i]);
        changedWith[i] = mapped != with[i];
        with[i]        = mapped;
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        Type *mapped = types.apply(norm[i]);
        changedNorm[i] = mapped != norm[i];
        norm[i]        = mapped;
    }
    Type *exit       = func->hasExitType() ? func->exitType() : nullptr;
    Type *mappedExit = types.apply(exit);
    bool changed     = mappedExit != exit;
    for (bool one : changedWith) {
        changed = changed || one;
    }
    for (bool one : changedNorm) {
        changed = changed || one;
    }
    if (!changed) {
        return func;
    }

    const bool named = func->hasArgNames();
    FunctionTypeFactory factory;
    factory.setHasCompileInfo(named);
    factory.setResources(func->resources());
    for (size_t i = 0; i < with.size(); ++i) {
        const std::string name = named ? std::string(func->argNameAt(i)) : std::string();
        if (func->hasWithRest() && i + 1 == with.size()) {
            factory.addWithRest(name, with[i]);
        } else if (func->withIsConstasAt(i)) {
            factory.addWithConstasArg(name, with[i]);
        } else {
            factory
                .addWithArg(name, with[i], func->withIsVarAt(i), func->withNeedsCompileTimeAt(i));
        }
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        const std::string name = named ? std::string(func->argNameAt(with.size() + i))
                                       : std::string();
        if (func->hasRest() && i + 1 == norm.size()) {
            Type *pack = norm[i] != nullptr && norm[i]->code() == TypeCode::TypeVar ? norm[i]
                                                                                   : nullptr;
            factory.addRestArg(name, pack);
        } else if (func->normIsConstasAt(i)) {
            factory.addConstasArg(name, norm[i]);
        } else {
            factory.addNormArg(name, norm[i], func->normIsVarAt(i));
        }
    }
    factory.setExitType(mappedExit != nullptr ? mappedExit : Type::Void());
    return factory.build();
}

size_t inputCountOf(const GraphTransaction &transaction, gc_node_ref_t ref) {
    const auto &draft = transaction.graph();
    return draft.dataPortsOf(ref).size() +
           draft.view().predecessors(ref, camel::graph::EdgeKind::Order).size() +
           draft.view().predecessors(ref, camel::graph::EdgeKind::Sync).size();
}

} // namespace

GraphTypeSubstitution::GraphTypeSubstitution(std::initializer_list<Pair> pairs) : pairs_(pairs) {}

GraphTypeSubstitution::GraphTypeSubstitution(std::span<const Pair> pairs)
    : pairs_(pairs.begin(), pairs.end()) {}

void GraphTypeSubstitution::replace(TypeId from, TypeId to) {
    // `kNoTypeId` is what a type the table does not hold answers, so an entry naming it would name
    // every such type. That entry has to be kept by address instead (`replace(Type *, Type *)`).
    ASSERT(from != kNoTypeId, "A substitution cannot name a type by the id it does not have.");
    for (Pair &pair : pairs_) {
        if (pair.first == from) {
            pair.second = to;
            return;
        }
    }
    pairs_.emplace_back(from, to);
}

void GraphTypeSubstitution::replace(Type *from, Type *to) {
    ASSERT(from != nullptr && to != nullptr, "A type substitution needs two types.");
    // A type the table does not hold has no id (`kNoTypeId` answers for every one of them), so the
    // entry names the object: naming it by that sentinel would rewrite every un-interned type in
    // the program (retype.h).
    if (from->isInterned() && to->isInterned()) {
        replace(from->typeId(), to->typeId());
        return;
    }
    for (SameObjectPair &pair : sameObject_) {
        if (pair.first == from) {
            pair.second = to;
            return;
        }
    }
    sameObject_.emplace_back(from, to);
}

void GraphTypeSubstitution::replaceFamily(Type *from, Type *to) {
    ASSERT(from != nullptr && to != nullptr, "A type substitution needs two types.");
    ASSERT(from->code() == TypeCode::Function, "A family replacement starts from a function type.");
    for (SameObjectPair &pair : family_) {
        if (pair.first == from) {
            pair.second = to;
            return;
        }
    }
    family_.emplace_back(from, to);
}

Type *GraphTypeSubstitution::apply(Type *type) const {
    if (type == nullptr) {
        return type;
    }
    if (pairs_.empty() && sameObject_.empty() && family_.empty()) {
        return type;
    }
    // The object's own entry first: a type the table does not hold is told apart from its equals by
    // where it is, not by an id it does not have.
    for (const SameObjectPair &pair : sameObject_) {
        if (pair.first == type) {
            return pair.second;
        }
    }
    for (const Pair &pair : pairs_) {
        if (pair.first == type->typeId()) {
            Type *target = TypeTable::instance().get(pair.second);
            ASSERT(target != nullptr, "A type substitution names a type the table does not hold.");
            return target;
        }
    }
    if (type->code() == TypeCode::Function) {
        for (const SameObjectPair &pair : family_) {
            if (pair.first->code() == TypeCode::Function &&
                typeEqualsIgnoringResources(type, pair.first)) {
                return pair.second;
            }
        }
    }
    return applyComponents(type);
}

/// The type the table names for `type`, one level at a time: a composite whose components are all
/// unchanged is the object it was, so a substitution that names nothing leaves every type as it
/// found it (which is what makes a rebuild of nothing the same graph).
Type *GraphTypeSubstitution::applyComponents(Type *type) const {
    if (type->code() == EnumType::typeCode()) {
        auto *record = static_cast<EnumType *>(type);
        for (const SameObjectPair &pair : rebuilt_) {
            if (pair.first == type) {
                return pair.second;
            }
        }
        if (std::find(rebuilding_.begin(), rebuilding_.end(), type) != rebuilding_.end()) {
            return type;
        }
        std::vector<Type *> args(record->paramsSpan().begin(), record->paramsSpan().end());
        bool argsChanged = false;
        for (Type *&arg : args) {
            Type *mapped = apply(arg);
            argsChanged  = argsChanged || mapped != arg;
            arg          = mapped;
        }
        // The fields of an enum instance are its declaration's variants with the arguments put
        // in. A function type in one of them changes with the table exactly as one in a struct
        // field does; the rebuilt declaration keeps the name, parameters and module.
        bool fieldsChanged = false;
        std::vector<EnumVariant> variants;
        if (record->complete() && !record->pending()) {
            variants = record->variants();
            rebuilding_.push_back(type);
            for (EnumVariant &variant : variants) {
                for (Type *&field : variant.fieldTypes) {
                    Type *mapped  = apply(field);
                    fieldsChanged = fieldsChanged || mapped != field;
                    field         = mapped;
                }
            }
            rebuilding_.pop_back();
        }
        if (!argsChanged && !fieldsChanged) {
            return type;
        }
        if (fieldsChanged) {
            EnumDecl *decl = EnumDecl::create(
                record->decl()->name(),
                record->decl()->params(),
                record->decl()->module());
            decl->define(std::move(variants));
            Type *built = EnumType::get(decl, args);
            rebuilt_.emplace_back(type, built);
            return built;
        }
        return EnumType::get(record->decl(), args);
    }

    switch (type->code()) {
    case TypeCode::Tuple: {
        auto *tuple = static_cast<TupleType *>(type);
        std::vector<Type *> members(tuple->types().begin(), tuple->types().end());
        bool changed = false;
        for (Type *&member : members) {
            Type *mapped = apply(member);
            changed      = changed || mapped != member;
            member       = mapped;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isCell()) {
            return TupleType::cell(members.front());
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(members.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(members.front());
        }
        return TupleType::create(members);
    }
    case TypeCode::Array: {
        auto *array  = static_cast<ArrayType *>(type);
        Type *mapped = apply(array->elemType());
        if (mapped == array->elemType()) {
            return type;
        }
        if (array->openRank()) {
            return ArrayType::openRank(mapped, array->extents());
        }
        return ArrayType::create(mapped, array->extents(), array->packName());
    }
    case TypeCode::Stream: {
        auto *stream = static_cast<StreamType *>(type);
        Type *mapped = apply(stream->elemType());
        Type *terminal =
            stream->terminalType() != nullptr ? apply(stream->terminalType()) : nullptr;
        return mapped == stream->elemType() && terminal == stream->terminalType()
                   ? type
                   : StreamType::create(mapped, stream->resources(), terminal);
    }
    case TypeCode::Function:
        return rebuildFunctionType(static_cast<FunctionType *>(type), *this);
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        if (record->named()) {
            for (const SameObjectPair &pair : rebuilt_) {
                if (pair.first == type) {
                    return pair.second;
                }
            }
            if (std::find(rebuilding_.begin(), rebuilding_.end(), type) != rebuilding_.end()) {
                return type;
            }
            std::vector<Type *> args(record->typeArgs().begin(), record->typeArgs().end());
            bool argsChanged = false;
            for (Type *&arg : args) {
                Type *mapped = apply(arg);
                argsChanged  = argsChanged || mapped != arg;
                arg          = mapped;
            }
            // The fields belong to the declaration, but the instance's field types are those
            // declarations with the arguments put in; mapping them covers both a field written
            // as a function type and one that is a parameter's function type.
            std::vector<std::pair<std::string, Type *>> fields;
            fields.reserve(record->size());
            bool fieldsChanged = false;
            rebuilding_.push_back(type);
            for (size_t i = 0; i < record->size(); ++i) {
                Type *field   = record->typeAt(i);
                Type *mapped  = apply(field);
                fieldsChanged = fieldsChanged || mapped != field;
                fields.emplace_back(std::string(record->fieldName(i)), mapped);
            }
            rebuilding_.pop_back();
            if (!argsChanged && !fieldsChanged) {
                return type;
            }
            if (fieldsChanged) {
                StructDecl *decl = StructDecl::create(
                    record->decl()->name(),
                    record->decl()->params(),
                    record->decl()->module());
                decl->define(std::move(fields));
                Type *built = StructType::get(decl, args);
                rebuilt_.emplace_back(type, built);
                return built;
            }
            return StructType::get(record->decl(), args);
        }
        // An anonymous struct's fields are its components, in the same way a tuple's members
        // are: a table that changes one of them builds the same fields with the new type.
        StructTypeFactory fields;
        bool changed = false;
        for (size_t i = 0; i < record->size(); ++i) {
            Type *field  = record->typeAt(i);
            Type *mapped = apply(field);
            changed      = changed || mapped != field;
            fields.add(std::string(record->fieldName(i)), mapped);
        }
        return changed ? fields.build() : type;
    }
    default:
        // A primitive has no components; a named type that is not a struct or an enum (a module
        // type) has its identity in its declaration, so its components are not reachable from here
        // and the table has to name the type itself (retype.h).
        return type;
    }
}

GraphRetypeReport retypeDraft(
    GraphTransaction &transaction, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options) {
    auto &draft = transaction.edit();
    GraphRetypeReport report;
    if (types.empty() && !options.nodeType) {
        return report;
    }

    // 1. The nodes. A node's own type is what the record stores; a node without one takes the
    // type of the slot it reads, which the layout below carries.
    for (gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        if (!draft.alive(ref)) {
            continue;
        }
        const DraftNodeHeader *header = draft.header(ref);
        ASSERT(header != nullptr, "A live draft node has no header.");
        ++report.nodes;
        report.edges += inputCountOf(transaction, ref);
        Type *oldType = header->dataType;
        if (oldType == nullptr) {
            continue;
        }
        Type *mapped = types.apply(oldType);
        if (options.nodeType) {
            if (Type *own =
                    options.nodeType(transaction, ref, header->kind, oldType, mapped)) {
                mapped = own;
            }
        }
        if (mapped != oldType) {
            draft.setNodeDataType(ref, mapped);
            ++report.retypedNodes;
        }
    }

    // 2. The frame layout: every slot the graph has, including the reserved slot 0.
    if (draft.hasFrameLayout() && !draft.runtimeSlotTypes().empty()) {
        std::vector<Type *> slots(
            draft.runtimeSlotTypes().begin(), draft.runtimeSlotTypes().end());
        bool changed = false;
        for (Type *&slot : slots) {
            Type *mapped = types.apply(slot);
            if (mapped != slot) {
                slot     = mapped;
                changed  = true;
                ++report.retypedSlots;
            }
        }
        if (changed) {
            draft.setRuntimeSlotTypes(slots);
        }
    }

    // 3. The static area's layout. Its values are bit patterns for a type that is not an object,
    // so the layout can follow them; a value that *is* an object keeps its own type, and changing
    // the slot's would hand the collector and the encoder a value of a type it does not have.
    if (!draft.staticSlotTypes().empty()) {
        std::vector<Type *> slots(draft.staticSlotTypes().begin(), draft.staticSlotTypes().end());
        bool changed = false;
        for (size_t i = 0; i < slots.size(); ++i) {
            Type *mapped = types.apply(slots[i]);
            if (mapped == slots[i]) {
                continue;
            }
            if (slots[i]->isGCTraced()) {
                if (options.leaveStaticObjects) {
                    // The value keeps its class, so its declared type stays with it; the node that
                    // reads it is retyped all the same, and the rewrite that replaces that node is
                    // what reconciles the two.
                    ++report.leftStaticSlots;
                    continue;
                }
                const std::string graph = draft.baseGraph() != nullptr ? draft.baseGraph()->name()
                                                                      : std::string("<draft>");
                throw std::runtime_error(
                    std::format(
                        "Graph '{}' holds a static value of type '{}', which the rebuild would "
                        "have to retype: the value keeps its own object type. A caller that is "
                        "about to rewrite the node reading it may set "
                        "GraphRetypeOptions::leaveStaticObjects.",
                        graph,
                        slots[i]->toString()));
            }
            slots[i] = mapped;
            changed  = true;
            ++report.retypedStaticSlots;
        }
        if (changed) {
            draft.setStaticSlotTypes(slots);
        }
    }

    // 4. The graph's own types: the signature its values have, the closure it was captured with,
    // and the form ports of its regions (the arguments of a loop part).
    if (FunctionType *func = draft.funcType()) {
        // A graph is a function: its signature stays a function type. A substitution that names it
        // retypes what the signature mentions (one of its parameters, say), not the signature
        // itself, which is what a caller whose type is the substituted one needs.
        Type *mapped = options.leaveSignatures ? rebuildFunctionType(func, types)
                                               : types.apply(func);
        if (mapped != func) {
            draft.setFuncType(static_cast<FunctionType *>(mapped));
            report.signature = true;
        }
    }
    if (TupleType *closure = draft.closureType()) {
        Type *mapped = types.apply(closure);
        if (mapped != closure) {
            draft.setClosureType(static_cast<TupleType *>(mapped));
            report.closure = true;
        }
    }
    for (uint32_t region = 0; region < draft.regionCount(); ++region) {
        const FunctionType *params = draft.region(region).params;
        if (params == nullptr) {
            continue;
        }
        Type *mapped = types.apply(const_cast<FunctionType *>(params));
        if (mapped != params) {
            draft.setRegionParams(region, static_cast<const FunctionType *>(mapped));
            ++report.retypedRegions;
        }
    }
    return report;
}

GCGraph *retypeGraph(
    RuntimeGraphDraftSession &session, GCGraph *source, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options, GraphRetypeReport *report) {
    ASSERT(source != nullptr, "A graph rebuild needs a graph.");
    const GraphRetypeReport one = retypeDraft(session.edit(source), types, options);
    if (report != nullptr) {
        *report = one;
    }
    const Program *next = session.commit();
    return next->graph(source->id());
}

const Program *retypeProgram(
    RuntimeGraphDraftSession &session, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options, ProgramRetypeReport *report) {
    ProgramRetypeReport mine;
    const std::vector<GCGraph *> graphs = session.collectReachableRuntimeGraphs();
    mine.graphs                         = graphs.size();
    for (auto *graph : graphs) {
        const GraphRetypeReport one = retypeDraft(session.edit(graph), types, options);
        mine.retypedNodes += one.retypedNodes;
        mine.retypedStatic += one.retypedStaticSlots;
        mine.leftStatic += one.leftStaticSlots;
        if (one.changed()) {
            ++mine.rebuilt;
        }
    }
    mine.program = session.commit();
    if (report != nullptr) {
        *report = mine;
    }
    return mine.program;
}

} // namespace camel::runtime