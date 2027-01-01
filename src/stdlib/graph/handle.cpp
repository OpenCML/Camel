// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "handle.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/held_program.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/stable.h"
#include "camel/core/type/text.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_fwd.h"
#include "camel/utils/assert.h"

#include <mutex>
#include <ostream>

namespace camel::graphmod {
namespace err = camel::core::error;

using namespace camel::core::type;
namespace sem = camel::core::sem;
using camel::runtime::GCGraph;
using camel::runtime::GraphId;
using camel::runtime::Program;

Handle::Handle(
    HandleKind kind, const ::Function *function, const Program *closure,
    const camel::runtime::GraphTransaction *transaction, rtdata::Object *draft,
    const GCGraph *published, GraphId graph, uint32_t index, type::Type *typeRef)
    : Object(camel::core::rtdata::ValueKind::GraphHandle, static_cast<uint32_t>(sizeof(Handle))),
      kind_(kind), function_(function), closure_(closure), transaction_(transaction), draft_(draft),
      published_(published), graph_(graph), index_(index), typeRef_(typeRef) {
    // A handle of a published closure is a value holding a graph: it pins the closure it names as
    // an explicit root, and lets go in `finalize`. A handle that names a draft takes none of its
    // own: the session holds the Program it was opened on, and the handle holds the value that
    // carries the session (`draft`, below).
    if (transaction == nullptr) {
        rtdata::pinHeldProgram(closure);
    }
    if (function != nullptr) {
        const_cast<::Function *>(function)->retainCount();
    }
    if (draft != nullptr) {
        draft->retainCount();
    }
}

namespace {
/// The intern key that tells a draft from the graph it behaves as: a draft is the `Graph` handle
/// kind, so only the key of the table entry and the type argument tell the two apart.
constexpr uintptr_t kDraftKeyWord = 0x4452u; // "DR"

/// Whether a type is one the compiler is still binding -- a type variable of a generic function, or
/// the argument of an enum instance its value does not determine. A draft's type argument is one of
/// these on the declaration side (`commit(d: Draft<F>)`), and it takes the type the argument has;
/// once it is a function type on both sides, the two have to be the same one.
bool binding(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    const auto code = type->code();
    return code == TypeCode::TypeVar || code == TypeCode::EnumHole;
}
} // namespace

const char *handleKindName(HandleKind kind) {
    switch (kind) {
    case HandleKind::Program:
        return "Program";
    case HandleKind::Graph:
        return "Graph";
    case HandleKind::Node:
        return "Node";
    case HandleKind::Region:
        return "Region";
    case HandleKind::TypeRef:
        return "TypeRef";
    case HandleKind::Op:
        return "Op";
    case HandleKind::Tag:
        return "Tag";
    }
    return "?";
}

// ---- the types ----

HandleType *HandleType::get(HandleKind kind) {
    constexpr size_t kKinds          = static_cast<size_t>(HandleKind::Tag) + 1;
    static HandleType *types[kKinds] = {};
    static std::once_flag once;
    std::call_once(once, [] {
        for (size_t i = 0; i < kKinds; ++i) {
            const auto k = static_cast<HandleKind>(i);
            const TypeCode code =
                registerOtherType(std::string("graph::") + handleKindName(k), TypeFlag::GC_Traced);
            // One object per handle kind, from the type table (see intern.h): the kind is what
            // `equals` compares, so it is what its entry is keyed by.
            const uintptr_t parts[1] = {i};
            types[i]                 = static_cast<HandleType *>(TypeTable::instance().internOther(
                code,
                std::span<const uintptr_t>(parts, 1),
                [&]() -> Type                 *{
                    void *mem = mm::permSpace().alloc(sizeof(HandleType), alignof(HandleType));
                    ASSERT(mem != nullptr, "Failed to allocate HandleType from permSpace");
                    return new (mem) HandleType(code, k, nullptr);
                }));
        }
    });
    return types[static_cast<size_t>(kind)];
}

HandleType *HandleType::ofValueType(Type *valueType) {
    HandleType *bare = get(HandleKind::Node);
    if (valueType == nullptr) {
        return bare;
    }
    // A node whose value type is itself a node is that node: `a: Node` says the parameter is a node
    // whose value type the declaration does not state, not that the value it stands for is a node
    // of unspecified type (docs/reference/graph.cn.md 3). The reading is the same one a node's own
    // type has everywhere else, so `Node<Node<int>>` is `Node<int>` and `Node<Node>` is `Node`.
    if (is(valueType, HandleKind::Node)) {
        return static_cast<HandleType *>(valueType);
    }
    // One object per value type, from the type table (see intern.h): `equals` compares the value
    // types, so the value type enters by canonical id and `Node<int>` is one type wherever it is
    // written, instead of one per value-type object.
    const uintptr_t parts[1] = {typeKeyWord(TypeTable::instance().canonical(valueType))};
    return static_cast<HandleType *>(TypeTable::instance().internOther(
        bare->code(),
        std::span<const uintptr_t>(parts, 1),
        [&]() -> Type * {
            void *mem = mm::permSpace().alloc(sizeof(HandleType), alignof(HandleType));
            ASSERT(mem != nullptr, "Failed to allocate HandleType from permSpace");
            return new (mem) HandleType(bare->code(), HandleKind::Node, valueType);
        }));
}

bool HandleType::is(const Type *type, HandleKind kind) {
    return type != nullptr && type->code() == get(kind)->code();
}

HandleType *HandleType::ofDraft(Type *functionType) {
    const HandleType *graph = get(HandleKind::Graph);
    // One object per function type, from the type table, keyed by the canonical id of the type: a
    // draft of `(x: int) => int` is one type wherever it is written, and `Draft<A>` and `Draft<B>`
    // are two, so committing one to the other is the type error it should be.
    if (functionType == nullptr) {
        const uintptr_t bare[2] = {static_cast<uintptr_t>(HandleKind::Graph), kDraftKeyWord};
        return static_cast<HandleType *>(TypeTable::instance().internOther(
            graph->code(),
            std::span<const uintptr_t>(bare, 2),
            [&]() -> Type * {
                void *mem = mm::permSpace().alloc(sizeof(HandleType), alignof(HandleType));
                ASSERT(mem != nullptr, "Failed to allocate HandleType from permSpace");
                return new (mem) HandleType(graph->code(), HandleKind::Graph, nullptr, true);
            }));
    }
    // Effect qualifiers take no part in a function type's identity (design principles 7.2):
    // `(x: int) => int` and `(x: int) => int pure` are one type, so `Draft<A>` and `Draft<B>` are
    // one type too, and a draft opened on a `pure` function commits through a call that writes the
    // type without the qualifier. The key is the canonical id of the signature with its resource
    // clause left unwritten; the type the draft states is the one it was first asked for, since a
    // type has no identity but its structure (5.2), and the value's effects are read off the value.
    Type *draftKey = functionType;
    if (functionType->code() == TypeCode::Function) {
        auto *signature = static_cast<FunctionType *>(functionType);
        if (signature->resources().mode != sem::ResourceSignature::Mode::Generic) {
            draftKey = signature->withResources(sem::ResourceSignature{});
        }
    }
    const uintptr_t parts[3] = {
        static_cast<uintptr_t>(HandleKind::Graph),
        kDraftKeyWord,
        typeKeyWord(TypeTable::instance().canonical(draftKey))};
    return static_cast<HandleType *>(TypeTable::instance().internOther(
        graph->code(),
        std::span<const uintptr_t>(parts, 3),
        [&]() -> Type * {
            void *mem = mm::permSpace().alloc(sizeof(HandleType), alignof(HandleType));
            ASSERT(mem != nullptr, "Failed to allocate HandleType from permSpace");
            return new (mem) HandleType(graph->code(), HandleKind::Graph, functionType, true);
        }));
}

const HandleType *asHandleType(const Type *type, HandleKind kind) {
    return HandleType::is(type, kind) ? static_cast<const HandleType *>(type) : nullptr;
}

bool HandleType::isGraphHandle() const { return true; }

std::string HandleType::toString() const {
    Type *value = valueType();
    const std::string name = draft_ ? std::string("Draft") : std::string(handleKindName(kind_));
    return value == nullptr ? name : name + "<" + value->toString() + ">";
}

std::string HandleType::mangle() const {
    Type *value = valueType();
    const std::string name =
        draft_ ? std::string("graph.Draft") : std::string("graph.") + handleKindName(kind_);
    return value == nullptr ? name : name + "_" + value->mangle();
}

Type *HandleType::clone(bool deep) const {
    (void)deep;
    if (draft_) {
        return paramCount_ != 1 ? ofDraft(nullptr) : ofDraft(params_[0]);
    }
    if (paramCount_ != 1) {
        return get(kind_);
    }
    return ofValueType(params_[0]);
}

Type *HandleType::unify(Type *other) const {
    const auto *have = asHandleType(other, kind_);
    if (have == nullptr || have->draft_ != draft_) {
        return nullptr;
    }
    Type *mine   = valueType();
    Type *theirs = have->valueType();
    if (mine == nullptr) {
        return const_cast<HandleType *>(have);
    }
    if (theirs == nullptr) {
        return const_cast<HandleType *>(this);
    }
    if (draft_ && !binding(mine) && !binding(theirs)) {
        // A draft is committed as the function type it was opened on, and the commit answers with
        // that same type (design 6; `commit`'s own "the same type as the one that was opened"): the
        // two are one type, not two the one gives way to. A draft of `(x: int) => int` is not a
        // draft of `(x: float) => float`, however far one function type can stand for the other --
        // and a resource clause is part of that type too (design principles 7.2), so a draft of
        // `(x: int) => int pure` is not the draft of `(x: int) => int uses var console`.
        return mine->equals(theirs) ? const_cast<HandleType *>(this) : nullptr;
    }
    Type *united = mine->unify(theirs);
    if (united == nullptr) {
        return nullptr;
    }
    return draft_ ? ofDraft(united) : ofValueType(united);
}

bool HandleType::equals(Type *other) const {
    const auto *have = asHandleType(other, kind_);
    if (have == nullptr || have->draft_ != draft_) {
        return false;
    }
    Type *mine   = valueType();
    Type *theirs = have->valueType();
    if (mine == nullptr || theirs == nullptr) {
        return mine == theirs;
    }
    // The draft states the function type it commits, and a resource clause is part of that type
    // (design principles 7.2): `Draft<(x: int) => int>` and `Draft<(x: int) => int pure>` are two
    // types, so a draft of one is not the draft the other names. What still goes one way is
    // usability, which is `assignableFrom` below: a draft of a function that writes nothing is
    // taken where a draft of a function that may write is expected.
    return mine->equals(theirs);
}

CastSafety HandleType::castSafetyFrom(Type *source) const {
    const auto *have = asHandleType(source, kind_);
    if (have == nullptr) {
        return CastSafety::Forbidden;
    }
    // A handle type with a type argument stands for a particular one of the things of its kind --
    // `Node<int>` for a node of an int, `Draft<F>` for the draft of a function of type `F` -- so
    // the argument is compared for sameness and never for standing in: a draft of one function type
    // is not a draft of another, and a graph is not a draft (design 6; `commit` answers "the same
    // type as the one that was opened").
    if (draft_) {
        if (!have->draft_) {
            return CastSafety::Forbidden;
        }
        Type *mine   = valueType();
        Type *theirs = have->valueType();
        if (mine == nullptr || theirs == nullptr) {
            return mine == theirs ? CastSafety::Safe : CastSafety::Forbidden;
        }
        if (binding(mine) || binding(theirs)) {
            return CastSafety::Safe;
        }
        // What a cast into a draft position asks is whether the value can be used there, not
        // whether the two function types are one (the identity question is `equals` above): a
        // function that writes nothing is usable where the position allows writes, and one that
        // writes past what the position names is not (design principles 7.2).
        return mine->assignableFrom(theirs) ? CastSafety::Safe : CastSafety::Forbidden;
    }
    return CastSafety::Safe;
}

bool HandleType::assignableFrom(Type *source) const {
    const auto *have = asHandleType(source, kind_);
    if (have == nullptr) {
        return false;
    }
    // A draft is a graph -- the kernels take it as one -- but a graph is not a draft, and a draft
    // of one function type is not a draft of another: that is the type error committing the wrong
    // function type would otherwise not be. Two drafts are the same draft only when their function
    // types are the same type; before the compiler has bound a type variable there is nothing to
    // compare, and the algebra binds it.
    if (draft_) {
        if (!have->draft_) {
            return false;
        }
        Type *mine   = valueType();
        Type *theirs = have->valueType();
        if (mine == nullptr || theirs == nullptr) {
            return mine == theirs;
        }
        if (binding(mine) || binding(theirs)) {
            return true;
        }
        // The two payloads are compared the way a function type is compared with the type a
        // position expects of it, not by identity of the type object: the same function spelled
        // without the qualifier its type carries (`(x: int) => int` for a type that prints
        // `(x: int) => int pure`) is the same function, and the resources are compared by the rule
        // a signature's resources have everywhere (`sem::covers`, design principles 3.3: a target
        // that names no more resources takes a source that names fewer, and a source that names
        // more is refused). A draft of a function that reaches `console` is therefore not a draft
        // a pure position takes, and the declaration a commit answers for is asked about the
        // effects it names when the commit runs.
        return mine->assignableFrom(theirs);
    }
    // A node written without a value type is a node whose value type the program did not state: a
    // caller takes it where a value type is stated (`range::<int>(n)`), and a node whose value type
    // is stated is taken where none is.
    Type *mine   = valueType();
    Type *theirs = have->valueType();
    if (mine == nullptr || theirs == nullptr) {
        return true;
    }
    return mine->assignableFrom(theirs);
}

OtherType *HandleType::cloneWithParams(std::span<Type *const> params) const {
    if (draft_) {
        if (params.empty()) {
            return ofDraft(nullptr);
        }
        return params.size() == 1 ? ofDraft(params[0]) : nullptr;
    }
    if (kind_ != HandleKind::Node) {
        return params.empty() ? get(kind_) : nullptr;
    }
    if (params.empty()) {
        return get(kind_);
    }
    if (params.size() != 1) {
        return nullptr;
    }
    return ofValueType(params[0]);
}

Type *
HandleType::cloneWithArguments(std::span<const TypeArgument> arguments, std::string &error) const {
    if (draft_) {
        if (arguments.empty()) {
            return ofDraft(nullptr);
        }
        if (arguments.size() != 1 || arguments[0].type == nullptr) {
            error = "Draft takes one type argument: the type of the function it commits";
            return nullptr;
        }
        return ofDraft(arguments[0].type);
    }
    if (kind_ != HandleKind::Node) {
        if (!arguments.empty()) {
            error = std::string(handleKindName(kind_)) + " takes no type argument";
            return nullptr;
        }
        return get(kind_);
    }
    if (arguments.empty()) {
        return get(kind_);
    }
    if (arguments.size() != 1 || arguments[0].type == nullptr) {
        error = "Node takes one type argument: the type of the value the node stands for";
        return nullptr;
    }
    return ofValueType(arguments[0].type);
}

// ---- the object ----

Handle *Handle::createAt(
    const std::source_location &site, HandleKind kind, const ::Function *function,
    const Program *closure, GraphId graph, uint32_t index, Type *typeRef,
    mm::IAllocator &allocator) {
    // A handle that names a closure names a node that closure has. A node made in a draft is not
    // in the published graph yet, and a handle that claimed it would send every reader to a slot
    // the graph does not have -- so the mistake is refused here, where the handle is made, rather
    // than where somebody reads it.
    const GCGraph *published = closure != nullptr ? closure->graph(graph) : nullptr;
    if (kind == HandleKind::Node && closure != nullptr) {
        if (published == nullptr || !published->containsNodeRef(index)) {
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.handle",
                "the node is not in the closure's graph");
        }
    }
    return camel::rt::makeSizedAt<Handle>(
        site,
        sizeof(Handle),
        alignof(Handle),
        [&](void *mem) -> Handle * {
            return new (mem)
                Handle(kind, function, closure, nullptr, nullptr, published, graph, index, typeRef);
        },
        allocator);
}

