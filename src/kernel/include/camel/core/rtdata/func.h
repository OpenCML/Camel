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

/// The target of a function value: the graph the value holds, or a native function entry.
/// A graph value is the graph itself -- the program it is a graph of and the environment table a
/// by-name callee of the graph resolves in -- with its closure kept beside it.
enum class FunctionTargetKind : uint8_t {
    Graph,
    Native,
};

struct GraphFunctionTarget {
    const camel::runtime::Program *program   = nullptr;
    camel::runtime::GCGraph *graph           = nullptr;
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
    /// `tupleType`. The value holds `graph`, and takes one graph hold of `program`
    /// (Program::takeGraphHold) when it is made: that hold is what keeps the program it runs in
    /// alive where a value is not traced (count mode), and the value gives it back when it is
    /// released. `program` need not hold `graph` yet when the value is made -- a draft group binds
    /// the graph a member names and fills in the value's slot then.
    static Function *create(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable = nullptr);

    /// The function factory with the caller's site for the function and its inline closure.
    static Function *createAt(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GCGraph *graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable = nullptr);

    /// A function value that is a constant of a graph's pool: the compile-time static slots and the
    /// copies a draft or a graph group makes. It names the graph and the program like any other
    /// value, and takes no graph hold of `program`: the pool holds the value, and the graph the
    /// pool is in is what the collector roots. Every value the runtime makes of a function takes a
    /// hold, so a graph function value the program hands out keeps its target.
    static Function *createConstant(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable = nullptr);

    /// The constant factory with the caller's site for the function and its inline closure.
    static Function *createConstantAt(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GCGraph *graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable = nullptr);

    /// A native function value: its target is the slot-interface entry, with its own argument
    /// counts. A native value has no program or graph to name, so neither is required or checked.
    static Function *createNative(
        const NativeFunctionTarget &target, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator);

    FunctionTargetKind targetKind() const { return target_->kind; }
    const FunctionTarget &target() const { return *target_; }

    /// The graph the function value holds. A native function value holds no graph.
    camel::runtime::GCGraph *graph() const;
    const camel::runtime::Program *program() const {
        return target_->kind == FunctionTargetKind::Graph ? target_->graph.program : nullptr;
    }
    /// The environment table of the module the function belongs to: the table a by-name callee
    /// of its graph resolves in. The value holds it; asking never falls back to the program.
    const camel::runtime::EnvTable *envTable() const;
    /// Records the table the value's by-name calls resolve through. The table is immutable and
    /// shared; a value that already carries one keeps the old table until this is called.
    void bindEnvTable(const camel::runtime::EnvTable *table);
    /// Makes the function value one of the graph `graph` of `program`. A value that holds its
    /// program moves the hold from the program it named to `program`; a pool constant holds none
    /// and only names the new target. When `envTable` is given, the value's table becomes that
    /// table; without one it keeps the table it already carries.
    void rebind(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        const camel::runtime::EnvTable *envTable = nullptr);
    Tuple *tuple() { return closure_; }
    const Tuple *tuple() const { return closure_; }

    // Resolve the closure tuple layout from the active graph carrier.
    const type::TupleType *tupleType() const;

    /// The closure layout this function was created with. Unlike tupleType() it reads no graph, so
    /// it answers for a native value too: the captures a native function holds still have a layout
    /// to trace and release with.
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
                target_->graph.graph != fnOther->target_->graph.graph) {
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

    /// The one factory body: the value is made with the closure inline, and holds its target graph
    /// and program when `holds` says so and the storage is counted (a static value has no count to
    /// give the hold back with).
    static Function *createImpl(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GCGraph *graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
        bool holds);

    /// Takes the one graph hold of the program this value names, and gives it back. A native
    /// value, a pool constant and a target the collector already freed have no hold to take or
    /// give. The hold is the only thing that keeps a graph function value's program alive in count
    /// mode, so it lives here and nowhere else: creation takes it, `rebind` moves it, release gives
    /// it back.
    void holdTarget() noexcept;
    void releaseTarget() noexcept;

    Tuple *closure_;
    const type::TupleType *tupleType_ = nullptr;
    FunctionTarget *target_           = nullptr;
    /// Whether this value holds the program its target names (see holdTarget).
    bool holdsTarget_ = false;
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
