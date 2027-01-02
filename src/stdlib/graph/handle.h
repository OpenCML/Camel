// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The types of the graph module and the handle object behind most of them.
 *
 * A Program is the runtime Program itself: an immutable snapshot, compared by identity. Every
 * other handle (a graph, a node, a region, a type, an operator, a tag, a transaction) is a
 * Handle: a kind and the numbers that name the thing inside one whole-program closure. A handle
 * of a function value carries that value and the closure program built from its graph and tables
 * (`ProgramGraphHold::holdClosureOf`), so reading through it always sees the closure it came from,
 * and two handles are equal when they name the same thing of the same value or closure.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/handle.h"
#include "camel/core/type/other.h"
#include "camel/runtime/node_ref.h"

#include <cstdint>
#include <source_location>
#include <string>

class Function;

namespace camel::runtime {
class Program;
class GCGraph;
class GraphTransaction;
} // namespace camel::runtime

namespace camel::graphmod {

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

enum class HandleKind : uint8_t { Program, Graph, Node, Region, TypeRef, Op, Tag };

/// The name the language knows the type by: `Program`, `Graph`, `Node`, ...
const char *handleKindName(HandleKind kind);

class HandleType final : public type::OtherType {
  public:
    static HandleType *get(HandleKind kind);
    /// `Node<T>`: a node of the graph whose value type is `T`. A node read in a program is a node
    /// without one (a bare `Node`), and a declaration that states the type of the value a node
    /// stands for -- a rule's or a fact's parameter (`v: T`) -- states this type (design principles
    /// 7.9).
    static HandleType *ofValueType(type::Type *valueType);
    /// `Draft<F>`: the draft an edit block opens on a function of type `F` (graph-editing design 5,
    /// 6). It is the `Graph` handle -- the same kind, so every query and edit kernel takes it as it
    /// takes a graph -- and `F` is what its commit hands back. A commit reads the function type off
    /// the draft it is given, which is why the type carries it: `commit(d: Draft<F>) => F!` names
    /// `F` nowhere but in the draft, and a draft committed to another function type is a type
    /// error.
    static HandleType *ofDraft(type::Type *functionType);
    static bool is(const type::Type *type, HandleKind kind);

    HandleKind kind() const { return kind_; }

    /// Whether this is a draft over the graphs of a function (`Draft<F>`), and not a graph.
    bool draft() const { return draft_; }

    /// The type of the value this node stands for, or nullptr when it is written without one.
    type::Type *valueType() const { return paramCount_ == 1 ? params_[0] : nullptr; }

    /// A handle is not the value it stands for: it determines no type parameter of a generic
    /// function (design principles 7.9).
    bool determinesTypeParameters() const override { return false; }

    /// Every handle kind of this module is a graph handle: one resource per value, read by a view
    /// or an edit block and good only while that block runs (docs/design/graph-editing/edit.cn.md
    /// 2).
    bool isGraphHandle() const override;

    /// A draft is the graph handle an edit block opens on a function and commits (`Draft<F>`):
    /// the one handle kind whose own fields (`d.exit`, `d.ports`) a program reads and writes.
    /// `Graph` is a graph handle and not a draft, and no other handle kind is either.
    bool isGraphDraft() const override { return draft_; }

    /// A node's argument is the type of the value it stands for, so the algebra reads it (design
    /// principles 7.9): `Node<T>` against `Node<int>` binds `T` to `int`. A draft's argument is the
    /// type of the function it commits, for the same reason: the algebra reads it off the parameter
    /// type, so a call names no type the draft already states. The other handle kinds take no
    /// argument.
    bool typeArguments() const override { return kind_ == HandleKind::Node || draft_; }

    std::string toString() const override;
    std::string mangle() const override;
    type::Type *clone(bool deep = false) const override;
    type::Type *unify(type::Type *other) const override;
    bool equals(type::Type *other) const override;
    type::CastSafety castSafetyFrom(type::Type *source) const override;
    bool assignableFrom(type::Type *source) const override;
    type::OtherType *cloneWithParams(std::span<type::Type *const> params) const override;
    type::Type *cloneWithArguments(
        std::span<const type::TypeArgument> arguments, std::string &error) const override;

  private:
    HandleType(type::TypeCode code, HandleKind kind, type::Type *valueType, bool draft = false)
        : OtherType(
              code, valueType == nullptr ? 0 : 1,
              valueType == nullptr ? nullptr
                                   : copyParams(std::span<type::Type *const>(&valueType, 1))),
          kind_(kind), draft_(draft) {}