Handle *Handle::create(
    HandleKind kind, const ::Function *function, const Program *closure, GraphId graph,
    uint32_t index, Type *typeRef, mm::IAllocator &allocator, const std::source_location &site) {
    return createAt(site, kind, function, closure, graph, index, typeRef, allocator);
}

Handle *Handle::createInTransactionAt(
    const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
    camel::runtime::gc_node_ref_t node, rtdata::Object *draft, mm::IAllocator &allocator) {
    // A node handle names the transaction, and the value that holds the session the transaction
    // belongs to: the draft is no argument of an edit, so the handle a node is read through is what
    // carries it.
    const auto &drafted = transaction.graph();
    return camel::rt::makeSizedAt<Handle>(
        site,
        sizeof(Handle),
        alignof(Handle),
        [&](void *mem) -> Handle * {
            return new (mem) Handle(
                HandleKind::Node,
                nullptr,
                nullptr,
                &transaction,
                draft,
                nullptr,
                drafted.id(),
                node,
                nullptr);
        },
        allocator);
}

Handle *Handle::createInTransaction(
    const camel::runtime::GraphTransaction &transaction, camel::runtime::gc_node_ref_t node,
    rtdata::Object *draft, mm::IAllocator &allocator, const std::source_location &site) {
    return createInTransactionAt(site, transaction, node, draft, allocator);
}

