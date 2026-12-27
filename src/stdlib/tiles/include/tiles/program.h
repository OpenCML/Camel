// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Owned, shape-specialized computation and launch plan. No GC pointers survive compilation.

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/source/ids.h"
#include "tiles/dtype.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

class Function;
namespace camel::core::type {
class Type;
}

namespace camel::facts {
class Store;
}

namespace camel::core::context {
class Context;
}

namespace camel::tiles {

using Shape = std::vector<int64_t>;
struct DeviceValue;
struct LoopRegion;
struct Argument {
    slot_t value;
    core::type::Type *type;
};

// A producer has ordered typed results; result nodes project them into value edges.
struct ResultType {
    Shape shape;
    DType dtype = DType::F32;
};

struct Node {
    std::string op;
    Shape shape;
    std::vector<size_t> inputs;
    std::vector<int64_t> attributes;
    // Owned host input or scalar constant. Outer runtime values are excluded from source
    // cache keys; embedded loop-body constants contribute their exact bits.
    std::vector<float> data;
    std::vector<int64_t> integerData;
    std::vector<uint8_t> boolData;
    std::optional<uint64_t>
        scalarBits; // Owned runtime f64 input, including exact special-value bits.
    // reindex: source linear address = offset + sum(output_coordinate[d] * strides[d]).
    // Units are elements, independent of CUDA thread/block placement.
    size_t offset = 0;
    std::vector<size_t> strides;
    DType dtype                           = DType::F32;
    core::sem::PermissionMask permissions = core::sem::kNoPermissions;
    bool allowLibraryMatmul = false; // The graph permits a library accumulation order.
    // The node's fault fact (`core.operatorEffects`, its `mayFault` term), read at lowering: what
    // running the operator this node was lowered from may do besides compute its value. This is
    // the graph's effect answer; whether the generated kernel writes the runtime's fault record
    // is the code generation's answer and is not read from this field.
    bool mayFault = false;
    // The source value is demanded solely by extent queries, without an ordering edge.
    bool extentQueriesOnly = false;
    size_t semantic =
        SIZE_MAX; // Originating operator contract; absent for native/synthetic inputs.
    // Owned core declaration instance, specialized to this call; no graph or GC pointers.
    std::optional<core::sem::IndexedInstance> indexing;
    std::shared_ptr<const DeviceValue>
        resident;                           // Borrowed immutable input, retained through execution.
    std::shared_ptr<const LoopRegion> loop; // Owned recurrence; its body is compiled once.
    std::vector<ResultType> results;        // Nonempty only on multi-result operation producers.
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
};

struct Launch {
    size_t node;
    std::vector<size_t> members;
    size_t elements;
    std::string name;
    std::string implementation;
    unsigned blockX = 256, blockY = 1;
    unsigned gridX = 1, gridY = 1;
    std::vector<size_t> outputs; // All materialized values written by this one launch.
};
struct ScheduleOptions {
    bool fuseElementwise = true;
    bool parallelMax     = true;
    bool libraryMatmul   = true;
};
// Planning may precede value binding. Execution always requires complete inputs.
enum class InputBindings { Required, Deferred };
struct StoragePlan {
    std::vector<size_t> slots; // Node -> physical allocation; SIZE_MAX means register-only.
    std::vector<size_t> bytes;
};
struct CaptureStoragePlan {
    StoragePlan storage;
    // Corresponds to the extra slots appended to the original storage plan.
    std::vector<size_t> retainedInputs;
};
// One process-local code generation result. The structural key excludes invocation values.
struct GeneratedCuda {
    std::string key;
    std::string source;
    // Code generation's answer: some emitted kernel body writes the fault record.
    bool writesFault = false;
};
struct Program {
    struct OperatorContract {
        std::string uri;
        std::optional<core::sem::OperatorKey> key;
        // Core declaration records are immutable and live until process exit.
        // This non-GC pointer is only a process-local revision token, never persisted.
        const core::sem::OperatorSemantics *declaration = nullptr;
    };
    std::vector<OperatorContract> contracts; // No graph or collector pointers.
    std::vector<Node> nodes;
    std::vector<size_t> outputs = {0}; // Ordered tensor leaves of the Camel result.
    std::vector<Launch> launches;
    StoragePlan storage;
    size_t graphFactInstances = 0, specializedInstances = 0;
    // Input leaves in argument order and then depth-first field order. The per-argument counts
    // delimit the ranges in parameterInputs. Constants and captures are not invocation bindings.
    std::vector<size_t> parameterInputs;
    std::vector<size_t> parameterInputCounts;
    // Same permission to omit a payload read during extraction and during a later binding.
    std::vector<bool> parameterTypesOnly;

    const std::string &source() const { return generated_ ? generated_->source : rawSource_; }
    const std::shared_ptr<const GeneratedCuda> &generatedCuda() const { return generated_; }
    void replaceSource(std::string source) {
        generated_.reset();
        rawSource_ = std::move(source);
    }

  private:
    friend void generate(Program &, ScheduleOptions, InputBindings);
    std::shared_ptr<const GeneratedCuda> generated_;
    std::string rawSource_;
};

// A recurrence owns its subprogram and exact iteration values. Body inputs correspond to
// outer Node.inputs (state first, captures afterwards); each lane retains its own state.
// All next-state values are computed before any current state is updated.
struct LoopRegion {
    struct CountedWhile {
        size_t counterState; // Index into stateInputs.
        size_t limitCapture; // Index into captureInputs.
    };
    Program body;
    std::vector<int64_t> domain;
    std::vector<size_t> stateInputs;
    std::vector<size_t> captureInputs;
    std::vector<size_t> nextStates;
    // The matched signed counter is advanced by one when below the bound. Its
    // nextStates entry forwards the counter port; the loop control advances it.
    std::optional<CountedWhile> countedWhile;
};

size_t elements(const Shape &shape);
size_t bytes(const Node &node);
const void *hostData(const Node &node);
/// The storage bytes of a node's host copy, in the node's element width: an f32, f64 or i64 node
/// contributes its bits unchanged, a bf16 or f16 node its elements rounded once into the element
/// type. `bytes(node)` is the length of what it returns.
std::vector<std::byte> hostStorage(const Node &node);
Program compile(
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    camel::core::context::Context &context);
// Closure-free regions with static f32/i64 tensor or f64 scalar parameters. No input buffers
// needed.
Program compileTypes(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context);
void generate(
    Program &program, ScheduleOptions options = {},
    InputBindings bindings = InputBindings::Required);
bool elementwise(const std::string &op);
void validate(const Program &program, InputBindings bindings = InputBindings::Required);
void schedule(
    Program &program, ScheduleOptions options = {},
    InputBindings bindings = InputBindings::Required);
// Rebind a cached launch plan to this invocation's host/resident allocation needs.
void planStorage(Program &program, InputBindings bindings = InputBindings::Required);
std::optional<CaptureStoragePlan> planCaptureStorage(
    const Program &program, std::span<const size_t> inputs, size_t (*capacityFor)(size_t));
void validatePlan(
    const Program &program, InputBindings bindings = InputBindings::Required,
    const StoragePlan *alternate = nullptr);
// The plan of a program, as JSON. `Deferred` reads a type-only template: the plan of a segment
// the outline generated, whose invocation values the call that runs it binds (compileTypes).
std::string inspect(
    const Program &program, InputBindings bindings = InputBindings::Required);
std::vector<std::byte> execute(std::shared_ptr<const Program> program);
std::string benchmark(std::shared_ptr<const Program> program);
std::string deviceInfo();
std::string memoryStats();
void synchronizeDevice();
bool available();

} // namespace camel::tiles
