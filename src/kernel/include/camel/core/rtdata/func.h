// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/composite/tuple.h"
#include "tuple.h"

#include <new>
#include <source_location>

#include "camel/core/graph_id.h"

namespace camel::runtime {
class GCGraph;
class Program;
class EnvTable;
} // namespace camel::runtime

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

class Function : public rtdata::Object {
  public:
    Function(const Function &)            = delete;
    Function &operator=(const Function &) = delete;

    /// A function value of the graph `graph` of `program` with an empty closure of the layout
    /// `tupleType`.
    static Function *create(
        const camel::runtime::Program *program, camel::runtime::GraphId graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable = nullptr);

    /// The function factory with the caller's site for the function and its inline closure.
    static Function *createAt(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GraphId graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable = nullptr);

    /// The graph the function value is of: the version `program()` holds of the graph
    /// `graphId()`. Two function values are of the same graph when their ids are equal.
    camel::runtime::GCGraph *graph() const;
    camel::runtime::GraphId graphId() const { return graphId_; }
    const camel::runtime::Program *program() const { return program_; }
    /// The environment table of the module the function belongs to: the table a by-name callee
    /// of its graph resolves in. A value made before the load attached its tables finds the
    /// table through the program it names.
    const camel::runtime::EnvTable *envTable() const;
    /// Makes the function value one of the graph `graph` of `program`.
    void rebind(const camel::runtime::Program *program, camel::runtime::GraphId graph);
    Tuple *tuple() { return closure_; }
    const Tuple *tuple() const { return closure_; }

    // Resolve the closure tuple layout from the active graph carrier.
    const type::TupleType *tupleType() const;

    /// The closure layout this function was created with. Unlike tupleType() it does not
    /// require the graph to be bound in the program: a draft group reserves a graph id and
    /// binds it when it encodes the group, while a function value it puts in a static slot
    /// already names that id (runtime/draft_session.cpp collects those references before the
    /// bind). A live function has both; only the encoder is between the two.
    const type::TupleType *closureType() const { return tupleType_; }

    virtual bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override {
        if (this == other)
            return true;
        if (!isOfSameCls(this, other))
            return false;

        const Function *fnOther = reinterpret_cast<const Function *>(other);

        if (graphId_ != fnOther->graphId_)
            return false;

        const type::TupleType *tupleTypePtr = tupleType();
        if (!closure_ && !fnOther->closure_)
            return true;
        if (!closure_ || !fnOther->closure_)
            return false;

        return closure_->equals(fnOther->closure_, tupleTypePtr, deep);
    }

    virtual rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const type::Type *type,
        bool deep = false) const override;

    /// The bytes this value was allocated with: the class, the closure tuple header and the
    /// capture slots kept inline after it.
    size_t allocatedSize() const noexcept {
        return sizeof(Function) + Tuple::allocSize(closure_ ? closure_->size() : 0);
    }

    virtual void print(std::ostream &os, const type::Type *type) const override;

    virtual void
    updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    virtual void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    Function(
        const camel::runtime::Program *program, camel::runtime::GraphId graph,
        const type::TupleType *tupleType, const camel::runtime::EnvTable *envTable = nullptr,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::Function, static_cast<uint32_t>(sizeof(Function)),
              source),
          program_(program), graphId_(graph), closure_(nullptr), tupleType_(tupleType),
          envTable_(envTable) {}

    // program-holder-exempt: heap-self-tracking -- Function is a heap object, and its updateRefs
    // relocates program_ like the rest of what the value keeps (func.cpp).
    const camel::runtime::Program *program_;
    camel::runtime::GraphId graphId_;
    Tuple *closure_;
    const type::TupleType *tupleType_         = nullptr;
    const camel::runtime::EnvTable *envTable_ = nullptr;
};

// The inline closure starts after the function fields and must be aligned as a Tuple. Adding a
// field of another alignment would break the placement-new in Function::create and clone.
static_assert(
    sizeof(Function) % alignof(Tuple) == 0,
    "a function value's inline closure starts at a Tuple-aligned offset");