    HandleKind kind_;
    bool draft_;
};

/// `type` as the handle type of `kind`, or nullptr when it is another type.
const HandleType *asHandleType(const type::Type *type, HandleKind kind);

class Handle final : public rtdata::Object {
  public:
    Handle(const Handle &)            = delete;
    Handle &operator=(const Handle &) = delete;

    /// A handle of `kind` into the closure `closure` of `function` (or of a Program value when
    /// `function` is null). `graph` and `index` name the thing: a graph (`graph`), a node
    /// (`graph`, `index`), an operator (`index` is its OperId), a type (`typeRef`). What a kind
    /// does not use is zero. The factory entry with the caller's site.
    static Handle *createAt(
        const std::source_location &site, HandleKind kind, const ::Function *function,
        const camel::runtime::Program *closure, camel::runtime::GraphId graph, uint32_t index,
        type::Type *typeRef, mm::IAllocator &allocator);
    static Handle *create(
        HandleKind kind, const ::Function *function, const camel::runtime::Program *closure,
        camel::runtime::GraphId graph, uint32_t index, type::Type *typeRef,
        mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A Node handle that names a node of the graph one transaction owns. The owner is named, so
    /// no draft is held that a transaction does not own: this is the only way to be in a draft.
    ///
    /// Ownership, tracing and identity, in that order:
    /// - **Who holds it.** `draft` is the value `open` answered -- the one that holds the session
    ///   the transaction belongs to -- and the handle holds it the way it holds the closure and
    ///   function value it was read from, so a handle keeps its session alive for as long as the
    ///   handle is alive. A node read through a draft therefore carries the draft, and an edit
    ///   reaches the session through the node it is given (design 15.2, 15.3: the draft is no
    ///   argument). The handle's holder count of `draft` is taken where the handle is made and
    ///   given back in `releaseReferences`.
    /// - **Tracing.** `updateRefs` traces the closure, the function value it was built from, and
    /// the
    ///   draft a handle names. A transaction itself is an ordinary C++ object outside the
    ///   collector's graph and takes no part in tracing. A handle of a published closure also pins
    ///   that closure as an explicit root when it is made (`ProgramGraphHold::pinHolder`): in count
    ///   mode, where a value is not traced, that root is what keeps the closure alive.
    /// - **Identity.** Two handles name the same node when they name the same owner — the same
    ///   transaction pointer, or the same function value / closure — and the same node in it.
    static Handle *createInTransactionAt(
        const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
        camel::runtime::gc_node_ref_t node, rtdata::Object *draft, mm::IAllocator &allocator);
    static Handle *createInTransaction(
        const camel::runtime::GraphTransaction &transaction, camel::runtime::gc_node_ref_t node,
        rtdata::Object *draft, mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A Graph handle naming a graph a transaction is editing: the draft, and the graph it is a
    /// draft of. `closure` is the closure program the transaction was opened on, and `draft` the
    /// value that holds the session (`TxnState`), which is what `commit` and `abort` are given. A
    /// handle that names a draft is the one thing `edit`'s `d` is (design 15.1): the root query
    /// reads it and every edit op reaches the transaction through the nodes it names.
    static Handle *createDraftAt(
        const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
        rtdata::Object *draft, const camel::runtime::Program *closure,
        camel::runtime::GraphId graph, mm::IAllocator &allocator);
    static Handle *createDraft(
        const camel::runtime::GraphTransaction &transaction, rtdata::Object *draft,
        const camel::runtime::Program *closure, camel::runtime::GraphId graph,
        mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A Region handle for a region of the graph a transaction is editing. The draft keeps the
    /// region table the published graph had and the records its edits add, and `region_of` on a
    /// node of the draft names one of them -- so the handle names the transaction the same way a
    /// node handle does, and `region_kind` reads the draft's record rather than the published
    /// graph's (a region `inline` made has no record there at all).
    static Handle *createRegionInTransactionAt(
        const std::source_location &site, const camel::runtime::GraphTransaction &transaction,
        rtdata::Object *draft, uint32_t region, mm::IAllocator &allocator);
    static Handle *createRegionInTransaction(
        const camel::runtime::GraphTransaction &transaction, rtdata::Object *draft, uint32_t region,
        mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    HandleKind kind() const { return kind_; }
    /// The function value whose graph and tables the handle reads, or null for a handle of a
    /// Program value or a draft.
    const ::Function *function() const { return function_; }
    /// The whole-program closure the handle reads: built from `function_` by
    /// `ProgramGraphHold::holdClosureOf` when the handle names a function value, or the closure
    /// program the read came from.
    const camel::runtime::Program *closure() const { return closure_; }
    /// The transaction this handle names a node of, or null for a handle of a published Program.
    const camel::runtime::GraphTransaction *transaction() const { return transaction_; }
    /// The transaction as the kernels write through it: a handle is the only way to reach a
    /// draft, and an edit is a write by construction.
    camel::runtime::GraphTransaction *mutableTransaction() const {
        return const_cast<camel::runtime::GraphTransaction *>(transaction_);
    }
    /// The value holding the session the transaction belongs to, on a handle that names a draft.
    rtdata::Object *draft() const { return draft_; }
    /// The graph this handle names of the closure it was read from, resolved when the handle was
    /// made: the closure is immutable, so the graph it held under the id then is the graph it holds
    /// now. A handle whose id names no graph of its closure answers null.
    const camel::runtime::GCGraph *publishedGraph() const { return published_; }
    camel::runtime::GraphId graph() const { return graph_; }
    uint32_t index() const { return index_; }
    type::Type *typeRef() const { return typeRef_; }

    bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override;
    rtdata::Object *
    clone(mm::IAllocator &allocator, const type::Type *type, bool deep = false) const override;
    void print(std::ostream &os, const type::Type *type) const override;

    void updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    /// Gives back the explicit closure root a handle of a published closure took when it was made
    /// (`ProgramGraphHold::unpinHolder`). The collector calls this once for a swept handle and a
    /// release that reaches zero once for the last holder; the flag `finalizeOnce` keeps the two
    /// from giving the same root back twice.
    void finalize() noexcept override;
    /// Gives back the holder's count of the function value and of the draft value a handle names;
    /// the session lives as long as some handle holds the value that carries it.
    void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    /// Defined in handle.cpp: pinning the explicit root needs the Program complete, and this
    /// header names it by a forward declaration only.
    Handle(
        HandleKind kind, const ::Function *function, const camel::runtime::Program *closure,
        const camel::runtime::GraphTransaction *transaction, rtdata::Object *draft,
        const camel::runtime::GCGraph *published, camel::runtime::GraphId graph, uint32_t index,
        type::Type *typeRef);

    HandleKind kind_;
    // program-holder-exempt: heap-self-tracking -- Handle is a heap object, and its updateRefs
    // relocates the closure program and the function value it was read from (handle.cpp); a handle
    // of a published closure pins that closure as an explicit root in its constructor (see class
    // comment).
    /// The function value a handle reads, or null for a Program value or a draft.
    const ::Function *function_;
    // program-holder-exempt: heap-self-tracking -- Handle is a heap object, and its updateRefs
    // relocates the closure program it reads (handle.cpp); a handle of a published closure pins
    // that closure as an explicit root in its constructor (see class comment).
    /// The whole-program closure the handle reads.
    const camel::runtime::Program *closure_;
    const camel::runtime::GraphTransaction *transaction_;
    /// The value that holds the session a draft handle names, or null: a handle of a published
    /// Program and a node of a draft hold nothing of the session, which lives as long as the
    /// resource `open` made.
    rtdata::Object *draft_;
    /// The graph `graph_` names in `closure_`, read once where the handle is made. A graph lives in
    /// the graph space and is not moved, so a reader of a published graph holds the graph itself.
    const camel::runtime::GCGraph *published_;
    camel::runtime::GraphId graph_;
    uint32_t index_;
    type::Type *typeRef_;
};

/// A graph handle held by a C++ owner: the maker's one reference is adopted here and comes back
/// when this leaves scope. Reading the value out of a counted slot adds a count first (that is the
/// owner's reference to adopt); passing the handle on as a call argument borrows it, the callee
/// takes its own reference.
class HandleRef final : public camel::rt::heap::ValueHandle {
  public:
    HandleRef() noexcept = default;
    explicit HandleRef(Handle *handle) noexcept : camel::rt::heap::ValueHandle(handle) {}

    Handle *get() const noexcept { return static_cast<Handle *>(object()); }
    Handle *operator->() const noexcept { return get(); }
};

} // namespace camel::graphmod