Handle *Handle::createDraftAt(
    const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
    rtdata::Object *draft, const Program *closure, GraphId graph, mm::IAllocator &allocator) {
    // The graph the draft is of, and the value that holds the session editing it: the one handle
    // that is `d`, and the only one that names the session a `commit` closes.
    return camel::rt::makeSizedAt<Handle>(
        site,
        sizeof(Handle),
        alignof(Handle),
        [&](void *mem) -> Handle * {
            return new (mem) Handle(
                HandleKind::Graph,
                nullptr,
                closure,
                &transaction,
                draft,
                closure != nullptr ? closure->graph(graph) : nullptr,
                graph,
                0,
                nullptr);
        },
        allocator);
}

Handle *Handle::createDraft(
    const camel::runtime::GraphTransaction &transaction, rtdata::Object *draft,
    const Program *closure, GraphId graph, mm::IAllocator &allocator,
    const std::source_location &site) {
    return createDraftAt(site, transaction, draft, closure, graph, allocator);
}

Handle *Handle::createRegionInTransactionAt(
    const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
    rtdata::Object *draft, uint32_t region, mm::IAllocator &allocator) {
    // A region of the draft is read through the draft: the record belongs to the transaction, and
    // the published graph has no row for a region an edit added. The draft is named for the same
    // reason a node handle names it -- it keeps the session alive while the handle is alive.
    const auto &drafted = transaction.graph();
    return camel::rt::makeSizedAt<Handle>(
        site,
        sizeof(Handle),
        alignof(Handle),
        [&](void *mem) -> Handle * {
            return new (mem) Handle(
                HandleKind::Region,
                nullptr,
                nullptr,
                &transaction,
                draft,
                nullptr,
                drafted.id(),
                region,
                nullptr);
        },
        allocator);
}

