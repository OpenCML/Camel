// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/composite/tuple.h"
#include "tuple.h"

#include <cstdint>
#include <new>
#include <source_location>
#include <span>

#include "camel/core/graph_id.h"

namespace camel::runtime {
class GCGraph;
class Program;
class EnvTable;
} // namespace camel::runtime

namespace camel::core::context {
class Context;
}

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

class Function;

/// The target of a function value: the graph the value names, or a native function entry.
/// The graph arm reserves the program/graph identity a graph value needs while Program and
/// GraphId are still the representation; a later graph-holding target can use the same arm.
enum class FunctionTargetKind : uint8_t {
    Graph,
    Native,
};

struct GraphFunctionTarget {
    const camel::runtime::Program *program   = nullptr;
    camel::runtime::GraphId graphId          = camel::runtime::GraphId::Invalid;
    const camel::runtime::EnvTable *envTable = nullptr;
};

/// The slot-interface entry of a native function target. Arguments are borrowed, the result is
/// owned, and faults propagate through the ordinary runtime fault path. `depth` is the generated
/// call depth; a call site without a generated depth passes zero.
using NativeFunctionEntry = slot_t (*)(
    const Function *self, std::span<const slot_t> normal, std::span<const slot_t> with,
    uint32_t depth, camel::core::context::Context &context);

struct NativeFunctionTarget {
    NativeFunctionEntry entry                = nullptr;
    uint32_t normalCount                     = 0;
    uint32_t withCount                       = 0;
    const camel::runtime::EnvTable *envTable = nullptr;
};

struct FunctionTarget {
    FunctionTargetKind kind = FunctionTargetKind::Graph;
    GraphFunctionTarget graph;
    NativeFunctionTarget native;
};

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

    /// A native function value: its target is the slot-interface entry, with its own argument
    /// counts. A native value has no program or graph to name, so neither is required or checked.
    static Function *createNative(
        const NativeFunctionTarget &target, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator);

    FunctionTargetKind targetKind() const { return target_->kind; }
    const FunctionTarget &target() const { return *target_; }

    /// The graph the function value is of: the version `program()` holds of the graph
    /// `graphId()`. A native function value names no graph.
    camel::runtime::GCGraph *graph() const;
    camel::runtime::GraphId graphId() const {
        return target_->kind == FunctionTargetKind::Graph ? target_->graph.graphId
                                                          : camel::runtime::GraphId::Invalid;
    }
    const camel::runtime::Program *program() const {
        return target_->kind == FunctionTargetKind::Graph ? target_->graph.program : nullptr;
    }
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

        if (target_->kind != fnOther->target_->kind) {
            return false;
        }
        if (target_->kind == FunctionTargetKind::Graph) {
            if (target_->graph.program != fnOther->target_->graph.program ||
                target_->graph.graphId != fnOther->target_->graph.graphId) {
                return false;
            }
        } else {
            if (target_->native.entry != fnOther->target_->native.entry ||
                target_->native.normalCount != fnOther->target_->native.normalCount ||
                target_->native.withCount != fnOther->target_->native.withCount ||
                target_->native.envTable != fnOther->target_->native.envTable) {
                return false;
            }
        }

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

    /// The bytes this value was allocated with: the class, its target descriptor, the closure
    /// tuple header and the capture slots kept inline after them.
    size_t allocatedSize() const noexcept {
        return sizeof(Function) + sizeof(FunctionTarget) +
               Tuple::allocSize(closure_ ? closure_->size() : 0);
    }

    virtual void print(std::ostream &os, const type::Type *type) const override;

    virtual void
    updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    virtual void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    Function(
        const type::TupleType *tupleType, FunctionTarget *target,
        camel::core::rtdata::MemorySource source)
        : Object(
              camel::core::rtdata::ValueKind::Function, static_cast<uint32_t>(sizeof(Function)),
              source),
          closure_(nullptr), tupleType_(tupleType), target_(target) {}

    Tuple *closure_;
    const type::TupleType *tupleType_ = nullptr;
    FunctionTarget *target_           = nullptr;
};

// The target and the inline closure follow the function fields: the target starts at a
// FunctionTarget-aligned offset and the closure at a Tuple-aligned one.
static_assert(
    alignof(Function) >= alignof(FunctionTarget),
    "a function value's target must not require a stronger alignment than the function");
static_assert(
    sizeof(Function) % alignof(FunctionTarget) == 0,
    "a function value's target starts at a FunctionTarget-aligned offset");
static_assert(
    (sizeof(Function) + sizeof(FunctionTarget)) % alignof(Tuple) == 0,
    "a function value's inline closure starts at a Tuple-aligned offset");
