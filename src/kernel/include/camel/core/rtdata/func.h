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
#include "camel/core/symbol.h"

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
/// A graph value is the graph itself -- with the environment table a by-name callee of the graph
/// resolves in -- with its closure kept beside it. The program a graph is a graph of is no part
/// of the value: it answers for the pair (graph, table) through the program manager
/// (`programOfRuntimeGraph`, `programOfRuntimeGraphForFacts`, `closureProgramFor`).
enum class FunctionTargetKind : uint8_t {
    Graph,
    Native,
};

struct GraphFunctionTarget {
    camel::runtime::GCGraph *graph           = nullptr;
    const camel::runtime::EnvTable *envTable = nullptr;
    /// The environment-table key the value was made under when it is a function constant written
    /// by name; kEmptySym for a value made by value (a lambda, a nested graph, a transform's
    /// graph, a value the runtime built). The value still holds the graph the name resolved to, so
    /// calling it needs no lookup; the name is what the graph was built from and what a block or a
    /// commit of the graph writes again.
    camel::core::SymId name = camel::core::kEmptySym;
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

    /// A function value of the graph `graph` with an empty closure of the layout `tupleType` and
    /// the environment table `envTable` its by-name callees resolve in -- the table is the pair's
    /// second half, and the program the value answers for is the one that pair names. The value
    /// takes no count or hold of the program: a Program is kept by its own roots (a run scope, a
    /// commit, the pipeline), and a value that needs the program of its pair asks the program
    /// manager, which builds the closure program a graph version keeps.
    static Function *create(
        camel::runtime::GCGraph *graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
        camel::core::SymId name          = camel::core::kEmptySym,
        const std::source_location &site = std::source_location::current());

    /// The function factory with the caller's site for the function and its inline closure.
    static Function *createAt(
        const std::source_location &site, camel::runtime::GCGraph *graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable, camel::core::SymId name = camel::core::kEmptySym);

    /// A function value that is a constant of a graph's pool: the compile-time static slots and the
    /// copies a draft or a graph group makes. It names the graph and the table like any other
    /// value; it takes no count or hold of the program -- a pool constant's references are the
    /// pool's, and the external-holder rule subtracts the references the pools and the values they
    /// reach make to a value, so only a value held beyond them is a graph-space root.
    static Function *createConstant(
        camel::runtime::GCGraph *graph, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
        camel::core::SymId name          = camel::core::kEmptySym,
        const std::source_location &site = std::source_location::current());

    /// The constant factory with the caller's site for the function and its inline closure.
    static Function *createConstantAt(
        const std::source_location &site, camel::runtime::GCGraph *graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable, camel::core::SymId name = camel::core::kEmptySym);

    /// A function value over the graph `graph` in the table `envTable` carrying a copy of the
    /// captures of `source`: the value a program gives a function it already had when the graph
    /// or the table the value names changes (a commit's new graph version and table, a rewrite's
    /// product, a transform's function). The captures are copied as `clone` copies them: a traced
    /// child takes one more holder, pure data is copied as it is. A native source has no graph to
    /// be made over and is refused.
    static Function *createOver(
        const Function &source, camel::runtime::GCGraph *graph,
        camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
        const std::source_location &site = std::source_location::current());

    /// A native function value: its target is the slot-interface entry, with its own argument
    /// counts. A native value has no program or graph to name, so neither is required or checked.
    static Function *createNative(
        const NativeFunctionTarget &target, const type::Type *tupleType,
        camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    FunctionTargetKind targetKind() const { return target_->kind; }
    const FunctionTarget &target() const { return *target_; }

    /// The graph the function value holds. A native function value holds no graph.
    camel::runtime::GCGraph *graph() const;
    /// The environment table of the module the function belongs to: the table a by-name callee
    /// of its graph resolves in. The value holds it; asking never falls back to the program.
    const camel::runtime::EnvTable *envTable() const;
    /// The environment-table key the value was made under when it is a function constant written
    /// by name; kEmptySym for a value made by value (a lambda, a nested graph, a transform's
    /// graph, a value the runtime built) and for a native function value.
    camel::core::SymId nameSym() const {
        return target_->kind == FunctionTargetKind::Graph ? target_->graph.name
                                                          : camel::core::kEmptySym;
    }
    Tuple *tuple() { return closure_; }
    const Tuple *tuple() const { return closure_; }

    // Resolve the closure tuple layout from the active graph carrier.
    const type::TupleType *tupleType() const;

    /// The closure layout this function was created with. Unlike tupleType() it reads no graph, so
    /// it answers for a native value too: the captures a native function holds still have a layout
    /// to trace and release with.
    const type::TupleType *closureType() const { return tupleType_; }

    /// Two graph function values are equal when they hold the same graph, every name their
    /// reachable graphs call by name resolves to the same graph on both sides, and their closures
    /// are equal. Two values over one graph whose tables hold the same bindings for the names the
    /// graph uses are therefore equal, though the programs and tables they were made in differ; a
    /// binding the graph does not use is no part of what the value is. Native values compare their
    /// entry, argument counts and table.
    bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override;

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
    /// The captures are values the function holds; its graph and environment table are
    /// graph-space objects, not counted references, so a handed-over walk stops before them and
    /// never writes a table another thread reads.
    void visitRefs(const RefVisitor &visit, const type::Type *type) override;
    virtual void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    Function(
        const type::TupleType *tupleType, FunctionTarget *target,
        camel::core::rtdata::MemorySource source)
        : Object(
              camel::core::rtdata::ValueKind::Function, static_cast<uint32_t>(sizeof(Function)),
              source),
          closure_(nullptr), tupleType_(tupleType), target_(target) {}

    /// The one factory body: the value is made with the closure inline and names its target
    /// graph and table. It takes no count or hold of the program; see `create`.
    static Function *createImpl(
        const std::source_location &site, camel::runtime::GCGraph *graph,
        const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
        const camel::runtime::EnvTable *envTable, camel::core::SymId name);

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