Handle *Handle::createRegionInTransaction(
    const camel::runtime::GraphTransaction &transaction, rtdata::Object *draft, uint32_t region,
    mm::IAllocator &allocator, const std::source_location &site) {
    return createRegionInTransactionAt(site, transaction, draft, region, allocator);
}

bool Handle::equals(const rtdata::Object *other, const Type *type, bool deep) const {
    (void)type;
    (void)deep;
    if (this == other) {
        return true;
    }
    if (!rtdata::isOfSameCls(this, other)) {
        return false;
    }
    const auto *that = static_cast<const Handle *>(other);
    // A type is its structure and nothing else (design principles 7.2): two handles of the same
    // structure name the same type, whatever names (dimensions, parameters) they were written with.
    const bool sameType =
        typeRef_ == that->typeRef_ ||
        (kind_ == HandleKind::TypeRef && type::sameCanonicalType(typeRef_, that->typeRef_));
    // Two handles of one function value name the same closure even when each graph query built
    // its own closure program; handles of a Program value or a draft name the same owner by the
    // closure program they share. A handle of a function value names the value itself, not a
    // program: two handles of one value compare equal through `function_`. A function value made
    // in one program is the same value of that program whatever graph version it names, so two
    // handles whose values were made in one program compare equal through the program that
    // attached the table's set (the program the value was made in), falling back to the program a
    // table-less value resolves to through its graph and the context the handle's closure carries.
    const auto programOf = [&](const ::Function *function,
                               const Program *closure) -> const Program * {
        if (function == nullptr) {
            return closure;
        }
        const camel::runtime::EnvTable *table = function->envTable();
        const auto *context = closure != nullptr ? closure->context().get() : nullptr;
        if (table != nullptr && context != nullptr) {
            if (const Program *owner =
                    camel::core::context::ContextRuntimeFacts(*context).programOfEnvTable(table);
                owner != nullptr) {
                return owner;
            }
        }
        if (function->graph() != nullptr && context != nullptr) {
            return camel::core::context::ContextRuntimeFacts(*context)
                .programOfRuntimeGraphForFacts(*function->graph(), table, false);
        }
        return nullptr;
    };
    const Program *leftProgram  = programOf(function_, closure_);
    const Program *rightProgram = programOf(that->function_, that->closure_);
    const bool sameOwner =
        closure_ == that->closure_ || (function_ != nullptr && function_ == that->function_) ||
        (leftProgram != nullptr && leftProgram == rightProgram) ||
        (leftProgram == nullptr && rightProgram == nullptr && function_ != nullptr &&
         that->function_ != nullptr && function_->graph() == that->function_->graph() &&
         function_->envTable() == that->function_->envTable());
    return kind_ == that->kind_ && sameOwner && transaction_ == that->transaction_ &&
           graph_ == that->graph_ && index_ == that->index_ && sameType;
}

rtdata::Object *Handle::clone(mm::IAllocator &allocator, const Type *type, bool deep) const {
    (void)type;
    (void)deep;
    if (draft_ != nullptr && kind_ == HandleKind::Graph) {
        return createDraft(*transaction_, draft_, closure_, graph_, allocator);
    }
    if (transaction_ != nullptr) {
        return createInTransaction(*transaction_, index_, draft_, allocator);
    }
    return create(kind_, function_, closure_, graph_, index_, typeRef_, allocator);
}

void Handle::print(std::ostream &os, const Type *type) const {
    (void)type;
    os << handleKindName(kind_) << '(' << toValue(graph_) << ", " << index_ << ')';
}

void Handle::updateRefs(const rtdata::Object::RefRelocator &relocate, const Type *type) {
    // The closure a handle was read from lives as long as the handle does. A handle the
    // collector reaches after the closure was freed (a dead one, not yet swept) names nothing.
    // The transaction a draft-backed handle names is borrowed, not owned: it is an ordinary C++
    // object outside the collector's graph, so it takes no part in tracing, and a handle that
    // outlives its session names nothing either. The value that holds the session is the one
    // exception: the handle of a draft is the only holder of it, so the collector moves it with
    // the handle. A function value is an ordinary heap object the handle keeps a count of.
    if (draft_ != nullptr) {
        draft_ = relocate(
            draft_,
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Handle",
                .slotName  = "draft",
            });
    }
    if (function_ != nullptr) {
        function_ = static_cast<const ::Function *>(relocate(
            const_cast<::Function *>(function_),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Handle",
                .slotName  = "function",
            }));
    }
    closure_ = rtdata::traceHeldProgram(
        closure_,
        relocate,
        rtdata::RefTraceInfo{
            .owner     = this,
            .ownerType = type,
            .slotType  = nullptr,
            .ownerKind = "Handle",
            .slotName  = "closure",
        });
}

void Handle::finalize() noexcept {
    // The explicit root a handle of a published closure took when it was made ends with the handle:
    // in count mode this is what lets the closure go once no other value names it, and in tracing
    // mode the closure was reached through the handle too, so the root ends with the same reach.
    if (transaction_ == nullptr) {
        rtdata::unpinHeldProgram(closure_);
    }
}

void Handle::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    // The function value and the draft value are the handle's to keep: the handle carries the
    // session through the draft, so one holder of each is given back here, whichever path ends the
    // handle (a release that reaches zero in count mode, or the sweep of a dead handle under the
    // collector). The last holder's release is what frees the session and the Program it holds.
    if (function_ != nullptr) {
        rtdata::dropCountedReference(const_cast<::Function *>(function_), queue);
    }
    if (draft_ != nullptr) {
        rtdata::dropCountedReference(draft_, queue);
    }
}

namespace {

/// The kind a handle type is, read off its registered name. The hook is registered once per kind,
/// so the expected kind is the one the description's name stands for.
void registerHandleStableTypes() {
    constexpr size_t kKinds = static_cast<size_t>(HandleKind::Tag) + 1;
    for (size_t i = 0; i < kKinds; ++i) {
        const HandleKind kind = static_cast<HandleKind>(i);
        const auto encode =
            [kind](const OtherType &type, std::string &payload, std::string &detail) {
                const auto *handle = static_cast<const HandleType *>(&type);
                if (handle->kind() != kind) {
                    detail = "the handle type does not carry the kind its name says";
                    return false;
                }
                payload.push_back(static_cast<char>(kind));
                payload.push_back(handle->draft() ? 1 : 0);
                if (handle->valueType() == nullptr) {
                    payload.push_back(0);
                    return true;
                }
                payload.push_back(1);
                return encodeStableType(handle->valueType(), payload, detail);
            };
        const auto decode = [kind](
                                std::string_view &in,
                                const StableTypeContext *context,
                                std::string &detail) -> Type * {
            if (in.size() < 3) {
                detail = "a handle type description ends before its kind and arguments";
                return nullptr;
            }
            const auto storedKind = static_cast<HandleKind>(static_cast<unsigned char>(in[0]));
            const bool draft      = in[1] != 0;
            const bool hasValue   = in[2] != 0;
            in.remove_prefix(3);
            if (storedKind != kind) {
                detail = "a handle type description names another handle kind";
                return nullptr;
            }
            Type *value = nullptr;
            if (hasValue) {
                if (!decodeStableType(in, value, detail, context) || value == nullptr) {
                    return nullptr;
                }
                std::string written;
                std::string why;
                if (!encodeStableType(value, written, why) || written != in) {
                    detail = "a handle type description has bytes after its value type";
                    return nullptr;
                }
                in = {};
            }
            if (draft) {
                if (value == nullptr || value->code() != TypeCode::Function) {
                    detail = "a draft handle type has no function type";
                    return nullptr;
                }
                return HandleType::ofDraft(value);
            }
            if (value != nullptr) {
                if (kind != HandleKind::Node) {
                    detail = "only a node handle type carries a value type";
                    return nullptr;
                }
                return HandleType::ofValueType(value);
            }
            return HandleType::get(kind);
        };
        registerStableOtherType(
            std::string("graph::") + handleKindName(kind),
            StableOtherTypeHooks(encode, decode));
    }
}

const bool kHandleStableTypesRegistered = [] {
    registerHandleStableTypes();
    return true;
}();

} // namespace

} // namespace camel::graphmod
