// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The partial evaluator behind onnx::model and onnx::export_model (see exporter.h).
 */

#include "exporter.h"

#include "../nn/state.h"
#include "../tensor/dtype.h"
#include "../tensor/interop.h"
#include "../tensor/ops/indexing.h"
#include "../tensor/ops/registry.h"
#include "../tensor/ops/support.h"
#include "../tensor/tensor.h"
#include "../tensor/type.h"
#include "../transforms/fold_loop.h"
#include "capability.h"
#include "emitter.h"
#include "lowering.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/sequence_use.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/executor.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/shaped_operators.h"
#include "camel/facts/facts.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/passes/macro/macro.h"
#include "camel/passes/opt/config.h"
#include "camel/passes/opt/generic.h"
#include "camel/passes/trans/dot/graphviz.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/terminal_readers.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <format>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace camel::onnx {

using camel::runtime::gc_node_ref_t;
using camel::runtime::gc_slot_idx_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using tensor::ops::TensorFacts;
using type::TypeCode;

namespace {

std::string describe(const Value &v) {
    const TensorFacts f = factsOf(v);
    std::string shape   = "?";
    if (f.shape) {
        shape = "[";
        for (size_t i = 0; i < f.shape->size(); ++i) {
            const std::optional<int64_t> d = (*f.shape)[i];
            shape += (i ? "," : "") + (!d ? std::string("?") : std::to_string(*d));
        }
        shape += "]";
    }
    const char *kind = v.isConstant() ? "const" : "sym";
    return std::format(
        "{} {}{}",
        kind,
        v.ty && v.isConstant() ? v.ty->toString() : "tensor",
        shape);
}

bool isIntArrayType(type::Type *t) {
    if (!t || t->code() != TypeCode::Array) {
        return false;
    }
    type::Type *elem = static_cast<type::ArrayType *>(t)->elemType();
    return elem && (elem->code() == TypeCode::Int32 || elem->code() == TypeCode::Int64);
}

bool isFloatArrayType(type::Type *t) {
    if (!t || t->code() != TypeCode::Array) {
        return false;
    }
    type::Type *elem = static_cast<type::ArrayType *>(t)->elemType();
    return elem && (elem->code() == TypeCode::Float32 || elem->code() == TypeCode::Float64);
}

bool allConstant(std::span<const Value> values) {
    return std::ranges::all_of(values, [](const Value &v) { return v.isConstant(); });
}

/// A deferred closure element of an aggregate (see evalFill): no value, only its function type.
bool isDeferredClosure(const Value &v) {
    return v.isConstant() && v.slot == NullSlot && v.ty && v.ty->code() == TypeCode::Function;
}

/// The Camel scalar type a branch output stands for when the arm values stand for one
/// (symbolic scalars or scalar constants), mirroring the single-output branch path.
type::Type *scalarCamelTypeOf(const Value &v) {
    if (v.isSymbolic()) {
        return v.form == Value::Form::Scalar ? v.camelType : nullptr;
    }
    return tensor::isTensorType(v.ty) ? nullptr : v.ty;
}

/// Operator arguments backed by constant values, for the exporter's constant folds (the local
/// analog of the simplifier's StaticArgsView).
class FoldArgsView final : public ArgsView {
  public:
    FoldArgsView(std::vector<slot_t> slots, std::vector<type::Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    type::TypeCode code(size_t index) const override {
        return types_[index] ? types_[index]->code() : type::TypeCode::Void;
    }
    type::Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<type::Type *> types_;
};

ValueInfo valueInfoOf(const std::string &name, const TensorFacts &facts, bool isSequence = false) {
    if (!facts.dtype) {
        throw ExportError(std::format("the dtype of '{}' is not known statically", name));
    }
    ValueInfo info{
        .name       = name,
        .type       = elemTypeOf(*facts.dtype),
        .shape      = std::nullopt,
        .isSequence = isSequence};
    if (facts.shape) {
        std::vector<Dim> dims;
        for (size_t i = 0; i < facts.shape->size(); ++i) {
            const std::optional<int64_t> d = (*facts.shape)[i];
            dims.push_back(!d ? Dim{std::format("{}_d{}", name, i)} : Dim{*d});
        }
        info.shape = std::move(dims);
    }
    return info;
}

/// The `ValueInfo` of a value the export states: a sequence says so, and its shape is the
/// element's.
ValueInfo valueInfoOf(const std::string &name, const Value &value) {
    return valueInfoOf(name, factsOf(value), value.isSequence());
}

/// The elements of the constant tuple or struct `slot` of type `ty`. A field that is itself a
/// tuple or struct is not read through its own slot here -- its slot is what this function would
/// need, and only the field's builder knows whether it is an aggregate of this space -- so the
/// field is marked with what this function does know: that its slot is not itself an aggregate.
std::vector<Value> elementsOf(slot_t slot, type::Type *ty) {
    std::vector<Value> fields;
    if (ty->code() == TypeCode::Tuple) {
        auto *tupleType = static_cast<type::TupleType *>(ty);
        auto *tuple     = rtdata::fromSlot<::Tuple *>(slot);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            Value field           = Value::constant(tuple->get<slot_t>(i), tupleType->typeAt(i));
            field.slotIsAggregate = false;
            fields.push_back(std::move(field));
        }
    } else {
        auto *structType = static_cast<type::StructType *>(ty);
        auto *object     = rtdata::fromSlot<::Struct *>(slot);
        for (size_t i = 0; i < structType->size(); ++i) {
            Value v = Value::constant(object->get<slot_t>(i), structType->typeAt(i));
            v.label = std::string(structType->fieldName(i));
            v.slotIsAggregate = false;
            fields.push_back(std::move(v));
        }
    }
    return fields;
}

/// Whether the type is a tuple or struct that names no field. Such a value has no leaves: there is
/// nothing to carry into a Loop state and nothing to rebuild from one, so the three walks below
/// step past it. It is a property of the type, not of the slot, so it needs no flag: an empty
/// struct is still a struct, and making it one leaf would ask a Loop to carry a value of a type
/// whose facts the model cannot state.
bool typeHasNoFields(type::Type *ty) {
    if (ty == nullptr) {
        return false;
    }
    if (ty->code() == TypeCode::Tuple) {
        return static_cast<type::TupleType *>(ty)->size() == 0;
    }
    if (ty->code() == TypeCode::Struct) {
        return static_cast<type::StructType *>(ty)->size() == 0;
    }
    return false;
}

/// The program that holds `g`: a graph being exported is always one of the context's.
const camel::runtime::Program &programOf(core::context::Context &ctx, const GCGraph *g) {
    const camel::runtime::Program *program =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraph(*g);
    if (program == nullptr) {
        throw std::logic_error("the ONNX export met a graph that belongs to no program");
    }
    return *program;
}

/// One scan output of a Loop: the facts of the column, and where in the value a round collects it
/// comes from -- the collection slot, and the field ordinals from the round's value down to the
/// tensor. A slot whose element type is one tensor is one column with an empty `path`; a slot whose
/// element type is a struct (or a tuple) is one column per field, `path` naming each, so every
/// field has its own scan output, its own name, and its own dtype and shape.
struct ScanColumn {
    TensorFacts facts;
    size_t slot    = 0; // the collection slot the column comes from
    size_t ordinal = 0; // which of that slot's leaves it is, in flattenValue's order
    std::string field;  // the field path this column stands for; empty when it is the value itself
};

class Evaluator {
  public:
    Evaluator(
        Emitter &emitter, const ExportOptions &options, core::context::Context &ctx,
        std::unordered_map<slot_t, std::string> names, camel::source::source_context_ptr_t source)
        : emitter_(emitter), options_(options), ctx_(ctx), names_(std::move(names)),
          source_(std::move(source)) {}

    /// Translates `graph`, with its parameters bound to `inputs`, and returns its result.
    Value translate(GCGraph *graph, std::span<const Value> inputs);

    /// Refuses `graph` when an impure operator is reachable from its exit through data or
    /// control edges, in `graph` itself or in a function it calls or holds as a constant.
    /// translate() only follows data dependencies, so an operator that runs for its effect
    /// alone (a `println` statement of a function with a sync body) would otherwise be left out of the
    /// model without a word.
    void refuseEffects(GCGraph *graph);

  private:
    /// The rounds of the loop whose body is being evaluated, when the export knows them, and
    /// the Loop's own iteration-count input: a carried array's length is this number, not a
    /// shape of a value whose type the body does not state.
    std::optional<int64_t> loopRounds_;
    std::optional<Value> loopCountValue_;
    struct LinearFrame;
    /// How the body of a linear recursion is being evaluated: which arm of its deciding branch
    /// is taken, and what the recursive call stands for.
    struct LinearCtx {
        const LinearFrame *frame = nullptr;
        size_t arm               = 0;
        const Value *hole        = nullptr;
    };
    struct Activation {
        GCGraph *graph = nullptr;
        std::unordered_map<gc_node_ref_t, Value> ports;
        const LinearCtx *linear = nullptr;
        // Memo layers: the base layer plus one per enclosing If arm being emitted. A value first
        // computed inside an arm lives in that arm's subgraph and is only visible there.
        std::vector<std::unordered_map<gc_node_ref_t, Value>> memo;
    };

    Value eval(Activation &act, gc_node_ref_t ref);
    Value evalNode(Activation &act, gc_node_ref_t ref);
    /// Records what `ref` carries in the model's metadata, or refuses an attribute or numeric
    /// permission ONNX cannot honour (the fate table, camel/core/node_attrs.h).
    void recordFates(GCGraph *g, gc_node_ref_t ref);
    /// The value of the CAST node `ref` applied to `src` (its evaluated source): performed now
    /// for a constant, a no-op for a struct conversion of one layout, an ONNX Cast for a
    /// model-dependent number, refused otherwise.
    Value evalCast(Activation &act, gc_node_ref_t ref, Value src);
    Value evalOper(Activation &act, gc_node_ref_t ref);
    Value applyOper(
        Activation &act, const std::string &uri, std::vector<Value> norm, type::Type *resultType,
        std::vector<Value> with = {});
    Value evalBranch(Activation &act, gc_node_ref_t ref);
    /// A construction: the constant aggregate `templ` (the node's first ordinary input) with the
    /// values it computes filling `slots`. The two forms a graph writes a construction in state
    /// the same two facts differently -- a FILL node's body carries the slot table, an operator
    /// call's operands are already in the target type's layout order -- so the caller passes
    /// them instead of this reader asking which form the node is.
    Value evalFill(
        Activation &act, gc_node_ref_t ref, const Value &templ,
        std::span<const gc_slot_idx_t> slots, std::span<const gc_node_ref_t> values);
    /// A bind: the function of its target graph closed over the values it binds, kept as a closure
    /// until it is called -- or deferred, when nothing on the export path calls it.
    Value evalBind(Activation &act, gc_node_ref_t ref);
    Value symbolicFloatArray(
        Activation &act, gc_node_ref_t ref, const Value &source,
        std::span<const gc_slot_idx_t> slots, std::span<const Value> values);
    Value symbolicIntArray(
        Activation &act, gc_node_ref_t ref, const Value &source,
        std::span<const gc_slot_idx_t> slots, std::span<const Value> values);
    Value
    evalSymbolicBranch(Activation &act, const Value &cond, std::span<const gc_node_ref_t> arms);
    /// Refuses a branch on a model-dependent condition whose arms yield functions (of type
    /// `functionType`, when known); eval() locates it at the branch.
    [[noreturn]] void refuseFunctionBranch(Activation &act, type::Type *functionType);
    /// A branch on a model-dependent condition whose merge is tuple/struct-typed: the arms
    /// yield aggregates, so the If gets one output per leaf value.
    Value evalSymbolicAggregateBranch(
        Activation &act, const std::string &condName, std::span<const gc_node_ref_t> arms);
    struct ArmLeaf {
        Value arms[2];
    };
    /// Flattens both arm results of an aggregate-typed branch leaf by leaf, checking that the
    /// structure matches. A constant tuple/struct arm reads as its elements.
    void
    collectArmLeaves(Activation &act, const Value &a, const Value &b, std::vector<ArmLeaf> &leaves);
    /// Rebuilds the branch's aggregate from the combined leaf values, in collectArmLeaves' order.
    Value rebuildArmAggregate(type::Type *camelType, std::span<const Value> combined, size_t &next);
    /// What a member read asks the value it reads for: the element at a place (a tuple) or the
    /// field with a name (a struct). An ACCS node keeps that in its body and a `:op/access` /
    /// `:op/access_key` call carries it as the first ordinary operand, so the reader is given it
    /// rather than reading the payload of a node that may not have one.
    struct MemberRead {
        bool byName  = false;
        size_t index = 0;
        std::string key;
    };
    Value evalAccs(
        Activation &act, gc_node_ref_t ref, gc_node_ref_t from, const MemberRead &read);

    // ---- calls that simplification leaves: tail recursion as an ONNX Loop (see translateLoop)
    /// One function being translated as a loop: its ports and what they are bound to while
    /// its body is evaluated.
    struct LoopFrame {
        GCGraph *fn = nullptr;
        std::vector<gc_node_ref_t> ports;
        std::vector<Value> inputs;
        std::vector<bool> changed; // set when a tail call passes something else for the port
        bool wantResult = true;    // false while the loop body is built: only the state matters
    };
    /// What evaluating the function body from one node amounts to.
    struct BodyOutcome {
        // Whether the function calls itself again: a constant, or a bool value by name.
        std::optional<bool> contConst;
        std::string contName;
        std::vector<Value> next;     // the arguments of that call; the current ones on a return
        std::optional<Value> result; // the value returned, on the paths that return
        bool returns = false;        // some path of it returns (the recursion ends)
    };
    Value evalCall(Activation &act, gc_node_ref_t site);
    Value translateLoop(Activation &act, GCGraph *fn, std::vector<Value> args);
    BodyOutcome evalLoopBody(Activation &act, gc_node_ref_t ref, LoopFrame &loop);
    BodyOutcome mergeOutcomes(
        Activation &act, const Value &cond, BodyOutcome sides[2], Graph bodies[2], LoopFrame &loop);
    std::vector<Value> callArguments(Activation &act, gc_node_ref_t site, GCGraph *callee);
    Activation activationOf(GCGraph *callee, std::span<const Value> args);
    bool nodeReachesCall(const GCGraph *g, gc_node_ref_t ref, const GCGraph *target);
    const camel::runtime::Program &programOf(const GCGraph *g) const {
        return camel::onnx::programOf(ctx_, g);
    }
    std::vector<LoopFrame *> loops_;
    GCGraph *nonTailFn_ =
        nullptr; // the function whose loop translation met a call outside tail position

    // ---- linear recursion as paired loops, and functions as export-time values (see below)
    struct LinearFrame {
        GCGraph *fn = nullptr;
        std::vector<gc_node_ref_t> ports;
        std::vector<Value> args; // the arguments of the first call
        std::vector<bool> carried;
        gc_node_ref_t site = camel::runtime::kInvalidNodeRef; // the one recursive call
        gc_node_ref_t join = camel::runtime::kInvalidNodeRef; // the branch that decides it
        gc_node_ref_t cond = camel::runtime::kInvalidNodeRef;
        size_t recArm      = 0;
        std::vector<Value> finals; // the arguments of the last call
        Value count;               // the number of recursive calls
        Value base;                // what the last call returns
    };
    struct LoopClosureRef {
        size_t frame;
        size_t leaf;
    };
    using LoopBody = std::function<std::pair<std::optional<std::string>, std::vector<Value>>(
        const Value &iter, const std::vector<Value> &state)>;
    using HoleCall = std::function<Value(size_t leaf, const std::vector<Value> &args)>;
    /// What one Loop emission gives back: the final value of every carried state, and the array
    /// each scan output holds (the values of the rounds, stacked in round order).
    struct LoopEmission {
        std::vector<Value> states; // one per value in `init`
        std::vector<Value> scans;  // one per scan output
    };
    /// The Loop of `init` over `body`, with `scanCount` scan outputs. `body` gives the next state
    /// values and then one value per scan output; an ONNX Loop stacks the value of every round
    /// along a new first axis, which is the array a collecting loop hands out
    /// (camel/runtime/loop.h). `scanElem` is one fact per scan output -- what one round gives --
    /// and `tripExtent` is the number of rounds when the export knows it, so that the stacked
    /// arrays state their length (`nullopt` leaves that dimension to the model: an unknown extent
    /// is what the format calls a dynamic axis).
    ///
    /// `firstCond` is the condition the Loop checks before its first round, computed outside the
    /// body on the values it starts from; without one the Loop runs the body at least once (a
    /// recursion's body decides there whether it recursed, and is run once more at the final
    /// state). A LOOP node checks its condition the way the source does -- before each round --
    /// and passes its own (see evalLoopNode).
    LoopEmission emitLoopScanning(
        Activation &act, const std::optional<std::string> &trip, const std::vector<Value> &init,
        const LoopBody &body, const std::vector<ScanColumn> &scanColumns,
        const std::optional<int64_t> &tripExtent,
        const std::optional<std::string> &firstCond = std::nullopt);
    std::vector<Value> emitLoop(
        Activation &act, const std::optional<std::string> &trip, const std::vector<Value> &init,
        const LoopBody &body, const std::optional<std::string> &firstCond = std::nullopt) {
        return emitLoopScanning(act, trip, init, body, {}, std::nullopt, firstCond).states;
    }
    /// The source's LOOP node (design principles 4.3), emitted as an ONNX Loop through
    /// emitLoopScanning: the state is what the Loop carries, the sequence is the trip count, and
    /// the values the rounds are collected into are its scan outputs (see evalLoopNode).
    Value evalLoopNode(
        Activation &act, gc_node_ref_t ref, Value *finalStateOut = nullptr,
        Value *emptyOut = nullptr);
    /// The source's EACH node, whose rounds are the elements of the array it walks (a
    /// comprehension): every round's body is emitted once, on its own element, and the array that
    /// value is written into. See evalEachNode.
    Value evalEachNode(Activation &act, gc_node_ref_t ref);
    Value translateLinear(Activation &act, GCGraph *fn, std::vector<Value> args);
    Value
    linearBody(const LinearFrame &f, std::span<const Value> state, size_t arm, const Value *hole);
    std::vector<Value> linearNext(const LinearFrame &f, std::span<const Value> state);
    std::string linearCont(Activation &act, const LinearFrame &f, std::span<const Value> state);
    std::vector<Value> linearReplay(Activation &act, const LinearFrame &f, const Value &steps);
    Value evalIndirectCall(Activation &act, gc_node_ref_t ref);
    Value
    callClosure(Activation &act, const Value &fn, const std::vector<Value> &args, size_t withCount);
    Value callLoopClosure(
        Activation &act, const Value &fn, const std::vector<Value> &args, size_t withCount);
    /// Refuses a linear recursion for a condition it fails, at its recursive call. `kind` says what
    /// the caller does with the refusal: the shape of a recursion that is not linear is a call the
    /// pass that ran before the export should have removed (`CallRemains`), every other condition
    /// is about the recursion itself.
    [[noreturn]] void refuseLinear(
        const LinearFrame &f, std::string_view what,
        ExportError::Kind kind = ExportError::Kind::Other);
    Value mergeValues(Activation &act, const std::string &cond, const Value &a, const Value &b);
    Value evalEagerBranch(Activation &act, const Value &cond, std::span<const gc_node_ref_t> arms);
    std::optional<Value> probeSpecialClosure(Activation &act, gc_node_ref_t ref);
    /// The element of an aggregate a deferred closure marker (`evalFill`) stands for, evaluated
    /// with closures wanted; nothing when the element cannot be evaluated or is not in a FILL.
    std::optional<Value> deferredElement(Activation &act, gc_node_ref_t aggregate, size_t index);
    std::deque<LinearFrame> linearFrames_;
    std::vector<LoopClosureRef> loopClosures_;
    const HoleCall *holeCall_ = nullptr;
    int closuresWanted_       = 0; // > 0 while functions are kept as values instead of deferred

    std::vector<Value> evalAll(Activation &act, std::span<const gc_node_ref_t> refs);
    Value keep(slot_t slot, type::Type *type);
    /// `keep` for a value whose producer handed this evaluator one count of its own; the count
    /// the export keeps is taken first, then the producer's count is dropped.
    Value keepFresh(slot_t slot, type::Type *type);
    /// A pure operator whose arguments are all constants, evaluated as the VM would evaluate
    /// it. Simplification folds these only where replacement is execution-safe; inside a branch
    /// arm (ctrl-waiting on the PICK) they survive, and the exported value DAG folds them here.
    std::optional<Value> foldConstantOper(
        std::string_view uri, std::span<const Value> norm, std::span<const Value> with,
        type::Type *resultType);
    [[noreturn]] void unsupported(
        Activation &act, std::string_view what, ExportError::Kind kind = ExportError::Kind::Other);
    /// Refuses a call of a callee whose own exit is a fault boundary (a `try` block's body,
    /// GraphExitBehavior::FaultsBecomeErrors). Its exit is where a fault that reached it becomes
    /// the failed form of the value, so the call hands its caller a `T!` where the callee's
    /// signature states the `T` its body gives. ONNX has no value that "may have failed", and the
    /// boundary is not a computation with a node of its own, so there is nothing to translate:
    /// the call is refused where the program writes it. eval() locates it at the call node.
    void refuseFaultBoundary(Activation &act, const GCGraph *callee);
    /// "file:line:col" of a source origin, or empty.
    std::string locationOf(uint64_t origin) const;

    Emitter &emitter_;
    const ExportOptions &options_;
    core::context::Context &ctx_;
    // Source names of constant objects (the fields of captured structs), to name initializers.
    std::unordered_map<slot_t, std::string> names_;
    camel::source::source_context_ptr_t source_;
};

Value Evaluator::translate(GCGraph *graph, std::span<const Value> inputs) {
    Activation act{.graph = graph, .ports = {}, .memo = {{}}};
    // `with` parameters first, then the ordinary ones (a function exported from an example has
    // none of the former: checkArity).
    size_t next = 0;
    for (gc_node_ref_t port : graph->withPorts()) {
        if (next < inputs.size()) {
            act.ports.emplace(port, inputs[next++]);
        }
    }
    for (gc_node_ref_t port : graph->normPorts()) {
        if (next < inputs.size()) {
            act.ports.emplace(port, inputs[next++]);
        }
    }
    const auto *exitType = graph->funcType() ? graph->funcType()->exitType() : nullptr;
    if (graph->returnKind() == camel::runtime::GCReturnKind::None ||
        (exitType && exitType->code() == TypeCode::Void)) {
        return Value::constant(NullSlot, type::Type::Void());
    }
    return eval(act, runtime::resolveRuntimeTailValueRef(graph));
}

/// A graph or function name worth showing: compiler-generated ones (lambdas, branch arms,
/// specializations of them) mean nothing in the source; the source position says more.
bool isSourceName(std::string_view name) { return !name.empty() && !name.starts_with("__"); }

/// "file:line:column" of `origin`, or nothing when the origin has no source position.
std::string sourceLocationOf(
    const camel::source::source_context_ptr_t &source, uint64_t origin) {
    if (!source || origin == camel::source::kInvalidOriginId) {
        return {};
    }
    const auto *file = source->fileForOrigin(origin);
    if (!file) {
        return {};
    }
    const auto range = source->resolveOrigin(origin);
    return std::format("{}:{}:{}", file->path, range.start.line + 1, range.start.character + 1);
}

/// The operator of a node, or an empty view for any other node kind.
std::string_view operUriOf(const graph::GraphView &g, graph::NodeRef ref) {
    const core::OperId oper = g.operatorOf(ref);
    // `kNoOper` is every node that names no operator record: another kind, and the four stored
    // kinds the view folds into `Oper` (graph_view.h). Both answered an empty URI here before.
    return oper == core::kNoOper ? std::string_view{} : core::OperatorTable::instance().uri(oper);
}

/// The operator of an OPER node, kNoOper for any other node.
core::OperId operIdOf(const graph::GraphView &g, graph::NodeRef ref) {
    return g.operatorOf(ref);
}

/// `:struct/concat_arr`, interned once: the operator that joins two arrays end to end. This file
/// recognises the operators that grow an array's length by id (docs/design/operators/record.cn.md
/// 3), so the one URI that has no compile-time id is spelled in this one place, at the table that
/// gives it its id, and nowhere else.
camel::core::OperId concatArrOper() {
    static const camel::core::OperId id =
        camel::core::OperatorTable::instance().intern(camel::core::kConcatArrOperatorUri);
    return id;
}

/// Whether an operator grows an array's length: the core's two appends (their ids are the
/// table's, `oper::Append` and `oper::AppendOwned`) or the concatenation. What the export cannot
/// compute at export time is refused because the model holds no array whose length a run-time
/// value decides, and these are the operators that decide it.
bool growsArrayExtent(camel::core::OperId id) {
    return id == camel::core::oper::Append || id == camel::core::oper::AppendOwned ||
           id == concatArrOper();
}

/// `graph` as the loop the fold it holds is (`transforms/fold_loop.h`), or null when it holds no
/// fold that rewrite covers -- `why`, when asked for, is that rewrite's own sentence saying what it
/// would not rewrite. `live` keeps the program holding the loop alive for as long as the export
/// reads it. Nothing here names an operator: the rewrite reads the fold's shape (a sequence, the
/// step it is handed, a first value) and answers the loop form or the sentence. A fold is a
/// repetition of an array, which ONNX has as `Loop` and not as an operator, so the export needs
/// the loop form of it before it translates anything.
camel::runtime::GCGraph *foldLoopOf(
    const core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &graph, std::vector<camel::runtime::ProgramHold> &live,
    std::string *why = nullptr) {
    camel::transforms::FoldLoop form = camel::transforms::foldLoopOf(context, program, graph);
    if (form.graph == nullptr) {
        if (why != nullptr) {
            *why = std::move(form.why);
        }
        return nullptr;
    }
    live.push_back(std::move(form.program));
    return form.graph;
}

/// Whether the export lowers a fold `graph` holds into the loop it is (see `foldLoopOf`): asked by
/// the refusal the export makes before its simplification, so that a fold is not refused as an
/// operator ONNX has no counterpart for when the export's own preparation rewrites it first. The
/// rewrite is `foldLoopOf`'s, the one place a fold is read as a loop; the answer here is only
/// whether that rewrite answered a graph.
bool holdsALowerableFold(
    core::context::Context &ctx, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &graph) {
    std::vector<camel::runtime::ProgramHold> live;
    return foldLoopOf(ctx.shared_from_this(), program, graph, live) != nullptr;
}

/// Refuses when an impure operator is reachable from `root`'s exit through data, control or sync
/// edges, in that graph or in a function it calls or holds as a constant. `beforeSimplification`
/// is the check the export makes on the graph it received, before its own simplification ran: it
/// refuses only the operators no simplification lowers away (see `lowerableBySimplification`).
void refuseEffectsOf(
    core::context::Context &ctx, camel::source::source_context_ptr_t source, const GCGraph *root,
    bool beforeSimplification) {
    std::unordered_set<const GCGraph *> seenGraphs{root};
    std::vector<const GCGraph *> graphs{root};
    while (!graphs.empty()) {
        const auto *g = graphs.back();
        graphs.pop_back();
        const gc_node_ref_t exit = g->exitNodeRef();
        if (!g->hasNodePayload() || exit == camel::runtime::kInvalidNodeRef) {
            continue;
        }
        std::unordered_set<gc_node_ref_t> seen{exit};
        std::vector<gc_node_ref_t> work{exit};
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            const auto *n       = g->node(ref);
            GCGraph *referenced = nullptr;
            if (g->view().kindOf(ref) == camel::graph::NodeKind::Oper) {
                const auto *body = g->nodeBodyAs<camel::runtime::GCOperBody>(ref);
                const std::string uri(body->uri());
                // The simplification below expands macros (grad, with_grad, ...) and lowers the
                // in-place forms into operators the export translates (a training step updates its
                // weights that way). Asked before the simplification has run, their verdict is
                // therefore not written yet: a program that carries them is refused only if the
                // simplified graph still does.
                const bool lowerableBySimplification =
                    beforeSimplification && (core::OperatorTable::instance().isMacro(body->oper) ||
                                             core::OperatorTable::instance().reusesOperand(uri));
                if (!lowerableBySimplification && core::OperatorTable::instance().effectOf(
                                                      body->oper) != core::sem::Effect::Pure) {
                    // A fold is impure as an operator -- it runs the function it is handed, once
                    // per element -- and the export lowers it into the loop it is before it
                    // translates anything (`foldLoopOf`). Asked here, on the graph the export
                    // received, because this check runs before that preparation: what is left
                    // after it is refused by `translatePrepared` with the rewrite's own sentence,
                    // so a fold the export cannot lower is still never silently passed on.
                    if (beforeSimplification && holdsALowerableFold(ctx, &programOf(ctx, g), *g)) {
                        for (const auto inputs : {g->normInputsOf(ref), g->withInputsOf(ref)}) {
                            for (gc_node_ref_t input : inputs) {
                                if (seen.insert(input).second) {
                                    work.push_back(input);
                                }
                            }
                        }
                        for (const camel::graph::NodeRef input :
                             g->view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                            if (seen.insert(input).second) {
                                work.push_back(input);
                            }
                        }
                        continue;
                    }
                    const uint64_t origin = g->nodeOrigin(ref);
                    const std::string what =
                        std::format("impure operator '{}' cannot be exported", uri);
                    throw ExportError(
                        isSourceName(g->name()) ? std::format("in '{}': {}", g->name(), what)
                                                : what,
                        sourceLocationOf(source, origin),
                        origin,
                        ExportError::Kind::Other);
                }
            } else if (g->view().kindOf(ref) == camel::graph::NodeKind::Func) {
                referenced = camel::onnx::programOf(ctx, g).calleeOf(
                    camel::onnx::programOf(ctx, g).enclosingTable(*g),
                    *g,
                    ref);
            } else if (
                g->view().contains(ref) && g->view().kindOf(ref) == camel::graph::NodeKind::Data &&
                n->dataIndex < 0) {
                // A function constant: the callee of an indirect call, or a closure template. The
                // graph it names is the kernel's own reader for that question, which decodes the
                // constant through the node's type: a constant of another type names no graph, so
                // reading its word as a function is not this file's to decide.
                const camel::runtime::GCGraph *named = g->staticFunctionGraphOf(ref).graph;
                referenced = named != nullptr && camel::onnx::programOf(ctx, g).holds(*named)
                                 ? const_cast<camel::runtime::GCGraph *>(named)
                                 : nullptr;
            }
            if (referenced && seenGraphs.insert(referenced).second) {
                graphs.push_back(referenced);
            }
            for (const auto inputs : {g->normInputsOf(ref), g->withInputsOf(ref)}) {
                for (gc_node_ref_t input : inputs) {
                    if (seen.insert(input).second) {
                        work.push_back(input);
                    }
                }
            }
            // The statement written before this one in a `sync` block orders it and carries "used"
            // with that order (docs/design/evaluation/evaluation.cn.md 2), whether or not a control
            // edge still names the same pair: an effect no value reaches is found along it too.
            for (const gc_node_ref_t pred :
                 g->view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                if (seen.insert(pred).second) {
                    work.push_back(pred);
                }
            }
        }
    }
}

void Evaluator::refuseEffects(GCGraph *root) {
    refuseEffectsOf(ctx_, source_, root, /*beforeSimplification=*/false);
}

Value Evaluator::eval(Activation &act, gc_node_ref_t ref) {
    for (auto it = act.memo.rbegin(); it != act.memo.rend(); ++it) {
        if (auto found = it->find(ref); found != it->end()) {
            return found->second;
        }
    }
    Value v;
    try {
        v = evalNode(act, ref);
    } catch (const ExportError &e) {
        // The innermost node with a known source position locates the failure.
        if (!e.location().empty()) {
            throw;
        }
        const uint64_t origin = act.graph->nodeOrigin(ref);
        std::string location  = locationOf(origin);
        if (location.empty()) {
            throw;
        }
        throw ExportError(e.what(), std::move(location), origin, e.kind());
    } catch (const tensor::ops::MissingElementType &e) {
        // An operand this node reads states no element type -- usually because the operator that
        // produced it states no inference, so `ctx.result()` gives back a value with neither an
        // element type nor a rank. Name the operator that asked and the node: what a release build
        // reported before this was a check was an element type called 'unknown', which named
        // neither (the `ASSERT` was compiled out and the empty optional was dereferenced).
        const std::string_view op   = operUriOf(act.graph->view(), ref);
        const std::string_view name = act.graph->nodeName(ref);
        // A node has a number whether or not anyone named it, and the number is what `--gir` and
        // the reader can find again.
        const std::string where =
            name.empty() ? std::format("node #{}", ref) : std::format("node '{}' (#{})", name, ref);
        const std::string at  = op.empty() ? where : std::format("'{}' at {}", op, where);
        const uint64_t origin = act.graph->nodeOrigin(ref);
        throw ExportError(std::format("{}: {}", at, e.what()), locationOf(origin), origin);
    }
    act.memo.back().emplace(ref, v);
    return v;
}

std::string Evaluator::locationOf(uint64_t origin) const {
    return sourceLocationOf(source_, origin);
}

std::vector<Value> Evaluator::evalAll(Activation &act, std::span<const gc_node_ref_t> refs) {
    std::vector<Value> values;
    values.reserve(refs.size());
    for (gc_node_ref_t ref : refs) {
        values.push_back(eval(act, ref));
    }
    return values;
}

Value Evaluator::keep(slot_t slot, type::Type *type) {
    if (type && type::isGCTraced(type->code()) && slot != NullSlot) {
        emitter_.retain(rtdata::fromSlot<rtdata::Object *>(slot), type);
    }
    Value v = Value::constant(slot, type);
    // The slot is one an evaluated node handed back, so it is an object of this run's space: a
    // tuple or struct type here means the slot really is one, and `flattenValue` may read it.
    v.slotIsAggregate = type != nullptr && slot != NullSlot &&
                        (type->code() == TypeCode::Tuple || type->code() == TypeCode::Struct);
    return v;
}

Value Evaluator::keepFresh(slot_t slot, type::Type *type) {
    Value v = keep(slot, type);
    if (type && type::isGCTraced(type->code()) && slot != NullSlot) {
        if (auto *object = rtdata::fromSlot<rtdata::Object *>(slot);
            object != nullptr && object->isCountedAllocation()) {
            object->releaseCount();
        }
    }
    return v;
}

void Evaluator::unsupported(Activation &act, std::string_view what, ExportError::Kind kind) {
    // The source name: a specialization's suffix ("$tspec0") means nothing to the reader.
    const std::string graph = act.graph->name().substr(0, act.graph->name().find('$'));
    throw ExportError(
        isSourceName(graph) ? std::format("in '{}': {}", graph, what) : std::string(what),
        kind);
}

void Evaluator::refuseFaultBoundary(Activation &act, const GCGraph *callee) {
    if (callee == nullptr ||
        callee->exitBehavior() != camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
        return;
    }
    // The one shape the graph's edge check allows to differ from the signature
    // (runtime/graph_edges.cpp): the callee's exit states the `T` its body gives and the call node
    // is typed by the failed form of it. That is a value the export cannot read and a graph it has
    // no node for, so no lower form of it exists: refused at the call, which is the construct the
    // program wrote, rather than evaluated as if the exit were an ordinary one.
    unsupported(
        act,
        "a call of a graph whose exit is a fault boundary cannot be exported: the exit turns a "
        "fault into the failed form of the value, and ONNX has no value that may have failed");
}

void Evaluator::recordFates(GCGraph *g, gc_node_ref_t ref) {
    namespace attr                        = camel::core::attr;
    namespace sem                         = camel::core::sem;
    const attr::AttrSetId set             = g->nodeAttrs(ref);
    const sem::PermissionMask permissions = g->nodePermissions(ref);
    if (set == attr::kNoAttrs && permissions == sem::kNoPermissions) {
        return;
    }
    const uint64_t origin      = g->nodeOrigin(ref);
    const std::string location = locationOf(origin);
    const std::string_view uri = operUriOf(g->view(), ref);
    const std::string where =
        uri.empty()
            ? std::format("node {} of '{}'", static_cast<uint64_t>(ref), g->name())
            : std::format("'{}' (node {} of '{}')", uri, static_cast<uint64_t>(ref), g->name());
    const auto fail = [&](const std::string &what) { throw ExportError(what, location, origin); };

    std::string attrsText;
    for (const attr::Attr &a : attr::entries(set)) {
        const std::string name(attr::keyName(a.key));
        const std::string value   = attr::fateValueText(a.value);
        const std::string spelled = value.empty() ? name : std::format("{}={}", name, value);
        const attr::FateRow *row  = attr::fateOf(name, value);
        if (row == nullptr) {
            fail(
                std::format(
                    "attribute '{}' on {} is not classified: no consumer's fate is recorded for "
                    "it, "
                    "and an attribute a consumer does not name would be dropped silently; add it "
                    "to "
                    "the fate table (camel/core/node_attrs.h) for the interpreter, the dumps, ONNX "
                    "and Tiles",
                    spelled,
                    where));
        }
        if (row->onnx == attr::Fate::Refused) {
            fail(
                std::format(
                    "attribute '{}' on {} cannot be exported: {}",
                    spelled,
                    where,
                    row->note));
        }
        if (row->onnx == attr::Fate::NotOnANode) {
            fail(
                std::format(
                    "attribute '{}' on {} is a declaration fact, not a node attribute; the export "
                    "cannot record it and will not drop it",
                    spelled,
                    where));
        }
        if (!attrsText.empty()) {
            attrsText += ", ";
        }
        attrsText += spelled;
    }

    std::string numericText;
    for (unsigned bit = 0; bit < 16; ++bit) {
        const auto permission = static_cast<sem::Permission>(1u << bit);
        if ((permissions & permission) == 0) {
            continue;
        }
        const std::string_view name = sem::permissionName(permission);
        if (name.empty()) {
            fail(
                std::format(
                    "numeric permission bit {} on {} has no name, so the export cannot record "
                    "which "
                    "relaxation the model was computed under",
                    bit,
                    where));
        }
        const attr::FateRow *row = attr::fateOf(name, "");
        if (row == nullptr || row->onnx == attr::Fate::Refused) {
            fail(
                std::format(
                    "numeric permission '{}' on {} cannot be exported: {}",
                    name,
                    where,
                    row ? row->note : "it is not in the fate table"));
        }
        if (!numericText.empty()) {
            numericText += ", ";
        }
        numericText += name;
    }

    std::string recorded = std::format(
        "graph={} node={} operator={} attrs=\"{}\" numeric=\"{}\"",
        g->name(),
        static_cast<uint64_t>(ref),
        uri.empty() ? "?" : std::string(uri),
        attrsText,
        numericText);
    if (!location.empty()) {
        recorded += std::format(" location={}", location);
    }
    emitter_.addMetadata(
        std::format("camel.node.{}", emitter_.metadata().size() + 1),
        std::move(recorded));
}

Value Evaluator::evalNode(Activation &act, gc_node_ref_t ref) {
    auto *g    = act.graph;
    const auto *n = g->node(ref);
    // Bound from outside: parameters, and the captured values of a closure being called.
    if (auto bound = act.ports.find(ref); bound != act.ports.end()) {
        return bound->second;
    }
    recordFates(g, ref);
    // Two questions here are the record's, not the view's, and the difference is the whole point:
    // the refusal below prints the number the record holds, and a number no live build writes (2,
    // 3, 4, 5, 7, 12, 14) is refused rather than folded to `Data` -- which is what the view answers
    // for it, and exporting such a record as a constant would be a change of meaning, not of
    // channel. So the record is asked whether it holds one of the ten live kinds; the dispatch is
    // the view's.
    const camel::runtime::GCNodeKind stored = n->kind;
    if (camel::graph::liveKindName(stored).empty()) {
        unsupported(
            act,
            std::format("graph node kind {} has no export semantics", static_cast<int>(stored)));
    }
    switch (g->view().kindOf(ref)) {
    case camel::graph::NodeKind::Data: {
        const auto index = n->dataIndex;
        if (index >= 0) {
            unsupported(act, "DATA node without a static value");
        }
        const slot_t slot = g->staticArea()->get<slot_t>(static_cast<size_t>(-index));
        type::Type *ty    = g->staticDataType()->typeAt(static_cast<size_t>(-index));
        Value v           = Value::constant(slot, ty ? ty : n->dataType());
        // A DATA node's slot is a constant of the graph's static area: it is a tuple or struct
        // there, so its fields are readable through the slot.
        v.slotIsAggregate = v.ty != nullptr &&
                            (v.ty->code() == TypeCode::Tuple || v.ty->code() == TypeCode::Struct);
        if (auto it = names_.find(slot); it != names_.end()) {
            v.label = it->second;
        } else if (const std::string_view named = g->nodeName(ref); !named.empty()) {
            // A struct field the optimizer folded to a constant keeps its field name on the node.
            v.label = std::string(named);
        }
        return v;
    }
    case camel::graph::NodeKind::Port: {
        auto it = act.ports.find(ref);
        if (it == act.ports.end()) {
            // Which parameter, and where it sits in the graph whose body is being exported: a
            // `with` parameter is bound before the ordinary ones, so its position says which kind
            // this is, and the counts say whether the activation was built short.
            const auto portsOf = [](const auto &list) { return std::to_string(list.size()); };
            unsupported(
                act,
                std::format(
                    "unbound parameter: the {} port of '{}' (with ports: {}, ordinary ports: {}) "
                    "has no value in this activation ({} bound); a body reached through a "
                    "captured `with` parameter is handed its captures before its ordinary "
                    "arguments",
                    static_cast<uint64_t>(ref),
                    act.graph->name(),
                    portsOf(act.graph->withPorts()),
                    portsOf(act.graph->normPorts()),
                    act.ports.size()));
        }
        return it->second;
    }
    case camel::graph::NodeKind::Gate: {
        // A gate forwards its first ordinary input; the rest are the waits it keeps alive.
        return eval(act, camel::runtime::forwardedInputOf(*g, ref));
    }
    case camel::graph::NodeKind::Oper:
        return evalOper(act, ref);
    case camel::graph::NodeKind::Bind:
        return evalBind(act, ref);
    case camel::graph::NodeKind::Pick:
        return evalBranch(act, ref);
    case camel::graph::NodeKind::Func:
        return evalCall(act, ref);
    case camel::graph::NodeKind::Call:
        return evalIndirectCall(act, ref);
    case camel::graph::NodeKind::Loop:
        // The source's structured loop is an ONNX Loop (design principles 4.3): its state is
        // what the Loop carries, its sequence is the trip count (see evalLoopNode).
        return evalLoopNode(act, ref);
    case camel::graph::NodeKind::Each:
        // The source's repetition over an array's elements -- a comprehension, once the array
        // kernels are gone -- is emitted round by round (see evalEachNode).
        return evalEachNode(act, ref);
    case camel::graph::NodeKind::Join:
        unsupported(act, "JOIN nodes have no ONNX export semantics");
        return Value{};
    }
}

Value Evaluator::evalCast(Activation &act, gc_node_ref_t ref, Value src) {
    auto *g                 = act.graph;
    type::Type *const target   = g->node(ref)->dataType();
    const gc_node_ref_t source = g->normInputsOf(ref).front();
    // `e as T` is a checked conversion. Of a constant it is performed now. Of a tensor that
    // depends on the model input it is an assertion about element type and shape, and an ONNX
    // model checks none when it runs: it is exported (as nothing) only when what is known of
    // the value at export time already proves it, and refused otherwise.
    if (src.isConstant()) {
        try {
            const slot_t converted = target->castSlotFrom(src.slot, src.ty);
            // Which conversions build a value and which hand the source's own value on: an array
            // from a non-array, a collection from an array, and a tagged form crossing into a
            // different value are the fresh ones. Everything else (a rank-zero array's element,
            // a cell's or a retyped failed value's same object, a conversion to the value's own
            // type) is the source's value borrowed. A fresh value leaves its producer's count
            // with the export; a borrowed one is only pinned.
            const bool fresh = target->code() == TypeCode::Array
                                   ? src.ty == nullptr || src.ty->code() != TypeCode::Array
                               : type::asCollectionType(target) != nullptr
                                   ? src.ty != nullptr && src.ty->code() == TypeCode::Array
                                   : target->code() == TypeCode::Tuple &&
                                         static_cast<type::TupleType *>(target)->isTagged() &&
                                         converted != src.slot && converted != NullSlot;
            return fresh ? keepFresh(converted, target) : keep(converted, target);
        } catch (const core::error::RuntimeFault &fault) {
            // What the conversion says itself ("conversion to 'T' failed: ...").
            unsupported(
                act,
                std::format(
                    "this conversion of a constant always fails: {}",
                    fault.formatArgs().empty() ? std::string(fault.what())
                                               : fault.formatArgs().front()));
        }
    }
    // A CAST between two struct types of one layout moves nothing (design principles 7.1 and
    // 7.2): an anonymous struct value entering a named type whose fields are written in the
    // same order, or an `as` between two named types whose declarations agree. The export-time
    // aggregate already holds the fields in that order, so it becomes a value of the target
    // type and writes no ONNX node. A conversion that reorders the fields is the front end's
    // FILL (the builder's struct conversion), not a CAST; a CAST whose two struct types do not
    // correspond falls through to the refusal below.
    if (target->code() == TypeCode::Struct) {
        type::Type *from = g->node(source)->dataType();
        if (from != nullptr && from->code() == TypeCode::Struct &&
            target->castSafetyFrom(from) == type::CastSafety::Safe) {
            auto *targetStruct = static_cast<type::StructType *>(target);
            if (!src.isAggregate() || src.fields.size() != targetStruct->size()) {
                unsupported(
                    act,
                    std::format(
                        "cast of a model-dependent value to '{}': the value does not hold one "
                        "element per field",
                        target->toString()));
            }
            return Value::aggregate(target, std::move(src.fields));
        }
    }
    if (tensor::isTensorType(target)) {
        const TensorFacts facts = factsOf(src);
        type::Type *known       = src.form == Value::Form::Tensor
                                      ? tensor::ops::tensorOf(facts)
                                      : inferenceTypeOf(src);
        type::Type *declared    = g->node(source)->dataType();
        const auto safety       = target->castSafetyFrom(known);
        if (safety == type::CastSafety::Safe ||
            (declared && target->castSafetyFrom(declared) == type::CastSafety::Safe)) {
            return src;
        }
        const std::string have = known ? known->toString() : std::string("a value of unknown type");
        if (safety == type::CastSafety::Forbidden) {
            unsupported(
                act,
                std::format(
                    "this conversion to '{}' always fails: for the exported inputs the value "
                    "is a '{}'",
                    target->toString(),
                    have));
        }
        unsupported(
            act,
            std::format(
                "the conversion to '{}' of a value that depends on the model input cannot be "
                "checked when the model is exported: the value is only known to be a '{}', and "
                "an ONNX model does not check a shape or an element type when it runs. Convert "
                "to a type that leaves open what the inputs leave open (write `?` or a dimension "
                "name "
                "where a dimension is not known), or export with inputs that fix it",
                target->toString(),
                have));
    }
    if (src.form == Value::Form::Scalar && tensor::isSupportedTensorScalar(target->code())) {
        const TypeCode code = target->code();
        return Value::symbolicScalar(
            emitter_.node(
                "Cast",
                {src.name},
                {Attribute::makeInt("to", static_cast<int64_t>(elemTypeOf(code)))}),
            target);
    }
    unsupported(act, std::format("cast of a model-dependent value to '{}'", target->toString()));
}

// ---------------------------------------------------------------- tail recursion as a Loop
//
// Simplification inlines every call that is not recursive and unrolls a recursion whose depth
// is known at export time. A call that is left is a recursion whose depth depends on the model
// input. When every recursive call is the last thing its path does (tail position), the
// function is a loop over its arguments:
//
//     state = arguments
//     do { (again, state) = one evaluation of the body at state } while (again)
//     result = the value the body returns at the final state
//
// and that is an ONNX Loop whose carried values are the arguments that change. The body is the
// function's own graph evaluated once with the carried arguments as inputs. Its decision tree
// (the branches that separate "return" from "call again") is merged with Where instead of If:
// both sides are evaluated and the condition selects, which is the same value because every
// exported operator is pure and total. Branches without a recursive call stay Ifs. The result is
// computed once more after the Loop, at the final state, so no carried value needs an initial
// result of a known shape.
//
// The function may return several values: a tuple or struct (nested) whose leaves are tensors
// and scalars (float, int, bool), each a carried value or computed from them where the
// recursion returns. The result is handled leaf by leaf (mergeOutcomes), so a counter comes out
// as the int64 scalar it is.
//
// Refused, with a diagnostic: a recursive call that is not in tail position, a carried value
// whose dtype or shape changes between iterations, a tuple, struct or array argument that
// changes, a result leaf that is neither a tensor nor a scalar (a function, an int array built
// from model-dependent values), a recursion that never returns.

namespace {

/// Whether a call chain leads from `from` to `to`. The walk starts at `from` and compares the
/// callee of every FUNC node it meets with `to`, so `from` itself is never an answer: `to` being
/// `from` asks whether a chain of calls comes back to it, not whether it exists. "Reachable" here
/// means "a call leads to it", which is why this is not the program's own closure:
/// `Program::reachableFrom` answers what the program *keeps*, counts its roots as answers (a graph
/// reaches itself trivially there), and walks refs and rule graphs as well as callees.
///
/// No caller asks about `from` itself: the recursion question decides a direct self-call at its
/// call site and asks this walk only about graphs strictly farther than the one it starts at
/// (`callsItself`), so the root-inclusion difference between the two closures never decides an
/// answer here.
bool callReaches(const camel::runtime::Program &program, const GCGraph *from, const GCGraph *to) {
    std::unordered_set<const GCGraph *> seen;
    std::vector<const GCGraph *> work{from};
    while (!work.empty()) {
        const auto *g = work.back();
        work.pop_back();
        if (g == nullptr || !seen.insert(g).second || !g->hasNodePayload()) {
            continue;
        }
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            if (*it == nullptr || g->view().kindOf(it.ref()) != camel::graph::NodeKind::Func) {
                continue;
            }
            const auto *callee = program.calleeOf(program.enclosingTable(*g), *g, it.ref());
            if (callee == to) {
                return true;
            }
            work.push_back(callee);
        }
    }
    return false;
}

/// Whether calls from `callee` come back to it. A direct call of itself is decided here, at the
/// call site; the walk above is asked only about the strictly farther graphs, so no question is
/// "does this graph reach itself" and a closure that counts its roots as answers (the program's
/// own) would give the same answers to the questions this asks.
bool callsItself(const camel::runtime::Program &program, const GCGraph *callee) {
    if (callee == nullptr || !callee->hasNodePayload()) {
        return false;
    }
    for (auto it = callee->nodes().begin(); it != callee->nodes().end(); ++it) {
        if (*it == nullptr || callee->view().kindOf(it.ref()) != camel::graph::NodeKind::Func) {
            continue;
        }
        const auto *next = program.calleeOf(program.enclosingTable(*callee), *callee, it.ref());
        if (next == callee || (next != nullptr && callReaches(program, next, callee))) {
            return true;
        }
    }
    return false;
}

/// A call site that makes a recursion a tree: a graph reachable from `root` that calls its own
/// recursion in two places on one path (two calls that are not the alternative arms of a
/// branch). Returns the graph and the second such call, or nothing.
std::optional<std::pair<const GCGraph *, gc_node_ref_t>>
findTreeRecursion(const camel::runtime::Program &program, const GCGraph *root) {
    std::unordered_set<const GCGraph *> seen;
    std::vector<const GCGraph *> work{root};
    while (!work.empty()) {
        const auto *g = work.back();
        work.pop_back();
        if (g == nullptr || !seen.insert(g).second || !g->hasNodePayload()) {
            continue;
        }
        std::unordered_set<gc_node_ref_t> arms;
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            if (*it != nullptr && g->view().isBranchValue(it.ref())) {
                for (gc_node_ref_t arm : g->view().armResultsOf(it.ref())) {
                    arms.insert(arm);
                }
            }
        }
        size_t recursive = 0;
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            if (*it == nullptr || g->view().kindOf(it.ref()) != camel::graph::NodeKind::Func) {
                continue;
            }
            const auto *callee = program.calleeOf(program.enclosingTable(*g), *g, it.ref());
            work.push_back(callee);
            if (arms.contains(it.ref())) {
                continue;
            }
            if ((callee == g || callReaches(program, callee, g)) && ++recursive == 2) {
                return std::pair{g, it.ref()};
            }
        }
    }
    return std::nullopt;
}

/// A call that closes a call cycle: a graph reachable from `root` and a call in it of a
/// function from which that graph is called again. Nothing when no function is recursive.
std::optional<std::pair<const GCGraph *, gc_node_ref_t>>
findRecursiveCall(const camel::runtime::Program &program, const GCGraph *root) {
    std::unordered_set<const GCGraph *> seen;
    std::vector<const GCGraph *> work{root};
    while (!work.empty()) {
        const auto *g = work.back();
        work.pop_back();
        if (g == nullptr || !seen.insert(g).second || !g->hasNodePayload()) {
            continue;
        }
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            if (*it == nullptr || g->view().kindOf(it.ref()) != camel::graph::NodeKind::Func) {
                continue;
            }
            const auto *callee = program.calleeOf(program.enclosingTable(*g), *g, it.ref());
            if (callee == g || callReaches(program, callee, g)) {
                return std::pair{g, it.ref()};
            }
            work.push_back(callee);
        }
    }
    return std::nullopt;
}

/// Size of what is reachable from `root` by direct calls: graphs, nodes, direct and indirect
/// calls, branches. For CAMEL_ONNX_PREP_STATS (how much the export's own simplification does).
std::string reachableStats(const camel::runtime::Program &program, const GCGraph *root) {
    size_t graphs = 0, nodes = 0, direct = 0, indirect = 0, branches = 0;
    std::unordered_set<const GCGraph *> seen;
    std::vector<const GCGraph *> work{root};
    while (!work.empty()) {
        const auto *g = work.back();
        work.pop_back();
        if (g == nullptr || !seen.insert(g).second || !g->hasNodePayload()) {
            continue;
        }
        ++graphs;
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            if (*it == nullptr) {
                continue;
            }
            ++nodes;
            // The iterator skips a removed record, and the kind asked about is the view's; the
            // eleven are written out so a kind added later stops the build here (-Wswitch).
            switch (g->view().kindOf(it.ref())) {
            case camel::graph::NodeKind::Func:
                ++direct;
                work.push_back(program.calleeOf(program.enclosingTable(*g), *g, it.ref()));
                break;
            case camel::graph::NodeKind::Call:
                ++indirect;
                break;
            case camel::graph::NodeKind::Pick:
                ++branches;
                break;
            case camel::graph::NodeKind::Data:
            case camel::graph::NodeKind::Port:
            case camel::graph::NodeKind::Oper:
            case camel::graph::NodeKind::Bind:
            case camel::graph::NodeKind::Gate:
            case camel::graph::NodeKind::Loop:
            case camel::graph::NodeKind::Each:
            case camel::graph::NodeKind::Join:
                break;
            }
        }
    }
    return std::format(
        "{{\"graphs\":{},\"nodes\":{},\"direct_calls\":{},\"indirect_calls\":{},\"branches\":{}}}",
        graphs,
        nodes,
        direct,
        indirect,
        branches);
}

/// The same export-time value: one constant, or one symbolic value by name.
bool sameValue(const Value &a, const Value &b) {
    if (a.isConstant() != b.isConstant()) {
        return false;
    }
    if (a.isConstant()) {
        return a.slot == b.slot && a.ty == b.ty;
    }
    if (a.isClosure() || b.isClosure()) {
        if (!a.isClosure() || !b.isClosure() || a.closureKind != b.closureKind ||
            a.closureRef != b.closureRef || a.slot != b.slot || a.name != b.name ||
            a.fields.size() != b.fields.size()) {
            return false;
        }
        for (size_t i = 0; i < a.fields.size(); ++i) {
            if (!sameValue(a.fields[i], b.fields[i])) {
                return false;
            }
        }
        return true;
    }
    if (a.isAggregate() != b.isAggregate()) {
        return false;
    }
    if (a.isAggregate()) {
        if (a.fields.size() != b.fields.size()) {
            return false;
        }
        for (size_t i = 0; i < a.fields.size(); ++i) {
            if (!sameValue(a.fields[i], b.fields[i])) {
                return false;
            }
        }
        return true;
    }
    return a.form == b.form && !a.name.empty() && a.name == b.name;
}

/// Whether a value is, or holds, a function kept as an export-time value.
bool holdsClosure(const Value &v) {
    if (v.isClosure()) {
        return true;
    }
    if (v.isAggregate()) {
        return std::ranges::any_of(v.fields, holdsClosure);
    }
    return false;
}

/// Whether a value is, or holds, a function that `evalFill` left deferred (an aggregate element
/// of function type that nothing has called yet): it has no value until it is evaluated with
/// functions kept as values. A branch whose arm yields such a value must be merged eagerly too,
/// or the merged function element would be a placeholder and the call of it would fail.
bool holdsDeferredClosure(const Value &v) {
    if (isDeferredClosure(v)) {
        return true;
    }
    if (v.isAggregate()) {
        return std::ranges::any_of(v.fields, holdsDeferredClosure);
    }
    return false;
}

/// Whether two struct types spell the same value layout. A named type and the anonymous type of
/// its fields, written in the declaration's order, are one representation: a value of the
/// anonymous type enters the named one by an identity CAST (design principles 7.2), and the two
/// may meet where a branch's arms are typed (a returned literal next to a recursive call's
/// result). Two named types are different types even when their fields agree.
bool sameStructRepresentation(type::Type *a, type::Type *b) {
    if (a == b) {
        return true;
    }
    if (a == nullptr || b == nullptr || a->code() != TypeCode::Struct ||
        b->code() != TypeCode::Struct) {
        return false;
    }
    auto *sa = static_cast<type::StructType *>(a);
    auto *sb = static_cast<type::StructType *>(b);
    if (sa->named() == sb->named()) {
        return false;
    }
    type::StructType *named = sa->named() ? sa : sb;
    type::StructType *other = sa->named() ? sb : sa;
    return named->castSafetyFrom(other) == type::CastSafety::Safe;
}

/// The leaves of a value: itself, or the elements of a tuple / struct, depth first. A constant of
/// an aggregate's type is read through its slot only when the value says that slot is an aggregate
/// this export materialised (`Value::slotIsAggregate`, set by whoever built it); otherwise it is
/// one leaf, because a value of a struct's type that is not a struct (a tangent of one) has no
/// fields to give and its slot is not an object to read.
void flattenValue(const Value &v, std::vector<Value> &leaves) {
    if (typeHasNoFields(v.ty)) {
        return; // an empty struct has no leaves: there is nothing to carry
    }
    if (v.isAggregate()) {
        for (const Value &field : v.fields) {
            flattenValue(field, leaves);
        }
        return;
    }
    if (v.isConstant() && v.ty && v.slot != NullSlot && v.slotIsAggregate &&
        (v.ty->code() == TypeCode::Tuple || v.ty->code() == TypeCode::Struct)) {
        for (const Value &field : elementsOf(v.slot, v.ty)) {
            flattenValue(field, leaves);
        }
        return;
    }
    leaves.push_back(v);
}

/// A value of the structure of `like` with `leaves` in flattenValue's order.
Value rebuildValue(const Value &like, std::span<const Value> leaves, size_t &next) {
    if (typeHasNoFields(like.ty)) {
        return Value::aggregate(like.ty, {}); // no leaf was carried for it; rebuild it from nothing
    }
    if (like.isAggregate()) {
        std::vector<Value> fields;
        for (const Value &field : like.fields) {
            fields.push_back(rebuildValue(field, leaves, next));
        }
        return Value::aggregate(like.camelType, std::move(fields));
    }
    if (like.isConstant() && like.ty && like.slot != NullSlot && like.slotIsAggregate &&
        (like.ty->code() == TypeCode::Tuple || like.ty->code() == TypeCode::Struct)) {
        std::vector<Value> fields;
        for (const Value &field : elementsOf(like.slot, like.ty)) {
            fields.push_back(rebuildValue(field, leaves, next));
        }
        return Value::aggregate(like.ty, std::move(fields));
    }
    return leaves[next++];
}

/// A value that stands in for a type: the fields the type names, each standing in for its own
/// type, and a leaf for a type that is one tensor. It exists so that a caller that has only a type
/// -- a loop's collection slot, which the loop's own type names, with no value in hand -- can still
/// ask `flattenValue` where the fields are: the stand-in is walked by that one statement of the
/// order, so this adds no second rule about which field is which column. Each leaf carries its own
/// type (`ty`), which is what a scan column's dtype and shape come from, and its `label` is the
/// field path from the root (`w`, `outer.w`), which is what the column is named after.
Value standingInFor(type::Type *ty, std::string prefix = {}) {
    if (ty == nullptr) {
        return Value::constant(NullSlot, nullptr);
    }
    const type::TypeCode code = ty->code();
    if (code == TypeCode::Tuple) {
        auto *tupleType = static_cast<type::TupleType *>(ty);
        std::vector<Value> fields;
        for (size_t i = 0; i < tupleType->size(); ++i) {
            fields.push_back(standingInFor(tupleType->typeAt(i), prefix));
        }
        return Value::aggregate(ty, std::move(fields));
    }
    if (code == TypeCode::Struct) {
        auto *structType = static_cast<type::StructType *>(ty);
        std::vector<Value> fields;
        for (size_t i = 0; i < structType->size(); ++i) {
            const std::string name(structType->fieldName(i));
            const std::string path = prefix.empty() ? name : prefix + "." + name;
            Value field            = standingInFor(structType->typeAt(i), path);
            field.label            = path;
            fields.push_back(std::move(field));
        }
        return Value::aggregate(ty, std::move(fields));
    }
    Value leaf = Value::constant(NullSlot, ty);
    leaf.label = prefix;
    return leaf;
}

/// Whether a value is one a Loop can keep as a state, by its kind: a tensor (any rank, whatever
/// the type states about its shape), or a numeric / bool scalar. A tensor state is carried as a
/// tensor, so its extent is the same on every round; a value the body grows -- an array it appends
/// to or concatenates -- has no such extent, and the way a Loop carries one is a sequence, which
/// this exporter does not build yet. The checks that know both the state and the body's next value
/// ask that fact where both are in hand (`shapeIsKept`, `emitLoop`'s body): a rank-1 value whose
/// length the type leaves open is kept when the body keeps its length, and the type printer's `[]`
/// spelling decides nothing.
bool isCarriable(const Value &v) {
    if (v.isSymbolic()) {
        // A sequence is carried as `sequence` (not as a tensor of a fixed shape): its length is the
        // run's, which is exactly what a Loop cannot keep fixed. The carry path in
        // `emitLoopScanning` states the type, and the body gives the next sequence, so no
        // `Identity` wraps it.
        return v.form == Value::Form::Tensor || v.form == Value::Form::Scalar ||
               v.form == Value::Form::Sequence;
    }
    if (v.ty == nullptr) {
        return false;
    }
    if (tensor::isSupportedTensorScalar(v.ty->code())) {
        return true;
    }
    return tensor::isTensorType(v.ty);
}

/// Whether the model can hold `v` as a value a Loop carries: a tensor or a scalar, or an int
/// array the model writes as an int64 vector, whose dtype and shape its facts state. The kind
/// alone is not the criterion: an int array is carried like a tensor exactly when its facts state
/// a shape and the checks that know both values (`shapeIsKept`, the two paths' facts) found that
/// the body keeps it; a value the body grows states neither, and a sequence is how a Loop carries
/// one -- which this exporter does not build yet.
bool carriesAsTensor(const Value &v) {
    if (isCarriable(v)) {
        return true;
    }
    const TensorFacts facts = factsOf(v);
    return v.isSymbolic() && v.form == Value::Form::IntArray && facts.dtype.has_value() &&
           facts.shape.has_value();
}

/// The operators that grow an array's length: the body appends one element or concatenates two
/// arrays. The value facts say the same thing whenever the expression can be computed at
/// export time; this is what answers for one that cannot, because the model has no lowering for an
/// array whose length a run-time value decides (`:struct/append_arr` on a symbolic array).
bool growsItsExtent(const graph::GraphView &g, graph::NodeRef ref) {
    std::unordered_set<graph::NodeRef> seen{ref};
    std::vector<graph::NodeRef> work{ref};
    while (!work.empty()) {
        const graph::NodeRef node = work.back();
        work.pop_back();
        if (growsArrayExtent(operIdOf(g, node))) {
            return true;
        }
        // The two input runs are one edge kind on the view (`predecessors`, Data); the set this
        // walk reaches is the one the two runs named apart.
        for (const graph::NodeRef input : g.predecessors(node, graph::EdgeKind::Data)) {
            if (seen.insert(input).second) {
                work.push_back(input);
            }
        }
    }
    return false;
}

/// The shape a Loop states for a tensor state whose initial value `before` and body output `next`
/// both state a dtype. The model carries the state as one tensor, so the two must have the same
/// dtype and rank, and no extent may be written as a number unless both state it: a dimension the
/// initial value leaves open and the body states (or the other way round) is left open in the
/// Loop's statement, because the value the Loop carries need not have that extent on every round
/// -- the initial value may be of another length, and a round may hand back another -- and ONNX
/// states an extent it knows no number for as one unknown extent. A dimension both state, as
/// different numbers, is a state whose length changes from one round to the next, which would
/// take a sequence, and this exporter does not build one yet.
bool keptStateShape(
    const Value &before, const Value &next, tensor::StaticShape &shape, std::string &why) {
    const TensorFacts in = factsOf(before), out = factsOf(next);
    if (!in.dtype || !out.dtype) {
        why = "it has no element type the model can state";
        return false;
    }
    if (in.dtype != out.dtype) {
        why = "its element type changes from one call of the recursion to the next";
        return false;
    }
    if (!in.shape || !out.shape) {
        why = "its length changes from one round of the recursion to the next";
        return false;
    }
    if (in.shape->size() != out.shape->size()) {
        why = "its rank changes from one call of the recursion to the next";
        return false;
    }
    tensor::StaticShape kept;
    kept.reserve(in.shape->size());
    for (size_t d = 0; d < in.shape->size(); ++d) {
        const std::optional<int64_t> &was = (*in.shape)[d];
        const std::optional<int64_t> &now = (*out.shape)[d];
        if (was && now && *was != *now) {
            why = "its length changes from one round of the recursion to the next";
            return false;
        }
        if (was && now) {
            kept.push_back(*was);
        } else {
            kept.push_back(std::nullopt);
        }
    }
    shape = std::move(kept);
    return true;
}

/// Whether a Loop can keep the value the body gives the recursive call in the place of `before`:
/// the model carries a state as a tensor, so its dtype and rank must be the same, and no extent
/// both state may differ (`keptStateShape`). An extent only one of them states is left open in
/// the Loop's statement rather than written as a number; a value the body grows, or one whose
/// dtype or rank changes, would take a sequence, which this exporter does not build yet.
bool shapeIsKept(const Value &before, const Value &next, std::string &why) {
    if (!before.isSequence() && !next.isSequence()) {
        tensor::StaticShape shape;
        return keptStateShape(before, next, shape, why);
    }
    const TensorFacts in = factsOf(before), out = factsOf(next);
    if (!in.dtype || !out.dtype) {
        why = "it has no element type the model can state";
        return false;
    }
    if (in.dtype != out.dtype) {
        why = "its element type changes from one call of the recursion to the next";
        return false;
    }
    if (!in.shape || !out.shape || *in.shape != *out.shape) {
        why = "its length changes from one round of the recursion to the next";
        return false;
    }
    return true;
}

/// What a value that a Loop cannot carry is, for a diagnostic: an array, a string, a function.
std::string valueKind(const Value &leaf) {
    if (leaf.isClosure() ||
        (leaf.isConstant() && leaf.ty && leaf.ty->code() == TypeCode::Function)) {
        return "a function";
    }
    if (leaf.isSymbolic() && leaf.form == Value::Form::IntArray) {
        return "an int array whose elements depend on the model input";
    }
    if (leaf.isConstant() && leaf.ty) {
        return std::format("a value of type '{}'", leaf.ty->toString());
    }
    return "a value that is neither a tensor nor a scalar";
}

/// A symbolic value named `name` with the form, dtype and shape of `like`.
Value placeholderLike(const Value &like, std::string name) {
    if (type::Type *scalar = scalarCamelTypeOf(like)) {
        return Value::symbolicScalar(std::move(name), scalar);
    }
    const TensorFacts facts = factsOf(like);
    if (like.isSequence()) {
        // A sequence keeps its form through a placeholder: the dtype and shape are the element's
        // and the Loop's state input/output has to say `sequence`, not tensor.
        return Value::symbolicSequence(std::move(name), *facts.dtype, facts.shape);
    }
    return Value::symbolic(std::move(name), facts.dtype, facts.shape);
}

/// The values a Loop carries for one argument
/// (docs/internals/operators.cn.md 6): the value itself when it is a tensor
/// or a scalar, and the leaves of a struct or tuple in the order `flattenValue`
/// gives them. False when there is nothing to carry (no leaf, or a leaf that a Loop cannot
/// carry: an array, a string, a function). The leaf order is the type's declaration order, so
/// the rebuilt value has the layout the program wrote.
bool carriableLeaves(const Value &v, std::vector<Value> &leaves) {
    leaves.clear();
    flattenValue(v, leaves);
    if (leaves.empty()) {
        return false;
    }
    return std::ranges::all_of(leaves, [](const Value &leaf) { return isCarriable(leaf); });
}

/// The name of part `index` of an aggregate of type `ty`, for naming a leaf after its path.
std::string partName(type::Type *ty, size_t index) {
    if (ty == nullptr) {
        return std::to_string(index);
    }
    if (ty->code() == TypeCode::Struct) {
        auto *strct = static_cast<type::StructType *>(ty);
        if (index < strct->size()) {
            return std::string(strct->fieldName(index));
        }
    }
    return std::to_string(index);
}

/// `path` with the child `name` under it; the root has no separator of its own.
std::string childPath(const std::string &path, std::string_view separator, const std::string &name) {
    return path.empty() ? name : path + std::string(separator) + name;
}

/// The paths of the leaves `flattenValue` yields, in the same order: "w", "deep_h", "0". A Loop's
/// state input is named after the path it rebuilds, so the emitted graph reads like the struct.
/// A diagnostic names them the way the programme writes them, with `separator` of ".": the path
/// convention of include/camel/core/type/tree.h.
void leafPaths(const Value &v,
               std::string path,
               std::vector<std::string> &out,
               std::string_view separator = "_") {
    if (typeHasNoFields(v.ty)) {
        return; // flattenValue yields no leaf here; a path for one would name a leaf that is not
                // there
    }
    if (v.isAggregate()) {
        for (size_t i = 0; i < v.fields.size(); ++i) {
            leafPaths(
                v.fields[i],
                childPath(path, separator, partName(v.camelType, i)),
                out,
                separator);
        }
        return;
    }
    if (v.isConstant() && v.ty && v.slot != NullSlot && v.slotIsAggregate &&
        (v.ty->code() == TypeCode::Tuple || v.ty->code() == TypeCode::Struct)) {
        const std::vector<Value> fields = elementsOf(v.slot, v.ty);
        for (size_t i = 0; i < fields.size(); ++i) {
            leafPaths(fields[i], childPath(path, separator, partName(v.ty, i)), out, separator);
        }
        return;
    }
    out.push_back(std::move(path));
}

/// Whether a type states no length for a one-dimensional array — `int[]`, the shape the type
/// printer spells without an extent. Only a diagnostic names a value this way: whether a Loop can
/// keep it is a fact about the loop body, not what its type says.
bool lengthIsOpen(const type::Type *ty) {
    const auto *array = type::asArrayType(ty);
    return array != nullptr && !array->anyRank() && array->extents().size() == 1 &&
           array->extents()[0].isUnknown();
}

/// One leaf, spelled for a diagnostic: what it is, and where it sits in the carried value when
/// it is not the value itself (`the leaf 'xs', a value of type 'int[]'`).
std::string spelledLeaf(const Value &leaf, const std::string &place) {
    if (place.empty()) {
        return valueKind(leaf);
    }
    return std::format("the leaf '{}', {}", place, valueKind(leaf));
}

/// The index of the first leaf `flattenValue` gives that `isCarriable` refuses, with its place in
/// `places` (the same order); `size_t(-1)` when every leaf is carriable.
size_t refusedLeafAt(const std::vector<Value> &leaves,
                     const std::vector<std::string> &places,
                     std::string &place) {
    for (size_t i = 0; i < leaves.size(); ++i) {
        if (!isCarriable(leaves[i])) {
            place = i < places.size() ? places[i] : std::string();
            return i;
        }
    }
    return size_t(-1);
}

/// What prevents `v` from being carried, named by its first offending leaf (a struct that holds
/// an array is refused for the array, not for the struct), with the leaf's place in `v`.
std::string carriedKind(const Value &v) {
    std::vector<Value> leaves;
    std::vector<std::string> places;
    flattenValue(v, leaves);
    leafPaths(v, "", places, ".");
    std::string place;
    const size_t at = refusedLeafAt(leaves, places, place);
    return at == size_t(-1) ? valueKind(v) : spelledLeaf(leaves[at], place);
}

/// The noun a diagnostic uses for an array the body grows, by its element type: `an int array`
///, `a float array`, and the
/// element type's own name for anything else. This spells the *declared* type, not `valueKind`:
/// valueKind's branches stay in the order it has, and the declared type is what names the leaf.
std::string arrayKindName(const type::Type *array) {
    const auto *arr = type::asArrayType(array);
    if (arr == nullptr) {
        return std::format("a value of type '{}'", array->toString());
    }
    switch (arr->elemType()->code()) {
        case TypeCode::Int32:
        case TypeCode::Int64:
            return "an int array";
        case TypeCode::Float16:
        case TypeCode::BFloat16:
        case TypeCode::Float32:
        case TypeCode::Float64:
            return "a float array";
        case TypeCode::Bool:
            return "a boolean array";
        default:
            return std::format("an array of '{}'", arr->elemType()->toString());
    }
}

/// How a diagnostic names the value of an argument the body grows: the first leaf of the declared
/// type of the parameter whose length that declaration leaves open (`an int array` — a struct says
/// which field), or the value as `carriedKind` spells it. The declaration is what names the leaf:
/// by the time the body is evaluated the value is a placeholder, and a placeholder says nothing
/// about the shape of what it stands for. The growth itself is the fact about the body
/// (`growsItsExtent`).
std::string growingLeafName(const type::Type *declared, const Value &v) {
    if (declared != nullptr) {
        if (lengthIsOpen(declared)) {
            return arrayKindName(declared);
        }
        if (declared->code() == TypeCode::Struct) {
            auto *strct = static_cast<const type::StructType *>(declared);
            for (size_t i = 0; i < strct->size(); ++i) {
                type::Type *field = strct->typeAt(i);
                if (lengthIsOpen(field)) {
                    return std::format("the leaf '{}', {}", strct->fieldName(i), arrayKindName(field));
                }
            }
        }
    }
    return carriedKind(v);
}

/// `like`, rebuilt from placeholders named after `hint` in `carriableLeaves`' order: one
/// placeholder per leaf, and the aggregate reads them as its fields. A Loop's state input is
/// such a value; the executor keeps the leaves and the program keeps seeing the struct.
Value placeholderState(const Value &like, std::string_view hint, Emitter &emitter) {
    std::vector<Value> leaves;
    if (!carriableLeaves(like, leaves)) {
        return placeholderLike(like, emitter.fresh(hint));
    }
    if (leaves.size() == 1 && isCarriable(like)) {
        return placeholderLike(like, emitter.fresh(hint));
    }
    std::vector<std::string> paths;
    leafPaths(like, std::string(hint), paths);
    if (paths.size() != leaves.size()) {
        paths.clear();
        for (size_t i = 0; i < leaves.size(); ++i) {
            paths.push_back(std::format("{}_{}", hint, i));
        }
    }
    std::vector<Value> placeholders;
    placeholders.reserve(leaves.size());
    for (size_t i = 0; i < leaves.size(); ++i) {
        placeholders.push_back(placeholderLike(leaves[i], emitter.fresh(paths[i])));
    }
    size_t next = 0;
    return rebuildValue(like, placeholders, next);
}

} // namespace

bool Evaluator::nodeReachesCall(const GCGraph *g, gc_node_ref_t ref, const GCGraph *target) {
    std::unordered_set<gc_node_ref_t> seen{ref};
    std::vector<gc_node_ref_t> work{ref};
    while (!work.empty()) {
        const gc_node_ref_t node = work.back();
        work.pop_back();
        if (g->view().kindOf(node) == camel::graph::NodeKind::Func) {
            const auto *callee = programOf(g).calleeOf(programOf(g).enclosingTable(*g), *g, node);
            if (callee == target || callReaches(programOf(g), callee, target)) {
                return true;
            }
        }
        for (const auto inputs : {g->normInputsOf(node), g->withInputsOf(node)}) {
            for (gc_node_ref_t input : inputs) {
                if (seen.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
    }
    return false;
}

std::vector<Value> Evaluator::callArguments(Activation &act, gc_node_ref_t site, GCGraph *callee) {
    auto *g      = act.graph;
    const auto with = g->withInputsOf(site);
    const auto norm = g->normInputsOf(site);
    // A direct call hands the callee's captures as trailing context arguments, after its declared
    // `with` arguments.
    if (with.size() != callee->withPorts().size() + callee->closureNodes().size() ||
        norm.size() != callee->normPorts().size()) {
        unsupported(act, "a call does not pass one argument per parameter of its callee");
    }
    std::vector<Value> args = evalAll(act, with);
    for (Value &v : evalAll(act, norm)) {
        args.push_back(std::move(v));
    }
    return args;
}

Evaluator::Activation Evaluator::activationOf(GCGraph *callee, std::span<const Value> args) {
    Activation inner{.graph = callee, .ports = {}, .memo = {{}}};
    size_t k = 0;
    // The arguments arrive in the order a call's inputs are: the declared `with` arguments, the
    // callee's captures, then the ordinary arguments.
    for (gc_node_ref_t port : callee->withPorts()) {
        inner.ports.emplace(port, args[k++]);
    }
    for (gc_node_ref_t port : callee->closureNodes()) {
        inner.ports.emplace(port, args[k++]);
    }
    for (gc_node_ref_t port : callee->normPorts()) {
        inner.ports.emplace(port, args[k++]);
    }
    return inner;
}

Value Evaluator::evalCall(Activation &act, gc_node_ref_t site) {
    auto *callee = programOf(act.graph).calleeOf(
        programOf(act.graph).enclosingTable(*act.graph),
        *act.graph,
        site);
    // A callee whose exit is a fault boundary hands the failed form of its value on: the export
    // has no translation for that, and saying so is this pass's own refusal (see the method).
    refuseFaultBoundary(act, callee);
    const std::string name =
        isSourceName(callee->name())
            ? std::format(" to '{}'", callee->name().substr(0, callee->name().find('$')))
            : std::string();
    if (act.linear != nullptr && callee == act.linear->frame->fn && act.graph == callee &&
        site == act.linear->frame->site) {
        if (act.linear->hole == nullptr) {
            unsupported(act, "the result of a recursive call is used on the path that returns");
        }
        return *act.linear->hole;
    }
    for (const LoopFrame *loop : loops_) {
        if (loop->fn == callee || callReaches(programOf(callee), callee, loop->fn)) {
            if (loop == loops_.back() && loop->fn == callee) {
                nonTailFn_ = callee;
            }
            unsupported(
                act,
                std::format(
                    "a call{} remains after simplification and is not the last action of the "
                    "function (a recursion whose depth depends on the model input can only be "
                    "exported as a loop when every recursive call is in tail position)",
                    name),
                ExportError::Kind::CallRemains);
        }
    }
    std::vector<Value> args = callArguments(act, site, callee);
    if (!callsItself(programOf(callee), callee)) {
        // Not recursive: its value is its body's (simplification inlines these; one that is
        // left is evaluated in place).
        Activation inner     = activationOf(callee, args);
        const auto *exitType = callee->funcType()->exitType();
        if (callee->returnKind() == camel::runtime::GCReturnKind::None ||
            (exitType && exitType->code() == TypeCode::Void)) {
            return Value::constant(NullSlot, type::Type::Void());
        }
        return eval(inner, runtime::resolveRuntimeTailValueRef(callee));
    }
    const auto located = [&](const ExportError &e) {
        // A refusal about the recursion as a whole is reported at the call.
        const uint64_t origin = act.graph->nodeOrigin(site);
        return ExportError(e.what(), locationOf(origin), origin, e.kind());
    };
    nonTailFn_ = nullptr;
    try {
        return translateLoop(act, callee, args);
    } catch (const ExportError &e) {
        if (nonTailFn_ != callee) {
            if (!e.location().empty()) {
                throw;
            }
            throw located(e);
        }
    }
    // The recursive call is not in tail position: a linear recursion, or nothing exportable.
    nonTailFn_ = nullptr;
    try {
        return translateLinear(act, callee, std::move(args));
    } catch (const ExportError &e) {
        if (!e.location().empty()) {
            throw;
        }
        throw located(e);
    }
}


Evaluator::BodyOutcome Evaluator::mergeOutcomes(
    Activation &act, const Value &cond, BodyOutcome sides[2], Graph bodies[2], LoopFrame &loop) {
    const std::string c = emitter_.operand(cond, TypeCode::Bool);
    BodyOutcome &a      = sides[0];
    BodyOutcome &b      = sides[1];
    BodyOutcome out;
    out.returns = a.returns || b.returns;

    // What the If hands out: per output, the value on each side (a name valid in the subgraph
    // of that side, or outside the If) and the facts it is declared with.
    struct Output {
        std::string names[2];
        TensorFacts facts;
        Value like;
    };
    std::vector<Output> outputs;
    const auto request = [&](const Value &va, const Value &vb) {
        const TensorFacts fa = factsOf(va), fb = factsOf(vb);
        if (!carriesAsTensor(va) || !carriesAsTensor(vb) || !fa.dtype || fa.dtype != fb.dtype) {
            unsupported(
                act,
                "a tuple, struct or array, or values of different types, differ between the "
                "paths of a recursion whose depth depends on the model input");
        }
        outputs.push_back(
            {{emitter_.operand(va, *fa.dtype), emitter_.operand(vb, *fa.dtype)},
             fa,
             va.isSymbolic() ? va : vb});
        return outputs.size() - 1;
    };
    const auto boolOperand = [&](const BodyOutcome &o) {
        return o.contConst
                   ? emitter_.operand(
                         Value::constant(rtdata::toSlot<bool>(*o.contConst), type::Type::Bool()),
                         TypeCode::Bool)
                   : o.contName;
    };

    std::optional<size_t> contAt;
    if (a.contConst && b.contConst) {
        if (*a.contConst == *b.contConst) {
            out.contConst = a.contConst;
        } else {
            out.contName = *a.contConst ? c : emitter_.node("Not", {c});
        }
    } else {
        outputs.push_back(
            {{boolOperand(a), boolOperand(b)},
             TensorFacts{TypeCode::Bool, tensor::StaticShape{}},
             Value::symbolicScalar("", type::Type::Bool())});
        contAt = outputs.size() - 1;
    }
    std::vector<std::vector<std::optional<size_t>>> nextAt(loop.ports.size());
    std::vector<std::vector<Value>> nextLeaves(loop.ports.size());
    out.next.resize(loop.ports.size());
    for (size_t k = 0; k < loop.ports.size(); ++k) {
        if (sameValue(a.next[k], b.next[k])) {
            out.next[k] = a.next[k];
            continue;
        }
        // A carried struct or tuple changes leaf by leaf: each leaf that differs is one output
        // of the If, and the aggregate is rebuilt from the leaves
        // (docs/internals/operators.cn.md 6; as for the result below). A leaf
        // that is the same on both paths keeps its value.
        std::vector<Value> la, lb;
        flattenValue(a.next[k], la);
        flattenValue(b.next[k], lb);
        if (la.size() != lb.size()) {
            unsupported(
                act,
                std::format(
                    "argument {} of a recursion whose depth depends on the model input holds a "
                    "different number of values on the two paths of a branch",
                    k + 1));
        }
        std::vector<std::string> places;
        leafPaths(a.next[k], "", places, ".");
        std::vector<std::optional<size_t>> at(la.size());
        for (size_t j = 0; j < la.size(); ++j) {
            if (sameValue(la[j], lb[j])) {
                continue;
            }
            if (!isCarriable(la[j]) || !isCarriable(lb[j])) {
                // The kind decides nothing here: what a Loop needs is that the two paths state the same dtype and the
                // same shape, which an int array the model holds as an int64 vector does as much
                // as a tensor does. A string, a closure, or an array the paths disagree about
                // still has no state.
                const TensorFacts fa = factsOf(la[j]), fb = factsOf(lb[j]);
                const bool stated =
                    fa.dtype && fb.dtype && fa.shape && fb.shape && *fa.dtype == *fb.dtype &&
                    *fa.shape == *fb.shape;
                if (!stated) {
                    const Value &bad        = isCarriable(la[j]) ? lb[j] : la[j];
                    const std::string place = j < places.size() ? places[j] : std::string();
                    const std::string why =
                        (!fa.dtype || !fb.dtype)
                            ? "a value whose element type the model cannot state"
                            : (*fa.dtype != *fb.dtype
                                   ? "a value whose element type is not the same on the two paths"
                                   : "a value whose shape is not the same on the two paths");
                    unsupported(
                        act,
                        std::format(
                            "a recursive call changes argument {} of a recursion whose depth "
                            "depends on the model input (counting from 1, `with` parameters "
                            "first): it is {}, and {}; this exporter does not yet carry an array "
                            "whose length changes between rounds as an ONNX sequence",
                            k + 1,
                            spelledLeaf(bad, place),
                            why));
                }
            }
            at[j] = request(la[j], lb[j]);
        }
        nextAt[k] = std::move(at);
        nextLeaves[k] = std::move(la);
    }
    // The result, leaf by leaf: a recursion may return a tuple or struct (nested) of tensors
    // and scalars. A leaf that is the same on both sides, or a constant next to a side that
    // has no result, needs no output of the If.
    std::vector<Value> resultLeaves;
    std::vector<std::optional<size_t>> resultAt;
    const Value *resultLike = nullptr;
    if (a.result && b.result) {
        std::vector<Value> la, lb;
        flattenValue(*a.result, la);
        flattenValue(*b.result, lb);
        if (la.size() != lb.size()) {
            unsupported(
                act,
                "the paths on which a recursion whose depth depends on the model input returns "
                "yield tuples or structs of different structure");
        }
        resultLike = &*a.result;
        resultAt.resize(la.size());
        for (size_t j = 0; j < la.size(); ++j) {
            if (sameValue(la[j], lb[j])) {
                resultLeaves.push_back(la[j]);
                continue;
            }
            const TensorFacts fa = factsOf(la[j]), fb = factsOf(lb[j]);
            if (!isCarriable(la[j]) || !isCarriable(lb[j]) || !fa.dtype || fa.dtype != fb.dtype) {
                const Value &bad = !isCarriable(la[j]) ? la[j] : lb[j];
                unsupported(
                    act,
                    std::format(
                        "element {} of the result of a recursion whose depth depends on the "
                        "model input differs between the paths that return and is {}; such an "
                        "element must be a tensor or a scalar (float, int, bool) of one type on "
                        "every path",
                        j,
                        !isCarriable(la[j]) || !isCarriable(lb[j]) ? valueKind(bad)
                                                                   : "of different types on them"));
            }
            resultAt[j] = request(la[j], lb[j]);
            resultLeaves.push_back(la[j]);
        }
    } else if (a.result || b.result) {
        // One side calls again and has no result. Its value is never looked at (the result is
        // read where the recursion returned), but an If needs it from both sides: zeros of
        // the same type and rank stand in, one per tensor or scalar the other side returns.
        resultLike = a.result ? &*a.result : &*b.result;
        flattenValue(*resultLike, resultLeaves);
        resultAt.resize(resultLeaves.size());
        for (size_t j = 0; j < resultLeaves.size(); ++j) {
            const Value &real       = resultLeaves[j];
            const TensorFacts facts = factsOf(real);
            if (real.isConstant() && !(real.ty && real.ty->code() == TypeCode::Function)) {
                continue; // known at export time: the same whatever the If selects
            }
            // An int array the model holds as an int64 vector states a dtype and a shape, so it
            // stands in for the missing side as a tensor does; the kind alone refuses it, and the
            // kind is not the criterion.
            if (!carriesAsTensor(real) || !facts.dtype) {
                unsupported(
                    act,
                    std::format(
                        "a recursion whose depth depends on the model input returns {} (element "
                        "{} of its result) on a path next to a recursive call; it can return "
                        "tensors and scalars (float, int, bool) and tuples or structs of them",
                        valueKind(real),
                        j));
            }
            std::vector<int64_t> dims;
            if (facts.shape) {
                for (const std::optional<int64_t> &extent : *facts.shape) {
                    dims.push_back(!extent ? 1 : *extent);
                }
            }
            std::string filler = emitter_.node("ConstantOfShape", {emitter_.int64s(dims)});
            if (*facts.dtype != TypeCode::Float32) {
                filler = emitter_.node(
                    "Cast",
                    {filler},
                    {Attribute::makeInt("to", static_cast<int64_t>(elemTypeOf(*facts.dtype)))});
            }
            const std::string name = emitter_.operand(real, *facts.dtype);
            outputs.push_back({{a.result ? name : filler, a.result ? filler : name}, facts, real});
            resultAt[j] = outputs.size() - 1;
        }
    }

    if (!outputs.empty()) {
        for (size_t i = 0; i < 2; ++i) {
            for (const Output &o : outputs) {
                bodies[i].outputs.push_back(valueInfoOf(
                    emitter_.appendIdentity(bodies[i], o.names[i], "path_out"),
                    o.facts));
            }
        }
        const std::vector<std::string> names = emitter_.nodeN(
            "If",
            {c},
            {Attribute::makeGraph("then_branch", std::move(bodies[0])),
             Attribute::makeGraph("else_branch", std::move(bodies[1]))},
            outputs.size());
        if (contAt) {
            out.contName = names[*contAt];
        }
        for (size_t k = 0; k < loop.ports.size(); ++k) {
            bool rebuilt = false;
            for (size_t j = 0; j < nextAt[k].size(); ++j) {
                if (nextAt[k][j]) {
                    nextLeaves[k][j] = placeholderLike(outputs[*nextAt[k][j]].like, names[*nextAt[k][j]]);
                    rebuilt           = true;
                }
            }
            if (rebuilt) {
                size_t leaf         = 0;
                out.next[k]         = rebuildValue(a.next[k], nextLeaves[k], leaf);
            }
        }
        for (size_t j = 0; j < resultAt.size(); ++j) {
            if (resultAt[j]) {
                resultLeaves[j] = placeholderLike(outputs[*resultAt[j]].like, names[*resultAt[j]]);
            }
        }
    }
    if (resultLike != nullptr) {
        size_t next = 0;
        out.result  = rebuildValue(*resultLike, resultLeaves, next);
    }
    return out;
}

Evaluator::BodyOutcome
Evaluator::evalLoopBody(Activation &act, gc_node_ref_t ref, LoopFrame &loop) {
    auto *g    = act.graph;
    // A conversion and a copy are not decisions: the branch under them decides whether the
    // recursion goes on, and the conversion is applied to the value the path returns. (A struct
    // conversion sits between a returned branch and the function's exit; without this the
    // branch is hidden from the loop translation and its recursive call is taken for a
    // call in value position.) Asked by the operation the node names, so that both writings of
    // the two are read alike (camel/execute/shaped_operators.h).
    switch (execute::shapeOfOperation(*g, ref)) {
    case execute::OperShape::Clone:
        return evalLoopBody(act, g->normInputsOf(ref).front(), loop);
    case execute::OperShape::Conversion:
    // Two shapes, one export -- two labels, not a family: an entering's pair enters by
    // construction and it cannot fault, but to ONNX the value is taken as the node's type either
    // way. A refinement keeps the generic operator path, as it does in the lowering table.
    case execute::OperShape::Entering: {
        BodyOutcome out = evalLoopBody(act, g->normInputsOf(ref).front(), loop);
        if (out.result) {
            out.result = evalCast(act, ref, std::move(*out.result));
        }
        return out;
    }
    default:
        break;
    }
    // The kind is the view's answer; the seven the body reads no special way keep the path below,
    // which is what the default: arm was.
    switch (g->view().kindOf(ref)) {
    case camel::graph::NodeKind::Gate: {
        return evalLoopBody(act, camel::runtime::forwardedInputOf(*g, ref), loop);
    }
    case camel::graph::NodeKind::Func: {
        auto *callee = programOf(g).calleeOf(programOf(g).enclosingTable(*g), *g, ref);
        if (callee == loop.fn) {
            // The recursive call in tail position: the next state. One argument at a time, so that
            // the one the model cannot compute can be answered for: a body that appends to the
            // state or concatenates it gives it another length on every round, which is exactly
            // what a Loop state cannot hold. The fact is the
            // value's shape from one round to the next; this is the case where the value cannot be
            // computed at export time at all, so the operations the body applies to it say it.
            const auto with = g->withInputsOf(ref);
            const auto norm = g->normInputsOf(ref);
            std::vector<gc_node_ref_t> argNodes(with.begin(), with.end());
            argNodes.insert(argNodes.end(), norm.begin(), norm.end());
            BodyOutcome out;
            out.contConst = true;
            out.next.reserve(argNodes.size());
            for (size_t k = 0; k < argNodes.size(); ++k) {
                try {
                    out.next.push_back(eval(act, argNodes[k]));
                } catch (const ExportError &) {
                    if (k < loop.ports.size() && k < loop.inputs.size() &&
                        growsItsExtent(g->view(), argNodes[k])) {
                        unsupported(
                            act,
                            std::format(
                                "a recursive call changes argument {} of a recursion whose depth "
                                "depends on the model input: it is {}; this exporter does not yet "
                                "carry an array whose length changes between rounds as an ONNX "
                                "sequence",
                                k + 1,
                                growingLeafName(
                                    g->node(loop.ports[k]) == nullptr
                                        ? nullptr
                                        : g->node(loop.ports[k])->dataType(),
                                    loop.inputs[k])));
                    }
                    throw;
                }
            }
            for (size_t k = 0; k < loop.ports.size() && k < out.next.size(); ++k) {
                if (!sameValue(out.next[k], loop.inputs[k])) {
                    loop.changed[k] = true;
                }
            }
            return out;
        }
        if (callReaches(programOf(callee), callee, loop.fn)) {
            // A function (a branch arm, a helper) on the way to the recursive call.
            const std::vector<Value> args = callArguments(act, ref, callee);
            Activation inner              = activationOf(callee, args);
            return evalLoopBody(inner, runtime::resolveRuntimeTailValueRef(callee), loop);
        }
        break;
    }
    case camel::graph::NodeKind::Pick: {
        const gc_node_ref_t pick = ref;
        const auto arms          = g->view().armResultsOf(ref);
        bool recursive           = false;
        for (gc_node_ref_t arm : arms) {
            recursive = recursive || nodeReachesCall(g, arm, loop.fn);
        }
        if (!recursive) {
            break; // an ordinary branch: a value
        }
        const Value cond = eval(act, g->normInputsOf(pick).front());
        if (!g->withInputsOf(pick).empty() || arms.size() != 2) {
            unsupported(
                act,
                "a match whose arms call the function again cannot be exported as a loop; "
                "write the recursion with if / else");
        }
        if (cond.isConstant()) {
            const size_t arm = tensor::scalarToBool(cond.ty->code(), cond.slot) ? 0 : 1;
            return evalLoopBody(act, arms[arm], loop);
        }
        if (cond.form != Value::Form::Scalar) {
            unsupported(act, "the condition of a recursion is not a scalar");
        }
        // Each side is evaluated in its own If subgraph, so nothing is computed on the side
        // that is not taken: a step taken speculatively past the end of the data is not
        // harmless (a slice outside its axis is empty, and the reshape after it fails).
        Graph bodies[2];
        BodyOutcome sides[2];
        for (size_t i = 0; i < 2; ++i) {
            emitter_.pushScope(i == 0 ? "then_branch" : "else_branch");
            act.memo.emplace_back();
            try {
                sides[i] = evalLoopBody(act, arms[i], loop);
                act.memo.pop_back();
                bodies[i] = emitter_.popScope();
            } catch (...) {
                act.memo.pop_back();
                emitter_.popScope();
                throw;
            }
        }
        return mergeOutcomes(act, cond, sides, bodies, loop);
    }
    default:
        break;
    }
    // A path that returns: the state stays, the value is the result.
    BodyOutcome out;
    out.contConst = false;
    out.next      = loop.inputs;
    out.returns   = true;
    if (loop.wantResult) {
        out.result = eval(act, ref);
    }
    return out;
}

Value Evaluator::translateLoop(Activation &act, GCGraph *fn, std::vector<Value> args) {
    LoopFrame loop;
    loop.fn = fn;
    // The state is the call's inputs: the declared `with` arguments, the captures, the ordinary
    // arguments.
    loop.ports.assign(fn->withPorts().begin(), fn->withPorts().end());
    loop.ports.insert(loop.ports.end(), fn->closureNodes().begin(), fn->closureNodes().end());
    loop.ports.insert(loop.ports.end(), fn->normPorts().begin(), fn->normPorts().end());
    const size_t count          = loop.ports.size();
    const gc_node_ref_t exitRef = runtime::resolveRuntimeTailValueRef(fn);

    // One evaluation of the body with `inputs` as the state, in the current scope.
    const auto evaluate = [&](std::vector<Value> inputs) {
        loop.inputs = std::move(inputs);
        loop.changed.assign(count, false);
        Activation body = activationOf(fn, loop.inputs);
        loops_.push_back(&loop);
        try {
            BodyOutcome outcome = evalLoopBody(body, exitRef, loop);
            loops_.pop_back();
            return outcome;
        } catch (...) {
            loops_.pop_back();
            throw;
        }
    };
    const auto withPlaceholders = [&](const std::vector<bool> &carried, std::string_view hint) {
        std::vector<Value> inputs = args;
        for (size_t k = 0; k < count; ++k) {
            if (carried[k]) {
                inputs[k] = placeholderState(args[k], hint, emitter_);
            }
        }
        return inputs;
    };

    // Pass 1, discarded: which arguments does a recursive call change? Everything that can be
    // carried is a placeholder here, so that nothing folds on the first call's values (a
    // counter that starts at the constant 0).
    std::vector<bool> carriable(count, false);
    for (size_t k = 0; k < count; ++k) {
        std::vector<Value> leaves;
        carriable[k] = carriableLeaves(args[k], leaves);
    }
    std::vector<bool> carried(count, false);
    {
        emitter_.pushScope("loop_probe");
        try {
            const BodyOutcome probe = evaluate(withPlaceholders(carriable, "probe"));
            emitter_.popScope();
            if (!probe.returns) {
                unsupported(act, "a recursion that never returns cannot be exported");
            }
            for (size_t k = 0; k < count; ++k) {
                if (loop.changed[k] && !carriable[k]) {
                    unsupported(
                        act,
                        std::format(
                            "a recursive call changes argument {} of a recursion whose depth "
                            "depends on the model input (counting from 1, `with` parameters "
                            "first), which is {}; a loop carries tensors and scalars and tuples "
                            "and structs of them",
                            k + 1,
                            carriedKind(args[k])));
                }
                carried[k] = loop.changed[k];
            }
        } catch (...) {
            emitter_.popScope();
            throw;
        }
    }
    if (std::ranges::none_of(carried, [](bool c) { return c; })) {
        unsupported(
            act,
            "a recursion calls the function again with the arguments it was called with: it "
            "never ends, or it is no loop");
    }

    // Pass 2: the Loop. Arguments that never change stay what they are outside (constants keep
    // folding inside the body).
    emitter_.pushScope("loop_body");
    Graph bodyGraph;
    std::vector<ValueInfo> bodyInputs, bodyOutputs;
    std::vector<Value> finals = args;
    std::vector<std::vector<Value>> initLeaves(count);
    std::vector<size_t> leafArgument;
    try {
        const std::vector<Value> inputs = withPlaceholders(carried, "state");
        const std::string iter          = emitter_.fresh("loop_iter");
        const std::string condIn        = emitter_.fresh("loop_cond_in");
        loop.wantResult                 = false;
        const BodyOutcome outcome       = evaluate(inputs);
        loop.wantResult                 = true;
        const std::string condOut       = emitter_.node(
            "Identity",
            {outcome.contConst ? emitter_.operand(
                                     Value::constant(
                                         rtdata::toSlot<bool>(*outcome.contConst),
                                         type::Type::Bool()),
                                     TypeCode::Bool)
                               : outcome.contName},
            {},
            "loop_cond");
        std::vector<ValueInfo> stateIn, stateOut;
        for (size_t k = 0; k < count; ++k) {
            if (!carried[k]) {
                if (!sameValue(outcome.next[k], inputs[k])) {
                    unsupported(act, "the set of values a recursion changes is not stable");
                }
                continue;
            }
            // A struct or tuple argument is carried leaf by leaf, in the order of its fields
            // (docs/internals/operators.cn.md 6): the Loop state holds the
            // leaves, and the body rebuilt from them is the struct the program wrote. Every leaf
            // is carried as a tensor, so its dtype and extent must be the ones the body gives. A
            // leaf the body grows states no extent, and a sequence, which this exporter does not
            // build yet, is how a Loop carries one.
            std::vector<Value> inLeaves, outLeaves;
            carriableLeaves(inputs[k], inLeaves);
            flattenValue(outcome.next[k], outLeaves);
            flattenValue(args[k], initLeaves[k]);
            if (inLeaves.size() != outLeaves.size() || inLeaves.size() != initLeaves[k].size()) {
                unsupported(
                    act,
                    "the number of values a recursion carries changes from one call to the "
                    "next; this exporter does not yet carry an array whose length changes "
                    "between rounds as an ONNX sequence");
            }
            for (size_t j = 0; j < inLeaves.size(); ++j) {
                const TensorFacts in  = factsOf(inLeaves[j]);
                const TensorFacts out = factsOf(outLeaves[j]);
                if (!in.dtype || in.dtype != out.dtype || !in.shape || !out.shape ||
                    *in.shape != *out.shape) {
                    unsupported(
                        act,
                        "the dtype or shape of a value changes from one call of a recursion to "
                        "the next; this exporter does not yet carry an array whose length "
                        "changes between rounds as an ONNX sequence");
                }
                stateIn.push_back(valueInfoOf(inLeaves[j].name, in));
                stateOut.push_back(valueInfoOf(
                    emitter_.node(
                        "Identity",
                        {emitter_.operand(outLeaves[j], *in.dtype)},
                        {},
                        "state_out"),
                    in));
                leafArgument.push_back(k);
            }
        }
        const TensorFacts flag{TypeCode::Bool, tensor::StaticShape{}};
        stateIn.insert(stateIn.begin(), valueInfoOf(condIn, flag));
        stateIn.insert(
            stateIn.begin(),
            valueInfoOf(iter, TensorFacts{TypeCode::Int64, tensor::StaticShape{}}));
        stateOut.insert(stateOut.begin(), valueInfoOf(condOut, flag));
        bodyInputs  = std::move(stateIn);
        bodyOutputs = std::move(stateOut);
    } catch (...) {
        emitter_.popScope();
        throw;
    }
    bodyGraph         = emitter_.popScope();
    bodyGraph.inputs  = std::move(bodyInputs);
    bodyGraph.outputs = std::move(bodyOutputs);
    // "" is the trip count (none); the body always runs once, as a call of the function does.
    std::vector<std::string> loopInputs{
        std::string(),
        emitter_.operand(
            Value::constant(rtdata::toSlot<bool>(true), type::Type::Bool()),
            TypeCode::Bool)};
    for (size_t k = 0; k < count; ++k) {
        if (carried[k]) {
            for (const Value &leaf : initLeaves[k]) {
                loopInputs.push_back(emitter_.operand(leaf, factsOf(leaf).dtype));
            }
        }
    }
    const std::vector<std::string> outputs = emitter_.nodeN(
        "Loop",
        std::move(loopInputs),
        {Attribute::makeGraph("body", std::move(bodyGraph))},
        leafArgument.size(),
        "loop_state");
    size_t output = 0;
    for (size_t k = 0; k < count; ++k) {
        if (!carried[k]) {
            continue;
        }
        // The Loop hands the leaves back; the argument is the struct they make up.
        std::vector<Value> leafValues;
        for (const Value &leaf : initLeaves[k]) {
            leafValues.push_back(placeholderLike(leaf, outputs[output++]));
        }
        size_t next = 0;
        finals[k]   = rebuildValue(args[k], leafValues, next);
    }

    // The result: the body once more, at the final state, where it returns.
    const BodyOutcome last = evaluate(finals);
    if (!last.result) {
        unsupported(act, "a recursion that never returns cannot be exported");
    }
    return *last.result;
}

// ---------------------------------------------------------------- linear recursion as loops
//
// A recursion whose one recursive call is NOT the last action still unrolls into loops when it
// is linear: the function is
//
//     f(a) = E(a, if c(a) then E'(a, f(step(a))) else B(a))    (or with the arms swapped)
//
// with exactly one recursive call, on one side of one two-way branch (E and E' are treated as
// one: the body evaluated with that side forced and the call's result given). Write a_0 for the
// arguments of the first call, a_{i+1} = step(a_i), and n for the first i where the branch
// takes the other arm. Then, by induction on n,
//
//     V_n = E(a_n, B(a_n))        V_i = E(a_i, V_{i+1})        f(a_0) = V_0
//
// which is three loops: a forward Loop that finds a_n and n; the value V_n computed after it;
// and a Loop that runs n times and applies E in reverse order, i = n-1 .. 0, the state a_i
// being recomputed from a_0 by a counted inner Loop (no tape: the cost is quadratic in n).
// Nothing here depends on where the function comes from; the functions autodiff derives for a
// tail-recursive loop have this form (the forward function returns (value, pullback) and wraps
// the pullback of the recursive call in a closure).
//
// Functions as results. When V holds a function (a closure built by E that captures values of
// its call and the function returned by the recursive call), the function cannot be carried
// by a Loop. It is kept as an export-time value and the recursion is unrolled where it is
// CALLED: g_i(x) = P(a_i, x, g_{i+1}(x)), g_n = the closure of the last call, so
// g_0(x) is a bottom call g_n(x) followed by a Loop applying P in reverse order.
//
// Accepted, exactly:
//   - one recursive call in the function's own graph, and one if / else, on a scalar condition
//     that depends on the model input, with the call on exactly one side (branches inside that
//     side that use the call's result on both of their sides belong to E);
//   - the arguments the call changes are tensors or scalars whose dtype and extent the state
//     and the body's next value agree on; a value the body grows would take a sequence, which
//     this exporter does not build yet;
//   - the result's leaves that are not functions are tensors or scalars of fixed dtype and
//     shape; when the result also holds a function, those leaves are passed through unchanged
//     by E (true of autodiff's (value, pullback));
//   - a function in the result calls the function returned by the recursive call exactly once
//     and with its own arguments unchanged, and returns tensors or scalars (tuples of them);
//     its arguments are tensors, scalars, constants, or tuples / structs of these (the pullback
//     of a recursion that returns several values takes one cotangent per differentiable one).
// Everything else is refused with a diagnostic.

Evaluator::LoopEmission Evaluator::emitLoopScanning(
    Activation &act, const std::optional<std::string> &trip, const std::vector<Value> &init,
    const LoopBody &body, const std::vector<ScanColumn> &scanColumns,
    const std::optional<int64_t> &tripExtent, const std::optional<std::string> &firstCond) {
    const size_t scanCount = scanColumns.size();
    // A collecting loop whose every state is the array the rounds are collected into carries
    // nothing: the scan output is the whole of what it gives back.
    if (init.empty() && scanCount == 0) {
        unsupported(act, "a recursion changes none of its values: it never ends, or it is no loop");
    }
    emitter_.pushScope("loop_body");
    std::vector<ValueInfo> inputs, outputs;
    // One Loop state input per leaf (docs/internals/operators.cn.md 6): a
    // struct or tuple carried value is flattened in the order of its fields, and the leaves are
    // what the Loop keeps between calls.
    std::vector<std::vector<Value>> initLeaves(init.size());
    std::vector<size_t> leafArgument;
    std::vector<TensorFacts> scanRoundFacts(scanCount);
    try {
        const std::string iter   = emitter_.fresh("loop_iter");
        const std::string condIn = emitter_.fresh("loop_cond_in");
        std::vector<Value> state;
        for (const Value &v : init) {
            state.push_back(placeholderState(v, "state", emitter_));
        }
        loopRounds_             = tripExtent;
        loopCountValue_         = Value::symbolicScalar(iter, type::Type::Int64());
        const auto [cont, next] = body(Value::symbolicScalar(iter, type::Type::Int64()), state);
        if (next.size() != init.size() + scanCount) {
            unsupported(act, "the values a recursion carries are not the same on every path");
        }
        const TensorFacts flag{TypeCode::Bool, tensor::StaticShape{}};
        inputs.push_back(valueInfoOf(iter, TensorFacts{TypeCode::Int64, tensor::StaticShape{}}));
        inputs.push_back(valueInfoOf(condIn, flag));
        const std::string always = emitter_.operand(
            Value::constant(rtdata::toSlot<bool>(true), type::Type::Bool()),
            TypeCode::Bool);
        outputs.push_back(
            valueInfoOf(emitter_.node("Identity", {cont ? *cont : always}, {}, "loop_cond"), flag));
        for (size_t k = 0; k < init.size(); ++k) {
            std::vector<Value> inLeaves, outLeaves;
            const bool carries = carriableLeaves(state[k], inLeaves);
            flattenValue(next[k], outLeaves);
            flattenValue(init[k], initLeaves[k]);
            if (!carries || inLeaves.size() != outLeaves.size() ||
                inLeaves.size() != initLeaves[k].size()) {
                unsupported(
                    act,
                    "the dtype or shape of a value changes from one call of a recursion to the "
                    "next; this exporter does not yet carry an array whose length changes "
                    "between rounds as an ONNX sequence");
            }
            for (size_t j = 0; j < inLeaves.size(); ++j) {
                const TensorFacts in  = factsOf(inLeaves[j]);
                const TensorFacts out = factsOf(outLeaves[j]);
                TensorFacts stated    = in;
                if (!inLeaves[j].isSequence() && !outLeaves[j].isSequence()) {
                    tensor::StaticShape kept;
                    std::string why;
                    if (!keptStateShape(inLeaves[j], outLeaves[j], kept, why)) {
                        unsupported(
                            act,
                            "the dtype or shape of a value changes from one call of a recursion "
                            "to the "
                            "next; this exporter does not yet carry an array whose length changes "
                            "between rounds as an ONNX sequence");
                    }
                    // The Loop writes an extent only where the initial value and the body state
                    // the same one; an extent either leaves open stays open there, so the state
                    // may be of the initial value's length at run time. The body's input, its
                    // output and the Loop's output all take that one merged shape.
                    stated.shape           = kept;
                    inLeaves[j].shape      = kept;
                    initLeaves[k][j].shape = kept;
                } else if (
                    !in.dtype || in.dtype != out.dtype || !in.shape || !out.shape ||
                    *in.shape != *out.shape) {
                    unsupported(
                        act,
                        "the dtype or shape of a value changes from one call of a recursion to "
                        "the next; this exporter does not yet carry an array whose length "
                        "changes between rounds as an ONNX sequence");
                }
                inputs.push_back(valueInfoOf(inLeaves[j].name, stated));
                if (inLeaves[j].isSequence()) {
                    // A carried sequence's body output is the next sequence itself: `Identity` has
                    // no sequence-typed schema at opset 11, and the node that grew the sequence
                    // already names the value, so the body output takes that name.
                    const std::string name = emitter_.operand(outLeaves[j], *in.dtype);
                    outputs.push_back(valueInfoOf(name, outLeaves[j]));
                } else {
                    outputs.push_back(valueInfoOf(
                        emitter_.node(
                            "Identity",
                            {emitter_.operand(outLeaves[j], *in.dtype)},
                            {},
                            "state_out"),
                        stated));
                }
                leafArgument.push_back(k);
            }
        }
        // The scan outputs, one body output per column: the body gives what one round collects,
        // and a column is one field of that value -- or the value itself, when the slot collects a
        // tensor. So a struct slot's fields are separate outputs of the body and separate scan
        // outputs of the Loop, each with its own name and its own dtype and shape; the exit puts
        // them back together into the value the loop hands out.
        size_t columnIndex = 0;
        for (const ScanColumn &scan : scanColumns) {
            // The body hands back one value per **column**, in column order (that count is what
            // the size check above compares `next` against); `scan.slot` numbers the collection
            // slots, and a slot whose value is carried as a sequence owns no column. Indexing by
            // the slot therefore leaves a hole for every such slot and reads past the end of
            // `next` -- a value nobody computed, which the scan then reads as a constant
            // aggregate.
            Value collected = next[init.size() + columnIndex];
            // A round's value is split by the statement `flattenValue` makes, and that statement
            // reads a constant aggregate through its slot (`elementsOf`). Some values are of an
            // aggregate's type without being an aggregate this export built: a tangent of a struct
            // is a constant of the struct's type whose slot is not a struct the space materialised,
            // and reading it as one is a dereference of a slot that is not an object. There is no
            // ground to tell those apart here, so an aggregate that does not carry its fields is
            // refused by name instead of being taken for one.
            if (!collected.isAggregate() && collected.isConstant() && collected.ty != nullptr &&
                (collected.ty->code() == TypeCode::Tuple ||
                 collected.ty->code() == TypeCode::Struct)) {
                unsupported(
                    act,
                    std::format(
                        "a round collects {} in slot {}, which is of the aggregate type {} but "
                        "carries no fields the export can read: its slot is not a tuple or struct "
                        "this export materialised (a tangent of a struct is a value of that "
                        "struct's "
                        "type and not a struct), so its fields are not columns of the scan",
                        describe(collected),
                        scan.slot + 1,
                        collected.ty->toString()));
            }
            // The body has already split the round's value by the same statement
            // (`flattenValue`) that split the slot's type into columns, so this value is the
            // column's tensor itself. Splitting it a second time by `scan.ordinal` read past the
            // end for every field but the first.
            const TensorFacts given = factsOf(collected);

            if (!given.dtype || !given.shape) {
                if (collected.kind == Value::Kind::Symbolic &&
                    collected.form == Value::Form::Aggregate) {
                    // An aggregate is not a tensor: it has no element type and no shape of its own,
                    // its `fields` are the elements. This column is the reverse tape's carried
                    // tangent of a struct -- the expansion of `with_grad` hands the whole struct's
                    // tangent over as one column -- so nothing about it is a dtype or a shape that
                    // was lost; the value is of a kind a scan output cannot be. Say that, and say
                    // what would have to change, instead of calling it a tensor with unknown facts.
                    unsupported(
                        act,
                        std::format(
                            "the {}-th value collected by this loop (slot {}) is not a tensor but "
                            "the aggregate {}, whose elements are its fields, and an ONNX scan "
                            "output is one tensor of one type (this column is the tangent of a "
                            "struct that the expansion of with_grad carries as a single value: an "
                            "aggregate has no element type or shape of its own, so there is no "
                            "dtype to state); collect the fields of the struct one by one instead, "
                            "or collect a tensor",
                            scan.slot + 1,
                            scan.slot + 1,
                            collected.camelType == nullptr ? "of unknown type"
                                                           : collected.camelType->toString()));
                }
                unsupported(
                    act,
                    std::format(
                        "the value the loop collects in slot {} of a round is {}, and an ONNX scan "
                        "output is a tensor whose dtype and shape the model states",
                        scan.slot + 1,
                        describe(collected)));
            }
            // The column's element type is the loop's own declaration, not whatever width the last
            // rule happened to answer with (design principles 12.1: a gradient has the width of the
            // value it belongs to). `float(sum(...))` -- `std:op/ftod` -- makes the cotangent
            // float64 while the loop collects f32; the program says f32, so one round's value is
            // narrowed to the declaration here, on the way into the scan output, with the one
            // conversion the graph has. This is the narrowing `floatGradientAtWidth` makes in the
            // pullback, applied at the boundary where the model states its types.
            TensorFacts column = given;
            if (scan.facts.dtype && *scan.facts.dtype != *given.dtype) {
                const std::string declared = elemTypeName(elemTypeOf(*scan.facts.dtype));
                const std::string derived  = elemTypeName(elemTypeOf(*given.dtype));
                if (declared != "float32" || derived != "float64") {
                    unsupported(
                        act,
                        std::format(
                            "the {}-th value collected by this loop (slot {}) has one element type "
                            "here and another on the other path of the round, and a scan output is "
                            "one tensor of one type (the loop declares {}, the round gives {})",
                            scan.slot + 1,
                            scan.slot + 1,
                            declared,
                            derived));
                }
                column.dtype = *scan.facts.dtype;
            }
            scanRoundFacts[columnIndex] = column;
            // The column's own name carries the field path it stands for, so what a reader of the
            // model (and a reader of the ORT session's own inputs and outputs) sees is the field,
            // not an index: `scan_w` for field `w`, `scan_outer_w` for `outer.w`.
            std::string suffix = "scan_out";
            if (!scan.field.empty()) {
                suffix = "scan_" + scan.field;
                std::ranges::replace(suffix, '.', '_');
            }
            const std::string name =
                emitter_.node("Identity", {emitter_.operand(collected, *column.dtype)}, {}, suffix);
            outputs.push_back(valueInfoOf(name, column));
            ++columnIndex;
        }
    } catch (...) {
        emitter_.popScope();
        throw;
    }
    Graph bodyGraph   = emitter_.popScope();
    bodyGraph.inputs  = std::move(inputs);
    bodyGraph.outputs = std::move(outputs);
    std::vector<std::string> loopInputs{
        trip ? *trip : std::string(),
        firstCond ? *firstCond
                  : emitter_.operand(
                        Value::constant(rtdata::toSlot<bool>(true), type::Type::Bool()),
                        TypeCode::Bool)};
    for (size_t k = 0; k < init.size(); ++k) {
        for (const Value &leaf : initLeaves[k]) {
            loopInputs.push_back(emitter_.operand(leaf, factsOf(leaf).dtype));
        }
    }
    const std::vector<std::string> names = emitter_.nodeN(
        "Loop",
        std::move(loopInputs),
        {Attribute::makeGraph("body", std::move(bodyGraph))},
        leafArgument.size() + scanCount,
        "loop_state");
    LoopEmission emission;
    size_t output = 0;
    for (size_t k = 0; k < init.size(); ++k) {
        std::vector<Value> leafValues;
        for (const Value &leaf : initLeaves[k]) {
            leafValues.push_back(placeholderLike(leaf, names[output++]));
        }
        size_t next = 0;
        emission.states.push_back(rebuildValue(init[k], leafValues, next));
    }
    // The rows are the rounds: shape [trip, one round's shape]. The trip count is the number of
    // rounds the Loop runs, which is what the array a collecting loop hands out holds.
    for (size_t c = 0; c < scanCount; ++c) {
        tensor::StaticShape stacked{tripExtent};
        const TensorFacts &one = scanRoundFacts[c];
        stacked.insert(stacked.end(), one.shape->begin(), one.shape->end());
        emission.scans.push_back(Value::symbolic(names[output++], one.dtype, stacked));
    }
    return emission;
}

// ---------------------------------------------------------------- the LOOP node of the source
//
// A LOOP node is the source's structured loop (design principles 4.3): a state, the sequence it
// iterates or the condition it stops on (or both), and two regions of the graph it is written in.
// It is an ONNX Loop for the same reason a tail recursion is one -- the state is what the Loop
// carries -- so it is emitted by emitLoop() above, the code the recursion path already uses. What
// is computed here is only what an ONNX Loop takes besides the state:
//
//   * the trip count. `for x in xs` over an array is the length of its first dimension (a
//     constant when the shape states it, Shape + Gather on it otherwise); `for i in a..b` is
//     b - a; a `while` has none, its condition ends it;
//   * the round's element. `for x in xs` takes element r of the array at round r (Gather along
//     the first axis, which is the element the interpreter takes); `for i in a..b` takes the
//     position a + r itself;
//   * the condition of `while` and `for ... while`: the source checks the condition of a round
//     before that round's body, and an ONNX Loop checks its condition input before its first
//     round and the body's condition output before the next one. So the condition region is
//     evaluated twice: once on the values the loop starts from, which is the Loop's condition
//     input, and inside the body on the state the round produced, which is the state the next
//     round starts from;
//   * the body: the body region with its ports bound to the element and the state, giving the
//     next state.
//
// A loop that collects a value every round is a Loop with scan outputs (camel/runtime/loop.h):
// the body gives one more value per collection slot each round, the Loop stacks them along a new
// first axis, and that array is what the loop hands out. The state that an append-only array
// starts as is *the same array* -- a state that starts empty and whose one use is the append is
// not carried at all: the scan output is its final value. A declared loop state is given a
// collection slot by `Builder::collectLoopAppends`; an outer `var` the loop grows is not part of
// the loop's value (`docs/reference/repetition.cn.md` section 2.1), so the export
// recognises that shape from the graph
// itself (see appendedArrayState) and makes the scan slot for it. A state that is not the
// collection is carried as usual. A loop whose rounds a condition decides (`while`, `for ...
// while`) collects the same way: the number of values is a run-time quantity, which is what an
// ONNX scan output's first dimension already is -- the spec leaves it a dimension with neither a
// value nor a name, so the model states no length for it (see where `tripExtent` is cleared). What
// such a loop cannot do is read the collection from the condition: the array a round is still
// appending to is not a value the model has, so the condition is bound to nothing there and a
// read of it is refused where that read is evaluated.

/// The nodes the body of a collecting loop gives its result from: the state values in state order
/// and then one collected value per collection slot (camel/runtime/loop.h). Empty when the body's
/// result is not the tuple FILL of that arity -- the one shape the collection is stated in.
std::vector<gc_node_ref_t>
loopBodyComponents(const GCGraph &g, const camel::runtime::LoopView &loop) {
    const size_t count = loop.stateCount() + loop.collectionCount();
    const gc_node_ref_t result = loop.nextState();
    if (g.node(result) == nullptr) {
        return {};
    }
    const auto fill = camel::runtime::fillPayloadOf(g, result);
    if (!fill || fill->fillKind != camel::runtime::GCFillKind::Tuple ||
        fill->slots.size() != count || fill->values.size() != count) {
        return {};
    }
    std::vector<gc_node_ref_t> components(count);
    for (size_t k = 0; k < count; ++k) {
        const size_t slot = fill->slots[k];
        if (slot >= count) {
            return {};
        }
        components[slot] = fill->values[k];
    }
    return components;
}

/// A value read through a gate that only waits is the value (the gate is where an append waits for
/// the statements before it in the round).
gc_node_ref_t throughGatesOf(const GCGraph &g, gc_node_ref_t ref) {
    for (size_t budget = 64; budget > 0; --budget) {
        const auto *face  = g.node(ref);
        const auto inputs = g.normInputsOf(ref);
        if (face == nullptr || g.view().kindOf(ref) != camel::graph::NodeKind::Gate ||
            inputs.size() != 1) {
            break;
        }
        ref = inputs.front();
    }
    return ref;
}

/// The append that grows a loop state from the empty array, read from the graph alone: the body's
/// next value for the state is `append` of the state's own port and an element, the state starts
/// as the empty array, and that append is the port's only use in the round. The last condition is
/// what lets the state be the collection: a reader of the array while a round runs is not a value
/// the model can state, so such a state is not this shape and its append stays refused.
struct AppendedArrayState {
    gc_node_ref_t element   = camel::runtime::kInvalidNodeRef;
    type::Type *elementType = nullptr;
};

/// One scan slot the export makes for an outer `var` the loop grows by append (see
/// appendedArrayState), and the state it is the final value of.
struct SyntheticCollection {
    size_t state            = 0;
    gc_node_ref_t element   = camel::runtime::kInvalidNodeRef;
    type::Type *elementType = nullptr;
};

/// Whether the element a round collects into a slot splits into tensors the model can state, the
/// same leaves `scanColumns` walks: a value with a leaf that is no tensor (a function, for one)
/// makes the loop one the export cannot lower through scans.
bool collectionScansAsTensors(type::Type *element) {
    if (element == nullptr) {
        return false;
    }
    Value standIn = standingInFor(element);
    std::vector<Value> leaves;
    flattenValue(standIn, leaves);
    if (leaves.empty()) {
        return false;
    }
    for (const Value &leaf : leaves) {
        if (leaf.ty == nullptr || !tensor::tensorFactsOf(leaf.ty).dtype) {
            return false;
        }
    }
    return true;
}

std::optional<AppendedArrayState> appendedArrayState(
    const GCGraph &g, const camel::runtime::LoopView &loop,
    const std::vector<gc_node_ref_t> &components, const std::vector<Value> &init, size_t j,
    bool anyElementType = false) {
    if (j >= components.size()) {
        return std::nullopt;
    }
    // A state grown from an empty array whose elements are not tensors (an array of tuples, for
    // one) has no tensor facts; what the export still reads from it is the append shape alone.
    if (anyElementType) {
        const auto *arrayType = type::asArrayType(init[j].ty);
        const auto *array =
            init[j].slot != NullSlot ? rtdata::fromSlot<::Array *>(init[j].slot) : nullptr;
        if (arrayType == nullptr || array == nullptr || array->size() != 0) {
            return std::nullopt;
        }
    } else {
        const TensorFacts start = factsOf(init[j]);
        if (!start.dtype || !start.shape || start.shape->size() != 1 ||
            !(*start.shape)[0].has_value() || *(*start.shape)[0] != 0) {
            return std::nullopt;
        }
    }
    const gc_node_ref_t node = components[j];
    if (node == camel::runtime::kInvalidNodeRef || g.node(node) == nullptr ||
        g.view().kindOf(node) != camel::graph::NodeKind::Oper) {
        return std::nullopt;
    }
    const auto *body = g.nodeBodyAs<camel::runtime::GCOperBody>(node);
    if (body == nullptr ||
        (body->oper != camel::core::oper::Append && body->oper != camel::core::oper::AppendOwned)) {
        return std::nullopt;
    }
    const auto norm = g.normInputsOf(node);
    const auto with = g.withInputsOf(node);
    if (norm.size() != 1 || with.size() != 1) {
        return std::nullopt;
    }
    const gc_node_ref_t port = loop.bodyStateParam(j);
    if (throughGatesOf(g, norm.front()) != port) {
        return std::nullopt;
    }
    // The append is the port's only use: another read would need the array as it stands that
    // round, which a scan output does not carry.
    if (g.uses().norm(port).size() + g.uses().with(port).size() != 1) {
        return std::nullopt;
    }
    type::Type *element =
        g.node(with.front()) != nullptr ? g.node(with.front())->dataType() : nullptr;
    if (element == nullptr) {
        return std::nullopt;
    }
    if (!anyElementType) {
        const TensorFacts start        = factsOf(init[j]);
        const TensorFacts elementFacts = tensor::tensorFactsOf(element);
        if (!elementFacts.dtype || !start.dtype || *elementFacts.dtype != *start.dtype) {
            return std::nullopt;
        }
    }
    return AppendedArrayState{with.front(), element};
}

/// Whether state `j` of a collecting loop is the array collection slot `c` collects into: the
/// body gives it `append` of the state's own port and the value the slot collects, and its first
/// value is the empty array. Then the two hold the same elements in the same order -- round by
/// round, one append per round -- so the Loop does not carry it: the scan output is its value.
/// `Builder::collectLoopAppends` is what writes this shape; anything else is not this fact.
bool stateIsTheCollection(
    const GCGraph &g, const camel::runtime::LoopView &loop,
    const std::vector<gc_node_ref_t> &components, const std::vector<Value> &init, size_t j,
    size_t c) {
    const TensorFacts start = factsOf(init[j]);
    if (!start.dtype || !start.shape || start.shape->size() != 1 || !(*start.shape)[0].has_value() ||
        *(*start.shape)[0] != 0) {
        return false;
    }
    type::Type *element = loop.collectionElemType(c);
    if (element == nullptr || element->code() != *start.dtype) {
        return false;
    }
    const gc_node_ref_t node = components[j];
    if (node == camel::runtime::kInvalidNodeRef || g.node(node) == nullptr ||
        g.view().kindOf(node) != camel::graph::NodeKind::Oper) {
        return false;
    }
    const auto *body = g.nodeBodyAs<camel::runtime::GCOperBody>(node);
    if (body == nullptr) {
        return false;
    }
    // The appended element is what the round adds: `:struct/append_arr`, or the owned form. The
    // question is asked of the operator's id, not of the letters of its URI.
    if (body->oper != camel::core::oper::Append && body->oper != camel::core::oper::AppendOwned) {
        return false;
    }
    const auto norm = g.normInputsOf(node);
    const auto with = g.withInputsOf(node);
    if (norm.size() != 1 || with.size() != 1) {
        return false;
    }
    return throughGatesOf(g, norm.front()) == loop.bodyStateParam(j) &&
           throughGatesOf(g, with.front()) == throughGatesOf(g, components[loop.stateCount() + c]);
}

/// The values a round of a loop gives the body's result: the state itself when the loop carries
/// one value, the tuple's components when it carries several (camel/runtime/loop.h).
std::vector<Value> loopNextState(const Value &result, size_t components) {
    if (components == 1) {
        return {result};
    }
    if (result.isAggregate()) {
        return result.fields;
    }
    if (result.isConstant() && result.ty && result.slot != NullSlot &&
        (result.ty->code() == TypeCode::Tuple || result.ty->code() == TypeCode::Struct)) {
        return elementsOf(result.slot, result.ty);
    }
    return {};
}

/// The element a round of a loop over an array gives the body: a Camel scalar for a numeric
/// element, a tensor for an element that has a shape. `sequence` is what the array is known
/// about: when it states its shape the element is that shape with the iterated axis dropped,
/// which the element type alone does not say when the array's rank is open (`f32[..]`).
Value elementValueOf(
    const std::string &name, type::Type *elementType, const TensorFacts &sequence) {
    if (elementType == nullptr) {
        return Value::symbolic(name, std::nullopt, std::nullopt);
    }
    switch (elementType->code()) {
    case TypeCode::Bool:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
        return Value::symbolicScalar(name, elementType);
    default:
        break;
    }
    TensorFacts facts = tensor::tensorFactsOf(elementType);
    if (!facts.shape && sequence.shape && !sequence.shape->empty()) {
        facts.shape =
            tensor::StaticShape(sequence.shape->begin() + 1, sequence.shape->end());
    }
    return Value::symbolic(name, facts.dtype, facts.shape);
}

/// A rank-0 int64 constant, the form `Shape` is read and a Loop's trip count is written in.
std::string int64ScalarOperand(Emitter &emitter, int64_t value) {
    return emitter.operand(
        Value::constant(rtdata::toSlot<rtdata::Int64>(value), type::Type::Int64()),
        TypeCode::Int64);
}

/// The element facts a carried sequence needs: the collection's element type, with rank 1 when the
/// collection holds scalars. `ConcatFromSequence` concatenates whole elements, so an element of
/// rank 0 (the element of `float[]`) cannot be one; such a collection is carried as
/// `sequence(tensor(float[1]))` and each element is unsqueezed on the way in.
TensorFacts sequenceElementFacts(const TensorFacts &elem) {
    if (elem.shape && !elem.shape->empty()) {
        return elem;
    }
    return {elem.dtype, tensor::StaticShape{int64_t{1}}};
}

/// `SequenceEmpty` for a collection carried as a sequence: the init of a Loop state. The caller
/// checks that the element type is known (a model states it).
Value sequenceEmptyValue(const TensorFacts &elem, Emitter &emitter) {
    const std::string name = emitter.node(
        "SequenceEmpty",
        {},
        {Attribute::makeInt("dtype", static_cast<int64_t>(*elem.dtype))},
        "seq_empty");
    return Value::symbolicSequence(name, *elem.dtype, elem.shape);
}

/// The value an `append` inserts into a carried sequence: rank 0 is unsqueezed to `[1]` (see
/// `sequenceElementFacts`), rank 1 or more goes in as it is.
Value sequenceElementValue(const Value &element, Emitter &emitter) {
    const TensorFacts facts = factsOf(element);
    if (facts.shape && !facts.shape->empty()) {
        return element;
    }
    const std::string name = emitter.node(
        "Unsqueeze",
        {emitter.operand(element, facts.dtype)},
        {Attribute::makeInts("axes", std::vector<int64_t>{0})},
        "seq_element");
    return Value::symbolic(name, facts.dtype, tensor::StaticShape{int64_t{1}});
}

/// The array a carried sequence stands for, read out where a tensor is wanted: the round's state is
/// the *prefix* the array has before that round, and `ConcatFromSequence` is `SequenceInsert`'s
/// inverse. The first dimension is the run's, so it stays open.
Value concatFromSequence(const Value &sequence, Emitter &emitter) {
    const TensorFacts elem = factsOf(sequence);
    const std::string name = emitter.node(
        "ConcatFromSequence",
        {emitter.operand(sequence, elem.dtype)},
        {Attribute::makeInt("axis", 0)},
        "seq_concat");
    tensor::StaticShape shape{std::nullopt};
    if (elem.shape) {
        shape.insert(shape.end(), elem.shape->begin(), elem.shape->end());
    }
    return Value::symbolic(name, elem.dtype, shape);
}

Value Evaluator::evalLoopNode(
    Activation &act, gc_node_ref_t ref, Value *finalStateOut, Value *emptyOut) {
    auto *g = act.graph;
    if (g->loopRegionOf(ref, camel::runtime::GCRegionKind::LoopFilter) != 0) {
        unsupported(act, "a loop with an if filter");
    }
    const camel::runtime::LoopView loop = camel::runtime::loopOf(*g, ref);
    const size_t states = loop.stateCount();
    const size_t scans  = loop.collectionCount();
    const camel::runtime::Program &program = programOf(g);
    camel::facts::Store *factStore         = camel::facts::storeHolding(*program.root());
    const camel::runtime::terminal_readers_detail::SequenceFactReader factReader(
        program.root(),
        &program,
        factStore);
    const auto calleeOf = [&program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
        return program.calleeOf(program.enclosingTable(at), at, node);
    };
    // Whether the sequence this loop hands out is only asked for its last element or its emptiness
    // (or nobody reads it). The answer is the one the execution plan and the reverse pass read
    // (terminal_readers.h). A sequence read as a whole keeps the old path, where each round's
    // value is a scan output; a terminal-read sequence needs no per-round storage at all.
    std::uint8_t sequenceQuestions = 0;
    const bool deliveredTerminal =
        states > 0 && camel::runtime::terminal_readers_detail::loopDeliveredSequenceIsReadWith(
                          *g,
                          calleeOf,
                          factReader,
                          ref,
                          camel::runtime::terminal_readers_detail::kLastRoundOrCountQuestions,
                          false,
                          &sequenceQuestions);
    // The body's components, in the layout camel/runtime/loop.h states: the state values and then
    // one collected value per collection slot. A collecting loop's body gives them as one tuple,
    // and the export reads them one by one (below), because a state that is the collection is
    // not carried and its `append` is not a value the model has. A loop that collects nothing
    // still reads its components for a single state directly and for several states as their
    // tuple FILL, so an outer var grown by append can be recognised from the graph (see
    // appendedArrayState).
    std::vector<gc_node_ref_t> components;
    if (scans != 0) {
        components = loopBodyComponents(*g, loop);
        if (components.empty()) {
            unsupported(
                act,
                "the body of a loop that collects does not give its result as the tuple of the "
                "state values and one value per collection slot");
        }
    } else if (states == 1) {
        components.push_back(loop.nextState());
    } else if (states > 1) {
        components = loopBodyComponents(*g, loop);
    }
    std::vector<Value> init(states);
    for (size_t j = 0; j < states; ++j) {
        init[j] = eval(act, loop.initialState(j));
    }

    // `collect(s)` over a loop that delivers a stream is a loop whose state is the array of the
    // stream's elements. The last element of that array is the source loop's final state, and its
    // emptiness is whether the source loop ran no round. When nothing else reads the collected
    // array, the source loop is exported in final-state form and this collection loop is not
    // emitted: `last` and `is_empty` read the source loop's end state directly. This is the shape
    // the language writes for `(loop ... while ...)->last` in a function (prelude.cml, `last` of a
    // stream), and it is the same road for `for` and `while`: the source loop's own value type
    // decides whether it delivers a stream, not how the loop was spelled.
    // A collection loop that keeps its own condition may stop before the source stream ends, so
    // its last collected value need not be the source loop's final state.
    if (scans != 0 && states == 1 && deliveredTerminal && loop.condRegion() == 0) {
        if (const std::optional<gc_node_ref_t> iterable = loop.iterable()) {
            const gc_node_ref_t sourceRef = throughGatesOf(*g, *iterable);
            const bool sourceIsStreamLoop =
                g->view().kindOf(sourceRef) == camel::graph::NodeKind::Loop &&
                g->node(sourceRef) != nullptr &&
                type::asStreamType(g->node(sourceRef)->dataType()) != nullptr &&
                camel::runtime::loopOf(*g, sourceRef).stateCount() > 0;
            const auto appended = sourceIsStreamLoop
                                      ? appendedArrayState(*g, loop, components, init, 0, true)
                                      : std::nullopt;
            // The collapse reads the source loop's final state. That is the collected element
            // only when every round appends exactly the element this loop iterates over: a
            // comprehension that knows the round (`[v * 2 for v in s]`) appends a computed value
            // and must not be read as the source loop's last state.
            bool readsOnlyLast = false;
            if (appended.has_value() && appended->element != camel::runtime::kInvalidNodeRef) {
                if (const std::optional<gc_node_ref_t> elementPort = loop.bodyElementParam()) {
                    readsOnlyLast =
                        throughGatesOf(*g, appended->element) == throughGatesOf(*g, *elementPort);
                }
            }
            // The collected array is read only through `access(..., 0)` and terminal readers of
            // that access. Any other use of this loop's value (returning the whole array, reading
            // a state component) is not this shape.
            if (readsOnlyLast) {
                const auto dataUsers = [&](gc_node_ref_t value) {
                    std::vector<gc_node_ref_t> users;
                    for (gc_node_ref_t user : g->uses().norm(value)) {
                        users.push_back(user);
                    }
                    for (gc_node_ref_t user : g->uses().with(value)) {
                        users.push_back(user);
                    }
                    return users;
                };
                for (gc_node_ref_t user : dataUsers(ref)) {
                    if (operUriOf(g->view(), user) != camel::core::kAccessOperatorUri ||
                        g->normInputsOf(user).size() != 1 || g->withInputsOf(user).size() != 1 ||
                        g->normInputsOf(user).front() != ref) {
                        readsOnlyLast = false;
                        break;
                    }
                    const Value place = eval(act, g->withInputsOf(user).front());
                    if (!place.isConstant() || place.ty == nullptr ||
                        place.ty->code() != TypeCode::Int64 ||
                        rtdata::fromSlot<int64_t>(place.slot) != 0) {
                        readsOnlyLast = false;
                        break;
                    }
                    bool sawReader = false;
                    if (!camel::runtime::terminal_readers_detail::usesOfSequenceAreInWith(
                            *g,
                            calleeOf,
                            factReader,
                            user,
                            camel::runtime::terminal_readers_detail::kLastRoundOrCountQuestions,
                            sawReader,
                            0) ||
                        !sawReader) {
                        readsOnlyLast = false;
                        break;
                    }
                }
            }
            // The source loop has no data user other than the gate this collection loop reads its
            // iterable through: a stream read anywhere else would need the per-round shape this
            // final-state export does not build.
            if (readsOnlyLast) {
                for (gc_node_ref_t user : g->uses().norm(sourceRef)) {
                    if (user == ref) {
                        continue;
                    }
                    if (g->view().kindOf(user) != camel::graph::NodeKind::Gate) {
                        readsOnlyLast = false;
                        break;
                    }
                    const auto gateUsers = g->uses().norm(user);
                    if (gateUsers.empty() ||
                        std::ranges::any_of(gateUsers, [&](gc_node_ref_t u) { return u != ref; })) {
                        readsOnlyLast = false;
                        break;
                    }
                }
                for (gc_node_ref_t user : g->uses().with(sourceRef)) {
                    static_cast<void>(user);
                    readsOnlyLast = false;
                    break;
                }
            }
            if (readsOnlyLast) {
                Value sourceFinal, sourceEmpty;
                evalLoopNode(act, sourceRef, &sourceFinal, &sourceEmpty);
                if (sourceEmpty.camelType == nullptr) {
                    unsupported(
                        act,
                        "the stream this collection reads is the value of a loop with neither a "
                        "condition nor a stated trip count, so the export cannot say whether the "
                        "collected sequence is empty");
                }
                std::vector<Value> fields;
                fields.reserve(loop.valueComponentCount());
                for (size_t i = 0; i < loop.valueComponentCount(); ++i) {
                    fields.push_back(Value::terminal(sourceFinal, sourceEmpty));
                }
                if (!loop.valueIsTuple()) {
                    return Value::terminal(std::move(sourceFinal), std::move(sourceEmpty));
                }
                return Value::aggregate(loop.valueType(), std::move(fields));
            }
        }
    }

    // Which state is an array the loop collects into (see stateIsTheCollection): such a state is
    // not carried, and the scan output is the value it has after the loop. A terminal-read
    // sequence is not scanned at all (see below): its final state arrives as the Loop's carried
    // state or as the append-grown state's own scan slot, never as a collected state sequence.
    std::vector<std::optional<size_t>> fromScan(states);
    for (size_t j = 0; j < states && scans != 0 && !deliveredTerminal; ++j) {
        for (size_t c = 0; c < scans; ++c) {
            if (stateIsTheCollection(*g, loop, components, init, j, c)) {
                fromScan[j] = c;
                break;
            }
        }
    }
    // An outer `var` the body grows by append is not a position of the loop's value, so the
    // builder makes no collection slot for it: the export recognises that shape from the graph
    // and gives it a scan slot of its own, after the loop's own collection slots. The scan's
    // output is the state's value after the loop, exactly as for a declared collection.
    // A loop that collects a value no scan output can carry is refused whichever way a state
    // overlaps its collection; leave that overlap to `sequenceCarried` below, which names it,
    // rather than resolving it here and failing later at the collected value.
    bool everyCollectionScans = true;
    for (size_t c = 0; c < scans; ++c) {
        if (!collectionScansAsTensors(loop.collectionElemType(c))) {
            everyCollectionScans = false;
            break;
        }
    }
    std::vector<SyntheticCollection> synthetic;
    if (!components.empty() && (everyCollectionScans || deliveredTerminal)) {
        for (size_t j = 0; j < states; ++j) {
            if (fromScan[j].has_value()) {
                continue;
            }
            if (const auto appended = appendedArrayState(*g, loop, components, init, j)) {
                synthetic.push_back(
                    SyntheticCollection{j, appended->element, appended->elementType});
                fromScan[j] = scans + synthetic.size() - 1;
            }
        }
    }
    const size_t collections = scans + synthetic.size();
    // A Loop carries tensors, scalars, and tuples or structs of them: what a recursion carries,
    // checked the same way (emitLoop checks the shapes of each round). Asked before the array that
    // is both a state and a collected value is read as one: a state the Loop cannot carry has
    // nothing to say about which of the two owners an array has, and the answer that names the
    // construct the program wrote is the state's own.
    for (size_t j = 0; j < states; ++j) {
        if (fromScan[j].has_value()) {
            continue;
        }
        std::vector<Value> leaves;
        if (!carriableLeaves(init[j], leaves)) {
            unsupported(
                act,
                std::format(
                    "state {} of the loop is {}, and a Loop carries tensors and scalars and "
                    "tuples and structs of them",
                    j + 1,
                    carriedKind(init[j])));
        }
    }
    // The states the Loop carries, in the order they are carried: the ones that are no
    // collection, and the position each has in the vector emitLoopScanning works with.
    //
    // A claimed collection whose append is *also* a collected value is the case this has to split:
    // the same node serves the state's next value and one scan slot (`components[j] ==
    // components[states + c]`), so the array is one value two paths could own. Reading it out of
    // the scan is impossible -- one round's value is the whole array grown so far, and a scan
    // output is one tensor of a fixed shape per round -- so it is carried as a sequence instead: a
    // `SequenceEmpty` init, `SequenceInsert` a round, `ConcatFromSequence` for whoever wants the
    // array. The node both positions name is then evaluated once (the memo has it), and the scan
    // slot it duplicated is not a Loop output at all: `fields` below is built at export time, so
    // that slot's field is the concatenation taken after the Loop. One array, one path.
    std::vector<std::optional<size_t>> sequenceCarried(states);
    for (size_t j = 0; j < states && scans != 0 && !deliveredTerminal; ++j) {
        // Only an append can be the array's writer: any other component is one value of the round
        // that happens to sit in two places (a counter carried as a state and collected as a slot
        // is the ordinary case), and its scan slot stays a scan output.
        const std::string_view componentUri = operUriOf(g->view(), components[j]);
        const bool isAppend = componentUri == camel::core::uri::StructAppendArr ||
                              componentUri == camel::core::uri::StructAppendArrOwned;
        if (!isAppend) {
            continue;
        }
        std::optional<size_t> duplicated;
        for (size_t c = 0; c < scans; ++c) {
            if (components[j] == components[states + c]) {
                duplicated = c;
                break;
            }
        }
        if (!duplicated.has_value()) {
            continue;
        }
        if (!fromScan[j].has_value()) {
            unsupported(
                act,
                "the same array is both a carried state and a collected value of the loop, and "
                "neither is the other's only writer; the export cannot tell which one it is");
        }
        sequenceCarried[j] = duplicated;
        fromScan[j]        = std::nullopt;
    }
    std::vector<Value> carriedInit;
    std::vector<std::optional<size_t>> carriedAt(states);
    for (size_t j = 0; j < states; ++j) {
        if (fromScan[j].has_value()) {
            continue;
        }
        carriedAt[j] = carriedInit.size();
        if (const std::optional<size_t> slot = sequenceCarried[j]) {
            // The element the collection holds: the type the append inserts, which is the type of
            // the node feeding the append's `with` operand (a collection of scalars is carried as
            // rank-1 elements; see sequenceElementFacts).
            const auto withIns = g->withInputsOf(components[j]);
            type::Type *elemTy = withIns.empty() ? nullptr : g->node(withIns.front())->dataType();
            const TensorFacts element =
                elemTy != nullptr ? tensor::tensorFactsOf(elemTy) : TensorFacts{};
            const TensorFacts carried = sequenceElementFacts(element);
            if (!carried.dtype) {
                unsupported(
                    act,
                    "the elements of the array a loop collects have no dtype the model states");
            }
            (void)slot;
            carriedInit.push_back(sequenceEmptyValue(carried, emitter_));
        } else {
            carriedInit.push_back(init[j]);
        }
    }
    // What the regions read from outside the loop is the model's own: translated before the
    // body, so their nodes stay outside the Loop's body graph (a constant is an initializer of
    // the model, visible from the body anyway).
    for (gc_node_ref_t outside : loop.externalInputs()) {
        (void)eval(act, outside);
    }

    // The sequence, the trip count it stands for and the element it gives each round.
    std::optional<Value> sequence;
    bool interval = false;
    std::optional<std::string> trip;
    std::vector<Value> bounds;
    if (const auto iterable = loop.iterable()) {
        sequence.emplace(eval(act, *iterable));
        interval = g->loopIterableFormOf(ref) == camel::core::LoopIterableForm::Interval;
        if (interval) {
            // `for i in a..b` carries the pair of its bounds, not an array of the elements.
            if (sequence->isAggregate()) {
                bounds = sequence->fields;
            } else if (sequence->isConstant() && sequence->ty && sequence->slot != NullSlot) {
                bounds = elementsOf(sequence->slot, sequence->ty);
            }
            if (bounds.size() != 2) {
                unsupported(act, "the interval of a 'for' loop is not written as its two bounds");
            }
            trip = emitter_.node(
                "Sub",
                {emitter_.operand(bounds[1], TypeCode::Int64),
                 emitter_.operand(bounds[0], TypeCode::Int64)},
                {},
                "loop_trip");
        } else {
            const TensorFacts facts = factsOf(*sequence);
            if (facts.shape && !facts.shape->empty() && (*facts.shape)[0].has_value()) {
                trip = int64ScalarOperand(emitter_, *(*facts.shape)[0]);
            } else {
                const std::string shape =
                    emitter_.node("Shape", {emitter_.operand(*sequence)}, {}, "loop_shape");
                trip = emitter_.node(
                    "Gather",
                    {shape, int64ScalarOperand(emitter_, 0)},
                    {Attribute::makeInt("axis", 0)},
                    "loop_trip");
            }
        }
    }

    // The number of rounds, when the export knows it: the length a collected array states. A
    // trip count that depends on the input stays open, and so does the array's first dimension.
    std::optional<int64_t> tripExtent;
    const auto constantInt = [](const Value &v) -> std::optional<int64_t> {
        if (!v.isConstant()) {
            return std::nullopt;
        }
        const std::optional<tensor::ops::ConstArg> arg = constArgOf(v);
        if (!arg) {
            return std::nullopt;
        }
        if (const auto *asInt = std::get_if<int64_t>(&*arg)) {
            return *asInt;
        }
        return std::nullopt;
    };
    if (loop.iterable()) {
        if (interval) {
            const auto low = constantInt(bounds[0]), high = constantInt(bounds[1]);
            if (low && high) {
                tripExtent = std::max<int64_t>(0, *high - *low);
            }
        } else {
            const TensorFacts facts = factsOf(*sequence);
            if (facts.shape && !facts.shape->empty()) {
                tripExtent = (*facts.shape)[0];
            }
        }
    }
    if (loop.condRegion() != 0) {
        // A loop that also checks a condition each round runs *at most* the trip count's rounds:
        // the condition can end it earlier, so how many values it collects is decided while it
        // runs even when the iterable's length is stated (`for x in xs while ...`). The array's
        // first dimension is therefore left for the run to decide, and ONNX states it as a
        // dimension with neither a value nor a name (onnx/defs/controlflow/old.cc,
        // `LoopInferenceFunction_opset13`: "per iteration output. first dimension will be number
        // of iterations but we don't know that value yet" -- it adds an empty dimension).
        tripExtent.reset();
    }

    // The condition of the first round, on the values the loop starts from: an ONNX Loop checks
    // its condition input before it runs the body, and the source checks the condition of a
    // round before that round's body (design principles 4.3), so a loop whose condition is
    // false from the start runs no round at all.
    std::optional<std::string> firstCond;
    if (loop.condRegion() != 0) {
        Activation guard;
        guard.graph = g;
        guard.ports = act.ports;
        guard.memo  = act.memo;
        guard.memo.emplace_back();
        for (size_t j = 0; j < states; ++j) {
            guard.ports.emplace(loop.condStateParam(j), init[j]);
        }
        guard.ports.emplace(
            loop.roundPort(),
            Value::symbolicScalar(int64ScalarOperand(emitter_, 0), type::Type::Int64()));
        firstCond = emitter_.operand(eval(guard, loop.condResult()), TypeCode::Bool);
    }
    // Whether the loop ran no round at all: the same question `is_empty` asks of the sequence it
    // delivers. A loop with a condition asks it before its first round; a counted loop asks
    // whether its trip count is zero. Both are answers the export has already computed above.
    Value emptyValue;
    if (loop.condRegion() != 0) {
        // A `for ... while` loop runs no round when either its condition is false before the first
        // round or its trip count is zero; both questions decide emptiness.
        const std::string condEmpty =
            emitter_.node("Not", {*firstCond}, {}, "loop_empty_condition");
        if (trip) {
            const std::string tripEmpty = emitter_.node(
                "Equal",
                {*trip, int64ScalarOperand(emitter_, 0)},
                {},
                "loop_empty_trip");
            emptyValue = Value::symbolicScalar(
                emitter_.node("Or", {condEmpty, tripEmpty}, {}, "loop_empty"),
                type::Type::Bool());
        } else {
            emptyValue = Value::symbolicScalar(condEmpty, type::Type::Bool());
        }
    } else if (trip) {
        emptyValue = Value::symbolicScalar(
            emitter_.node("Equal", {*trip, int64ScalarOperand(emitter_, 0)}, {}, "loop_empty"),
            type::Type::Bool());
    }
    if (deliveredTerminal && emptyValue.camelType == nullptr &&
        (sequenceQuestions & camel::runtime::terminal_readers_detail::sequenceQuestion(
                                 camel::core::SequenceUse::Count))) {
        unsupported(
            act,
            "a loop sequence is read for its emptiness, and the loop has neither a condition nor "
            "a stated trip count the export can tell an empty run from a non-empty one by");
    }

    const LoopBody body = [&](const Value &iter, const std::vector<Value> &state)
        -> std::pair<std::optional<std::string>, std::vector<Value>> {
        // The round's graph is the loop's own graph (its regions are parts of it): the ports
        // are what the state and the element are bound to, and a memo layer of its own keeps
        // what the round computes inside the body graph.
        Activation round;
        round.graph = g;
        round.ports = act.ports;
        round.memo  = act.memo;
        round.memo.emplace_back();
        if (const auto elementPort = loop.bodyElementParam()) {
            Value element;
            if (interval) {
                element = Value::symbolicScalar(
                    emitter_.node(
                        "Add",
                        {emitter_.operand(bounds[0], TypeCode::Int64),
                         emitter_.operand(iter, TypeCode::Int64)},
                        {},
                        "loop_element"),
                    type::Type::Int64());
            } else {
                const std::string name = emitter_.node(
                    "Gather",
                    {emitter_.operand(*sequence), emitter_.operand(iter, TypeCode::Int64)},
                    {Attribute::makeInt("axis", 0)},
                    "loop_element");
                element = elementValueOf(name, g->node(*elementPort)->dataType(), factsOf(*sequence));
            }
            round.ports.emplace(*elementPort, std::move(element));
        }
        for (size_t j = 0; j < states; ++j) {
            // A state that is the collection is bound to nothing: its one use is the `append` this
            // round does not evaluate, and stateIsTheCollection proved that is the only one. A
            // state that is the collection *and* whose append is a collected value is bound to the
            // sequence it is carried as -- and the append is evaluated, because a scan slot names
            // it too.
            round.ports.emplace(
                loop.bodyStateParam(j),
                fromScan[j].has_value() ? Value{} : state[*carriedAt[j]]);
        }
        round.ports.emplace(loop.roundPort(), iter);
        std::vector<Value> next;
        if (collections == 0) {
            const Value result = eval(round, loop.nextState());
            next = loopNextState(result, states);
            if (next.empty()) {
                unsupported(act, "the body of a loop does not give one value per state value");
            }
        } else {
            // The components are evaluated one by one: a state that is the collection is given by
            // `append` of its own port, which is no value of the model's, and what the round
            // collects is the value that append takes.
            for (size_t j = 0; j < states; ++j) {
                if (!fromScan[j].has_value()) {
                    next.push_back(eval(round, components[j]));
                }
            }
            const auto appendColumns = [&](const Value &value) {
                std::vector<Value> leaves;
                flattenValue(value, leaves);
                next.insert(next.end(), leaves.begin(), leaves.end());
            };
            for (size_t c = 0; c < scans; ++c) {
                // A terminal-read sequence is not scanned: its value after the loop is the final
                // state, which is carried or comes from the append-grown state's own scan slot.
                if (deliveredTerminal) {
                    break;
                }
                // A slot whose node is a carried state's append is not collected: the append is the
                // state's next value (a sequence), and the array that slot would collect has no one
                // shape per round. The array is `ConcatFromSequence` of the state, after the Loop.
                if (std::ranges::any_of(sequenceCarried, [c](const std::optional<size_t> &slot) {
                        return slot.has_value() && *slot == c;
                    })) {
                    continue;
                }
                appendColumns(eval(round, components[states + c]));
            }
            // An outer var the graph grows by append contributes the element its append takes,
            // not the array itself: the array is the scan output the Loop stacks from these.
            for (const SyntheticCollection &collection : synthetic) {
                appendColumns(eval(round, collection.element));
            }
        }
        // The condition the next round is checked with: the source's condition on the state this
        // round produced, which is the state the next round starts from. `next` holds the carried
        // states in carried order and *then* the collected values, so a state's next value sits at
        // its carried position (`carriedAt`), not at its state index.
        std::optional<std::string> cont;
        if (loop.condRegion() != 0) {
            for (size_t j = 0; j < states; ++j) {
                // A state that is the collection is bound to nothing, the same way the body binds
                // it above: the array the rounds are still appending to is not a value the model
                // has, and its length so far is the rounds so far.
                round.ports.insert_or_assign(
                    loop.condStateParam(j),
                    fromScan[j].has_value() ? Value{} : next[*carriedAt[j]]);
            }
            cont = emitter_.operand(eval(round, loop.condResult()), TypeCode::Bool);
        }
        return {cont, std::move(next)};
    };

    // The scan outputs: the element type the loop's own type declares (what one round collects),
    // split into the tensors it is made of -- one scan output each, in the order `flattenValue`
    // gives a value's leaves, so that a struct slot's fields are columns and each has its own name
    // and its own dtype and shape. A slot whose element is one tensor is one column, and the array
    // it hands out at the exit is the scan output itself. The shape of a round's value is what the
    // round states, which the body gives. A slot whose node is a carried state's append is not a
    // scan output (see sequenceCarried above).
    const auto isSequenceSlot = [&](size_t c) {
        return std::ranges::any_of(sequenceCarried, [c](const std::optional<size_t> &slot) {
            return slot.has_value() && *slot == c;
        });
    };
    std::vector<ScanColumn> scanColumns; // one entry per scan output, in the Loop's output order
    std::vector<size_t> scanFirstColumn(collections, 0); // per slot: the first column it owns
    std::vector<size_t> scanColumnCount(collections, 0); // per slot: how many columns it owns
    std::vector<Value> scanStandIn(collections);         // per slot: the stand-in stating its split
    for (size_t c = 0; c < collections; ++c) {
        if (c < scans && (deliveredTerminal || isSequenceSlot(c))) {
            continue;
        }
        type::Type *element =
            c < scans ? loop.collectionElemType(c) : synthetic[c - scans].elementType;
        if (element == nullptr) {
            unsupported(
                act, std::format("collection slot {} of the loop has no element type", c + 1));
        }
        // The type states the split and `flattenValue` states its order: the stand-in is walked by
        // that one statement (see standingInFor), so a column's field path, dtype and shape come
        // from the rule the forward export already splits a value by, not from a second one.
        Value standIn = standingInFor(element);
        std::vector<Value> leaves;
        flattenValue(standIn, leaves);
        scanStandIn[c]     = std::move(standIn);
        scanFirstColumn[c] = scanColumns.size();
        for (size_t k = 0; k < leaves.size(); ++k) {
            const Value &leaf = leaves[k];
            const TensorFacts facts =
                leaf.ty != nullptr ? tensor::tensorFactsOf(leaf.ty) : TensorFacts{};
            if (!facts.dtype) {
                const std::string what = leaf.label.empty() ? std::string("the value itself")
                                                            : std::format("field {}", leaf.label);
                unsupported(
                    act,
                    std::format(
                        "the {}-th value a round collects (slot {}) splits into {}, and {} is not "
                        "a "
                        "tensor the model can state: a scan output is one tensor of one dtype and "
                        "one shape",
                        c + 1,
                        c + 1,
                        element->toString(),
                        what));
            }
            ScanColumn column;
            column.facts   = facts;
            column.slot    = c;
            column.ordinal = k;
            column.field   = leaf.label;
            scanColumns.push_back(std::move(column));
        }
        scanColumnCount[c] = scanColumns.size() - scanFirstColumn[c];
    }

    const LoopEmission emission =
        emitLoopScanning(act, trip, carriedInit, body, scanColumns, tripExtent, firstCond);
    // The loop's value, in the layout camel/runtime/loop.h states: the state values, then one
    // array per collection slot. A state that is the collection is read out of the scan output; a
    // slot whose node is a carried state's append is read out of the sequence *after* the Loop --
    // `fields` is this function's own layout, not the Loop's output order, so the slot still gets a
    // field while the Loop itself does not write it.
    const auto scanSlotValue = [&](size_t c) -> Value {
        const size_t columns = scanColumnCount[c];
        if (columns == 1 && !scanStandIn[c].isAggregate()) {
            // The slot collects one tensor: its array is the scan output itself, no rebuilding.
            return emission.scans[scanFirstColumn[c]];
        }
        // The slot collects a struct or a tuple: the slot's own columns are its fields, stacked
        // along the rounds, and `rebuildValue` puts them back into a value of the loop's type --
        // the same statement the state path uses for a carried struct's leaves.
        std::vector<Value> columnValues;
        for (size_t k = 0; k < columns; ++k) {
            columnValues.push_back(emission.scans[scanFirstColumn[c] + k]);
        }
        size_t next = 0;
        return rebuildValue(scanStandIn[c], columnValues, next);
    };
    std::vector<Value> fields(states + scans);
    std::vector<Value> finalStates(states);
    for (size_t j = 0; j < states; ++j) {
        finalStates[j] =
            fromScan[j].has_value() ? scanSlotValue(*fromScan[j]) : emission.states[*carriedAt[j]];
        fields[j] = finalStates[j];
    }
    // The last element a collection would hand out: the state it collects (a sequence of that
    // state's values) or the tuple of all states (a sequence of the rounds' rows). Both are the
    // final states already computed above; no per-round scan is needed for a terminal read.
    std::vector<type::Type *> stateTypes;
    stateTypes.reserve(states);
    for (size_t j = 0; j < states; ++j) {
        stateTypes.push_back(loop.stateType(j));
    }
    const auto finalTupleValue = [&]() -> Value {
        if (states == 1) {
            return finalStates.front();
        }
        return Value::aggregate(type::TupleType::create(stateTypes), finalStates);
    };
    const auto collectionLastValue = [&](size_t c) -> Value {
        type::Type *element = loop.collectionElemType(c);
        if (element != nullptr) {
            for (size_t j = 0; j < states; ++j) {
                if (stateTypes[j] == element) {
                    return finalStates[j];
                }
            }
            if (stateTypes.size() > 1 && element == type::TupleType::create(stateTypes)) {
                return finalTupleValue();
            }
        }
        return finalTupleValue();
    };
    for (size_t c = 0; c < scans; ++c) {
        if (deliveredTerminal) {
            fields[states + c] = Value::terminal(collectionLastValue(c), emptyValue);
            continue;
        }
        if (isSequenceSlot(c)) {
            for (size_t j = 0; j < states; ++j) {
                if (sequenceCarried[j] == c) {
                    fields[states + c] =
                        concatFromSequence(emission.states[*carriedAt[j]], emitter_);
                }
            }
            continue;
        }
        fields[states + c] = scanSlotValue(c);
    }
    if (finalStateOut != nullptr) {
        *finalStateOut = finalTupleValue();
        if (emptyOut != nullptr) {
            *emptyOut = emptyValue;
        }
        return finalTupleValue();
    }
    if (!loop.valueIsTuple()) {
        return fields.front();
    }
    // Several state values: the loop's value is their tuple, which is what its consumers read
    // component by component (a struct state is one component, rebuilt as its own type).
    return Value::aggregate(loop.valueType(), std::move(fields));
}

Value Evaluator::evalEachNode(Activation &act, gc_node_ref_t ref) {
    GCGraph *g                            = act.graph;
    const camel::runtime::GCEachBody each = g->eachBodyOf(ref);
    // A comprehension is one EACH node: the rounds are the elements of the array its space names,
    // the body is a region of this graph (so a round is not a call), and the round port is the
    // node's `with` input (`graph_runtime_support.cpp` lays the plan out by that). Only the form
    // whose value is what every round gives is lowered here: the array of the rounds' results.
    if (each.join != camel::runtime::EachJoin::Collect) {
        // `each arrived` is named as the construct it is: its value lists the rounds' answers in
        // the order they finish, which is no array position, so a model cannot give each round's
        // answer a place in the result. Every other join keeps the generic sentence with its name.
        if (each.join == camel::runtime::EachJoin::Arrived) {
            unsupported(
                act,
                "the export lowers a comprehension only with join `collect`, the array of every "
                "round's result by position; this is an `each arrived`, whose value lists the "
                "rounds' answers in the order they finish, not by their positions in the "
                "iteration space");
        }
        unsupported(
            act,
            std::string(
                "the export lowers a comprehension only with join `collect`, the array of "
                "every round's result by position; this one's join is `") +
                camel::runtime::eachJoinName(each.join) + "`");
    }
    const camel::runtime::ControlRegions regions(*g);
    const uint32_t bodyRegion = regions.eachBodyOf(ref);
    if (bodyRegion == 0) {
        unsupported(act, "a comprehension has no body region, so it has no round to translate");
    }
    // The condition comes first: a comprehension with an `if` keeps only the rounds its condition
    // accepts, so its length is decided while the model runs -- and that is also why its join is
    // not `collect`. Naming the condition says what the program wrote; naming the join would name a
    // consequence of it.
    //
    // No test reaches this branch today: the front end writes an `if` comprehension as a `keep`
    // join and no condition region, which `refuse_each_if` measures. It is kept because it names a
    // shape the lowering cannot express, not because a case covers it.
    if (regions.eachCondOf(ref) != 0) {
        unsupported(
            act,
            "a comprehension with an `if` collects only the rounds its condition accepts: its "
            "length is decided while the model runs, and the export lowers a comprehension "
            "whose every round contributes a value");
    }
    if (each.spaceForm != 0) {
        unsupported(
            act,
            "a comprehension over a range is not translated: the export lowers one over an "
            "array, whose elements are the rounds");
    }
    const auto norm = g->normInputsOf(ref);
    const auto with = g->withInputsOf(ref);
    if (norm.size() != 1 || with.empty()) {
        unsupported(
            act,
            std::format(
                "a comprehension over an array takes one iteration space and the port the "
                "round is counted in (this one takes {} and {})",
                norm.size(),
                with.size()));
    }
    const Value xs          = eval(act, norm.front());
    const TensorFacts array = factsOf(xs);
    if (!array.dtype) {
        unsupported(
            act,
            "the array a comprehension walks has no element type, and a round's value is stated "
            "by it");
    }
    // One port per component of the element: the round's element is what the body reads by those
    // ports (`builder_control.cpp` declares them from the element's type).
    const auto ports = g->regionPorts(bodyRegion);
    // No test reaches this branch either: a round of a comprehension gives one value by
    // construction (the builder declares one port per component of the element), and a
    // comprehension over an array no tensor can hold is refused before this, at the state the
    // collection starts from (`refuse_each_string_element` measures that message). Kept for the
    // same reason as the condition branch above.
    if (ports.size() != 1) {
        unsupported(
            act,
            std::format(
                "a round of a comprehension gives {} values, and the export lowers a round "
                "that gives one",
                ports.size()));
    }
    const auto *elementNode = g->node(ports.front());
    type::Type *elementType = elementNode == nullptr ? nullptr : elementNode->dataType();
    if (elementType == nullptr) {
        unsupported(act, "the element a comprehension walks has no type");
    }
    const camel::runtime::GCRegion *eachBody = g->region(bodyRegion);
    if (eachBody == nullptr || eachBody->result == camel::runtime::kInvalidNodeRef) {
        unsupported(act, "the body of a comprehension gives no value");
    }
    // What one round gives: the array's element type, and the element's shape, which the array
    // states by dropping the iterated axis (`f32[4]` says a round gives one f32; an open rank
    // leaves the shape to the element's own type).
    const auto roundFacts = [&]() -> TensorFacts {
        switch (elementType->code()) {
        case TypeCode::Bool:
        case TypeCode::Int32:
        case TypeCode::Int64:
        case TypeCode::Float32:
        case TypeCode::Float64:
            return TensorFacts{array.dtype, tensor::StaticShape{}};
        default:
            break;
        }
        TensorFacts facts = tensor::tensorFactsOf(elementType);
        if (!facts.shape && array.shape && array.shape->size() > 1) {
            facts.shape = tensor::StaticShape(array.shape->begin() + 1, array.shape->end());
        }
        return facts;
    };
    const TensorFacts perRound = roundFacts();
    if (!perRound.dtype) {
        unsupported(
            act,
            std::format(
                "a round of a comprehension gives {}, which the model cannot state: the array it "
                "is collected into is one tensor of one dtype",
                elementType->toString()));
    }
    // The element of a round is `Gather(xs, round)` -- the element the interpreter takes -- and the
    // round it is counted in is the node's last `with` input (`builder_control.cpp`: the body's
    // result, then the condition's, then the slot the rounds are counted in).
    const auto roundOf = [&](const std::string &index) {
        const std::string name = emitter_.node(
            "Gather",
            {emitter_.operand(xs, array.dtype), index},
            {Attribute::makeInt("axis", 0)},
            "each_element");
        return elementValueOf(name, elementType, array);
    };
    const auto roundActivation = [&]() {
        // The round is a region of this graph, so its activation is this one with a memo layer of
        // its own: what a round computes lives in the subgraph that round is emitted in.
        Activation round;
        round.graph = g;
        round.ports = act.ports;
        round.memo  = act.memo;
        round.memo.emplace_back();
        return round;
    };
    if (array.shape && !array.shape->empty() && (*array.shape)[0].has_value()) {
        // The length is known when the model is written, so the rounds are too: each is emitted
        // once, on its own element, and the array is the rounds' values in round order (a rank-0
        // element is unsqueezed to the length-1 row `Concat` joins). No Loop is needed.
        const int64_t rounds = *(*array.shape)[0];
        std::vector<Value> results;
        results.reserve(static_cast<size_t>(rounds));
        for (int64_t round = 0; round < rounds; ++round) {
            Activation each = roundActivation();
            each.ports.insert_or_assign(
                ports.front(),
                roundOf(int64ScalarOperand(emitter_, round)));
            each.ports.insert_or_assign(
                with.back(),
                Value::symbolicScalar(int64ScalarOperand(emitter_, round), type::Type::Int64()));
            results.push_back(eval(each, eachBody->result));
        }
        std::vector<std::string> rows;
        rows.reserve(results.size());
        for (const Value &result : results) {
            rows.push_back(emitter_.node(
                "Unsqueeze",
                {emitter_.operand(result, array.dtype), emitter_.int64s(std::vector<int64_t>{0})},
                {},
                "each_round"));
        }
        const std::string collected =
            emitter_.node("Concat", rows, {Attribute::makeInt("axis", 0)}, "each_collect");
        tensor::StaticShape shape{rounds};
        if (perRound.shape) {
            shape.insert(shape.end(), perRound.shape->begin(), perRound.shape->end());
        }
        return Value::symbolic(collected, array.dtype, shape);
    }
    // The length is not known when the model is written: the rounds are an ONNX Loop whose trip
    // count is read from the array's shape at run time (`Shape` + `Gather`), the mechanism the
    // source's own loops are emitted through (evalLoopNode), so there is one loop lowering and not
    // a second. One scan output per tensor of a round's value; the rounds' values stacked along the
    // new first axis are the array the node's value is, and their number is the dimension the model
    // does not state.
    const std::string shapeName = emitter_.node("Shape", {emitter_.operand(xs)}, {}, "each_shape");
    const std::string trip      = emitter_.node(
        "Gather",
        {shapeName, int64ScalarOperand(emitter_, 0)},
        {Attribute::makeInt("axis", 0)},
        "each_trip");
    std::vector<ScanColumn> columns(1);
    columns.front().facts       = perRound;
    columns.front().slot        = 0;
    columns.front().ordinal     = 0;
    const LoopEmission emission = emitLoopScanning(
        act,
        trip,
        {},
        [&](const Value &round, const std::vector<Value> &) {
            Activation one = roundActivation();
            one.ports.insert_or_assign(
                ports.front(),
                roundOf(emitter_.operand(round, TypeCode::Int64)));
            one.ports.insert_or_assign(with.back(), round);
            return std::pair<std::optional<std::string>, std::vector<Value>>{
                std::nullopt,
                {eval(one, eachBody->result)}};
        },
        columns,
        std::nullopt,
        std::nullopt);
    return emission.scans.front();
}

namespace {

/// The values of `full` at the positions marked in `mask`.
std::vector<Value> pick(std::span<const Value> full, const std::vector<bool> &mask) {
    std::vector<Value> out;
    for (size_t k = 0; k < full.size(); ++k) {
        if (mask[k]) {
            out.push_back(full[k]);
        }
    }
    return out;
}

/// `base` with the positions marked in `mask` replaced by `values`, in order.
std::vector<Value>
place(std::span<const Value> base, const std::vector<bool> &mask, std::span<const Value> values) {
    std::vector<Value> out(base.begin(), base.end());
    size_t next = 0;
    for (size_t k = 0; k < out.size(); ++k) {
        if (mask[k]) {
            out[k] = values[next++];
        }
    }
    return out;
}

} // namespace

Value Evaluator::linearBody(
    const LinearFrame &f, std::span<const Value> state, size_t arm, const Value *hole) {
    Activation body = activationOf(f.fn, state);
    const LinearCtx ctx{.frame = &f, .arm = arm, .hole = hole};
    body.linear = &ctx;
    ++closuresWanted_;
    try {
        Value v = eval(body, runtime::resolveRuntimeTailValueRef(f.fn));
        --closuresWanted_;
        return v;
    } catch (...) {
        --closuresWanted_;
        throw;
    }
}

std::vector<Value> Evaluator::linearNext(const LinearFrame &f, std::span<const Value> state) {
    Activation body = activationOf(f.fn, state);
    const LinearCtx ctx{.frame = &f, .arm = f.recArm, .hole = nullptr};
    body.linear = &ctx;
    return callArguments(body, f.site, f.fn);
}

std::string
Evaluator::linearCont(Activation &act, const LinearFrame &f, std::span<const Value> state) {
    Activation body  = activationOf(f.fn, state);
    const Value cond = eval(body, f.cond);
    if (cond.isConstant() || cond.form != Value::Form::Scalar) {
        unsupported(
            act,
            "the condition that decides a recursion is not a scalar that depends on the model "
            "input");
    }
    const std::string c = emitter_.operand(cond, TypeCode::Bool);
    return f.recArm == 0 ? c : emitter_.node("Not", {c});
}

/// The arguments of call number `steps` (0 = the first call), recomputed from the first call's.
std::vector<Value>
Evaluator::linearReplay(Activation &act, const LinearFrame &f, const Value &steps) {
    const std::vector<Value> finals = emitLoop(
        act,
        emitter_.operand(steps, TypeCode::Int64),
        pick(f.args, f.carried),
        [&](const Value &, const std::vector<Value> &state) {
            const std::vector<Value> next = linearNext(f, place(f.args, f.carried, state));
            return std::pair<std::optional<std::string>, std::vector<Value>>{
                std::nullopt,
                pick(next, f.carried)};
        });
    return place(f.args, f.carried, finals);
}

Value Evaluator::translateLinear(Activation &act, GCGraph *fn, std::vector<Value> args) {
    const size_t frameIndex = linearFrames_.size();
    LinearFrame &f          = linearFrames_.emplace_back();
    f.fn                    = fn;
    // The state is the call's inputs: the declared `with` arguments, the captures, the ordinary
    // arguments.
    f.ports.assign(fn->withPorts().begin(), fn->withPorts().end());
    f.ports.insert(f.ports.end(), fn->closureNodes().begin(), fn->closureNodes().end());
    f.ports.insert(f.ports.end(), fn->normPorts().begin(), fn->normPorts().end());
    f.args             = std::move(args);
    const size_t count = f.ports.size();

    // The one recursive call, and the branch it is an arm of.
    size_t calls = 0;
    for (auto it = fn->nodes().begin(); it != fn->nodes().end(); ++it) {
        if (*it == nullptr || fn->view().kindOf(it.ref()) != camel::graph::NodeKind::Func) {
            continue;
        }
        const auto *callee =
            programOf(fn).calleeOf(programOf(fn).enclosingTable(*fn), *fn, it.ref());
        if (callee == fn) {
            f.site = it.ref();
            ++calls;
        } else if (callReaches(programOf(fn), callee, fn)) {
            unsupported(
                act,
                "a recursion that goes through another function and is not in tail position "
                "cannot be exported");
        }
    }
    if (calls != 1) {
        // Refused at the recursive call it is about: the call the export started from is what the
        // reader sees first otherwise, and it is not what stopped the export.
        refuseLinear(
            f,
            std::format(
                "a recursion whose depth depends on the model input calls the function again "
                "in {} places outside tail position; it can be exported as loops only with one "
                "recursive call (a linear recursion)",
                calls),
            ExportError::Kind::CallRemains);
    }
    // The branch that decides it: the one if / else with the call on exactly one side. (A branch
    // whose two sides both use the call's result is part of what is done with that result.)
    size_t deciding = 0;
    for (auto it = fn->nodes().begin(); it != fn->nodes().end(); ++it) {
        if (*it == nullptr || !fn->view().isBranchValue(it.ref())) {
            continue;
        }
        const auto arms = fn->view().armResultsOf(it.ref());
        size_t reaching = 0, which = 0;
        for (size_t i = 0; i < arms.size(); ++i) {
            if (nodeReachesCall(fn, arms[i], fn)) {
                ++reaching;
                which = i;
            }
        }
        if (reaching == 0 || reaching == arms.size()) {
            continue;
        }
        const gc_node_ref_t pick = fn->view().branchOf(it.ref());
        if (arms.size() != 2 || !fn->withInputsOf(pick).empty()) {
            unsupported(act, "a recursion decided by a match cannot be exported; use if / else");
        }
        ++deciding;
        f.join   = it.ref();
        f.recArm = which;
        f.cond   = fn->normInputsOf(pick).front();
    }
    if (deciding != 1) {
        refuseLinear(
            f,
            deciding == 0
                ? "a recursive call that is not in tail position is made on every path; a "
                  "linear recursion can be exported only when one if / else decides whether "
                  "the function calls itself"
                : "several branches decide whether a function calls itself outside tail "
                  "position; a linear recursion can be exported only when one if / else "
                  "decides it",
            ExportError::Kind::CallRemains);
    }
    if (nodeReachesCall(fn, f.cond, fn)) {
        unsupported(
            act,
            "the condition that decides a recursion uses the result of the recursive call",
            ExportError::Kind::CallRemains);
    }

    // Which arguments does the recursive call change? (A discarded evaluation.)
    std::vector<bool> carriable(count, false);
    for (size_t k = 0; k < count; ++k) {
        carriable[k] = isCarriable(f.args[k]);
    }
    f.carried.assign(count, false);
    emitter_.pushScope("loop_probe");
    try {
        std::vector<Value> state = f.args;
        for (size_t k = 0; k < count; ++k) {
            if (carriable[k]) {
                state[k] = placeholderLike(f.args[k], emitter_.fresh("probe"));
            }
        }
        const std::vector<Value> next = linearNext(f, state);
        for (size_t k = 0; k < count; ++k) {
            f.carried[k] = !sameValue(next[k], state[k]);
            if (f.carried[k] && !carriable[k]) {
                unsupported(
                    act,
                    "a tuple, struct or array argument changes across a recursion whose depth "
                    "depends on the model input; only tensors and scalars can be carried by a "
                    "loop");
            }
        }
        emitter_.popScope();
    } catch (...) {
        emitter_.popScope();
        throw;
    }

    // Loop 1: the arguments of the last call and the number of recursive calls.
    std::vector<Value> init = pick(f.args, f.carried);
    const size_t m          = init.size();
    init.push_back(Value::constant(rtdata::toSlot<rtdata::Int64>(0), type::Type::Int64()));
    const std::vector<Value> last =
        emitLoop(act, std::nullopt, init, [&](const Value &, const std::vector<Value> &state) {
            const std::vector<Value> full =
                place(f.args, f.carried, std::span<const Value>(state.data(), m));
            const std::string again = linearCont(act, f, full);
            // The step is taken only when the function calls itself again: computed in the
            // then-side of an If, never speculatively (see mergeOutcomes).
            Graph sides[2];
            std::vector<std::string> stepped, kept;
            emitter_.pushScope("then_branch");
            try {
                const std::vector<Value> next = pick(linearNext(f, full), f.carried);
                for (size_t k = 0; k < m; ++k) {
                    const TensorFacts in = factsOf(state[k]);
                    if (!isCarriable(next[k])) {
                        unsupported(
                            act,
                            "the kind of a value changes from one call of a recursion to the next; "
                            "this exporter does not yet carry an array whose length changes "
                            "between "
                            "rounds as an ONNX sequence");
                    }
                    // The fact the rule asks for: the value the body hands the recursive call is
                    // the state it came from, carried as a tensor -- one dtype and one extent for
                    // every round. A body that grows the value changes its length, and a sequence,
                    // which this exporter does not build yet, is how a Loop carries one.
                    std::string why;
                    if (!shapeIsKept(state[k], next[k], why)) {
                        unsupported(
                            act,
                            std::format(
                                "a value carried by a loop changes from one call of the recursion "
                                "to the next: {}; this exporter does not yet carry an array whose "
                                "length changes between rounds as an ONNX sequence",
                                why));
                    }
                    stepped.push_back(emitter_.operand(next[k], *in.dtype));
                }
                const int64_t one[] = {1};
                stepped.push_back(emitter_.node(
                    "Add",
                    {emitter_.operand(state[m], TypeCode::Int64),
                     emitter_.node("Squeeze", {emitter_.int64s(one)})}));
                sides[0] = emitter_.popScope();
            } catch (...) {
                emitter_.popScope();
                throw;
            }
            emitter_.pushScope("else_branch");
            sides[1] = emitter_.popScope();
            for (size_t k = 0; k <= m; ++k) {
                kept.push_back(emitter_.operand(state[k], factsOf(state[k]).dtype));
            }
            for (size_t k = 0; k <= m; ++k) {
                const TensorFacts facts = factsOf(state[k]);
                sides[0].outputs.push_back(
                    valueInfoOf(emitter_.appendIdentity(sides[0], stepped[k], "path_out"), facts));
                sides[1].outputs.push_back(
                    valueInfoOf(emitter_.appendIdentity(sides[1], kept[k], "path_out"), facts));
            }
            const std::vector<std::string> names = emitter_.nodeN(
                "If",
                {again},
                {Attribute::makeGraph("then_branch", std::move(sides[0])),
                 Attribute::makeGraph("else_branch", std::move(sides[1]))},
                m + 1);
            std::vector<Value> out;
            for (size_t k = 0; k <= m; ++k) {
                out.push_back(placeholderLike(state[k], names[k]));
            }
            return std::pair<std::optional<std::string>, std::vector<Value>>{again, out};
        });
    f.finals = place(f.args, f.carried, std::span<const Value>(last.data(), m));
    f.count  = last[m];

    // The value of the last call.
    f.base = linearBody(f, f.finals, 1 - f.recArm, nullptr);
    std::vector<Value> leaves;
    flattenValue(f.base, leaves);
    const auto holeLike = [&](const std::vector<Value> &plain) {
        // The recursive call's result: `plain` for the leaves that are values, a hole for
        // each function.
        std::vector<Value> holes;
        for (size_t j = 0; j < leaves.size(); ++j) {
            if (leaves[j].isClosure()) {
                Value hole      = Value::closure(Value::ClosureKind::Hole, leaves[j].camelType);
                hole.closureRef = j;
                holes.push_back(std::move(hole));
            } else {
                holes.push_back(plain[j]);
            }
        }
        size_t next = 0;
        return rebuildValue(f.base, holes, next);
    };

    // Which leaves does the enclosing expression change? (A discarded evaluation.)
    std::vector<bool> changed(leaves.size(), false);
    bool anyClosure = false, anyChanged = false;
    emitter_.pushScope("loop_probe");
    try {
        std::vector<Value> state = f.args;
        for (size_t k = 0; k < count; ++k) {
            if (f.carried[k]) {
                state[k] = placeholderLike(f.args[k], emitter_.fresh("probe"));
            }
        }
        std::vector<Value> plain(leaves.size());
        for (size_t j = 0; j < leaves.size(); ++j) {
            if (leaves[j].isClosure()) {
                anyClosure = true;
                continue;
            }
            if (!isCarriable(leaves[j])) {
                unsupported(
                    act,
                    "the result of a linear recursion holds something other than tensors, "
                    "scalars and functions");
            }
            plain[j] = placeholderLike(leaves[j], emitter_.fresh("probe"));
        }
        const Value hole = holeLike(plain);
        std::vector<Value> result;
        flattenValue(linearBody(f, state, f.recArm, &hole), result);
        if (result.size() != leaves.size()) {
            unsupported(
                act,
                "the two paths of a linear recursion return values of different structure");
        }
        for (size_t j = 0; j < leaves.size(); ++j) {
            if (leaves[j].isClosure() != result[j].isClosure()) {
                unsupported(
                    act,
                    "the two paths of a linear recursion return values of different structure");
            }
            if (!leaves[j].isClosure()) {
                changed[j] = !sameValue(result[j], plain[j]);
                anyChanged = anyChanged || changed[j];
            }
        }
        emitter_.popScope();
    } catch (...) {
        emitter_.popScope();
        throw;
    }
    if (anyClosure && anyChanged) {
        unsupported(
            act,
            "a linear recursion returns a function together with a value that it changes on "
            "the way back; only a value passed through unchanged can accompany a function");
    }

    // Loop 2: the enclosing expression applied in reverse order, n times.
    if (anyChanged) {
        const std::vector<Value> ups = emitLoop(
            act,
            emitter_.operand(f.count, TypeCode::Int64),
            pick(leaves, changed),
            [&](const Value &iter, const std::vector<Value> &current) {
                // Iteration j handles call number n - 1 - j.
                const int64_t one[] = {1};
                const Value index   = Value::symbolicScalar(
                    emitter_.node(
                        "Sub",
                        {emitter_.node(
                             "Sub",
                             {emitter_.operand(f.count, TypeCode::Int64),
                              emitter_.node("Squeeze", {emitter_.int64s(one)})}),
                         iter.name}),
                    type::Type::Int64());
                const std::vector<Value> state = linearReplay(act, f, index);
                const Value hole               = holeLike(place(leaves, changed, current));
                std::vector<Value> result;
                flattenValue(linearBody(f, state, f.recArm, &hole), result);
                return std::pair<std::optional<std::string>, std::vector<Value>>{
                    std::nullopt,
                    pick(result, changed)};
            });
        leaves = place(leaves, changed, ups);
    }
    for (size_t j = 0; j < leaves.size(); ++j) {
        if (leaves[j].isClosure()) {
            Value fnValue      = Value::closure(Value::ClosureKind::Loop, leaves[j].camelType);
            fnValue.closureRef = loopClosures_.size();
            loopClosures_.push_back({frameIndex, j});
            leaves[j] = std::move(fnValue);
        }
    }
    size_t next = 0;
    return rebuildValue(f.base, leaves, next);
}

// ---------------------------------------------------------------- functions as values

std::optional<Value> Evaluator::probeSpecialClosure(Activation &act, gc_node_ref_t ref) {
    const auto special = [](const Value &v, const auto &self) -> bool {
        if (v.isClosure()) {
            return v.closureKind != Value::ClosureKind::Plain ||
                   std::ranges::any_of(v.fields, [&](const Value &c) { return self(c, self); });
        }
        return v.isAggregate() &&
               std::ranges::any_of(v.fields, [&](const Value &c) { return self(c, self); });
    };
    bool found = false;
    emitter_.pushScope("closure_probe");
    act.memo.emplace_back();
    ++closuresWanted_;
    try {
        found = special(eval(act, ref), special);
    } catch (const ExportError &) {
        found = false; // not evaluable: stays deferred, and fails only if it is ever needed
    }
    --closuresWanted_;
    act.memo.pop_back();
    emitter_.popScope();
    if (!found) {
        return std::nullopt;
    }
    ++closuresWanted_;
    try {
        Value v = eval(act, ref);
        --closuresWanted_;
        return v;
    } catch (...) {
        --closuresWanted_;
        throw;
    }
}

/// A closure element of an aggregate is left as a marker when nothing at the point that builds
/// the aggregate wants functions as values (see evalFill). An access that reads the element back
/// -- a call of it, or a closure that captures it -- wants the value, so it is evaluated here,
/// through the construction the projection reads, with closures wanted.
///
/// The marker exists so that a (value, pullback) pair whose pullback the exported path never
/// uses emits nothing; it must not outlive that assumption. An element that cannot be evaluated
/// stays a marker: it is only ever reached where the export would have failed anyway.
std::optional<Value> Evaluator::deferredElement(
    Activation &act, gc_node_ref_t aggregate, size_t index) {
    auto *g           = act.graph;
    gc_node_ref_t source = aggregate;
    for (size_t steps = 0; steps < 8; ++steps) {
        const auto *header = g->node(source);
        if (header == nullptr) {
            return std::nullopt;
        }
        // Which of the four operations the node performs, asked of the operator it names and of
        // its kind alike (camel/execute/shaped_operators.h): a graph may carry either form.
        const execute::OperShape shape = execute::shapeOfOperation(*g, source);
        if (shape == execute::OperShape::Construction) {
            // The values a construction writes and the place each one fills.
            const auto built = camel::runtime::fillPayloadOf(*g, source);
            if (!built) {
                return std::nullopt;
            }
            const std::vector<gc_slot_idx_t> &slots = built->slots;
            const std::vector<gc_node_ref_t> &refs  = built->values;
            for (size_t k = 0; k < slots.size() && k < refs.size(); ++k) {
                if (static_cast<size_t>(slots[k]) != index) {
                    continue;
                }
                ++closuresWanted_;
                try {
                    Value element = eval(act, refs[k]);
                    --closuresWanted_;
                    return element;
                } catch (const ExportError &) {
                    --closuresWanted_;
                    return std::nullopt;
                }
            }
            return std::nullopt;
        }
        if (g->view().kindOf(source) == camel::graph::NodeKind::Gate) {
            // The value is the gate's first ordinary input, then its first context input.
            source = camel::runtime::forwardedInputOf(*g, source);
            if (source == camel::runtime::kInvalidNodeRef) {
                return std::nullopt;
            }
            continue;
        }
        // An operation that takes its operand as its own type and a copy pass their input on
        // unchanged -- asked as one question, because that is the question: the aggregate a
        // projection reads is the one behind them, whichever of the three shapes stated the
        // retype.
        if (!execute::takesItsOperandAsItsType(shape) && shape != execute::OperShape::Clone) {
            return std::nullopt;
        }
        const auto norm = g->normInputsOf(source);
        if (!norm.empty()) {
            source = norm.front();
        } else {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

Value Evaluator::mergeValues(
    Activation &act, const std::string &cond, const Value &a, const Value &b) {
    std::vector<Value> la, lb;
    flattenValue(a, la);
    flattenValue(b, lb);
    if (la.size() != lb.size()) {
        unsupported(
            act,
            "the arms of a branch on a model-dependent condition yield different types");
    }
    std::vector<Value> merged;
    for (size_t j = 0; j < la.size(); ++j) {
        if (la[j].isClosure() || lb[j].isClosure()) {
            if (sameValue(la[j], lb[j])) {
                merged.push_back(la[j]);
                continue;
            }
            if (!la[j].isClosure() || !lb[j].isClosure()) {
                unsupported(act, "one arm of a branch yields a function and the other does not");
            }
            // (if c then f else g)(x) = if c then f(x) else g(x): decided when it is called.
            Value select  = Value::closure(Value::ClosureKind::Select, la[j].camelType);
            select.name   = cond;
            select.fields = {la[j], lb[j]};
            merged.push_back(std::move(select));
        } else {
            // A value leaf becomes an If output, as the branch that yields it does: the model keeps
            // the decision as a branch (a Where would hide it). Both arms of the Camel branch are
            // already evaluated here; the If's arms only select the value each one yielded.
            if (sameValue(la[j], lb[j])) {
                merged.push_back(la[j]);
                continue;
            }
            if (la[j].isAggregate() || lb[j].isAggregate() || !isCarriable(la[j]) ||
                !isCarriable(lb[j])) {
                unsupported(
                    act,
                    "a tuple, struct or array differs between the arms of a branch on a "
                    "model-dependent condition; only tensors and scalars can be selected");
            }
            const TensorFacts fa = factsOf(la[j]), fb = factsOf(lb[j]);
            if (!fa.dtype || fa.dtype != fb.dtype) {
                unsupported(
                    act,
                    "the arms of a branch on a model-dependent condition yield values of "
                    "different types");
            }
            Graph bodies[2];
            const Value *leaves[2] = {&la[j], &lb[j]};
            for (size_t i = 0; i < 2; ++i) {
                // The arm yields a value computed outside the If: appendIdentity, not node(),
                // which would return an Identity emitted in an enclosing scope and leave the
                // arm empty.
                emitter_.pushScope(i == 0 ? "then_branch" : "else_branch");
                bodies[i] = emitter_.popScope();
                const std::string out = emitter_.appendIdentity(
                    bodies[i], emitter_.operand(*leaves[i], *fa.dtype), "arm_out");
                bodies[i].outputs.push_back(valueInfoOf(out, factsOf(*leaves[i])));
            }
            const std::string out = emitter_.node(
                "If",
                {cond},
                {Attribute::makeGraph("then_branch", std::move(bodies[0])),
                 Attribute::makeGraph("else_branch", std::move(bodies[1]))});
            if (type::Type *scalar = scalarCamelTypeOf(la[j])) {
                merged.push_back(Value::symbolicScalar(out, scalar));
            } else {
                std::optional<tensor::StaticShape> shape;
                if (fa.shape && fb.shape && *fa.shape == *fb.shape) {
                    shape = fa.shape;
                }
                merged.push_back(Value::symbolic(out, fa.dtype, shape));
            }
        }
    }
    size_t next = 0;
    return rebuildValue(a, merged, next);
}

Value Evaluator::evalEagerBranch(
    Activation &act, const Value &cond, std::span<const gc_node_ref_t> arms) {
    ++closuresWanted_;
    // Both arms are computed and one is selected: neither may fault where Camel would not.
    emitter_.beginSpeculation();
    try {
        const Value a = eval(act, arms[0]);
        const Value b = eval(act, arms[1]);
        emitter_.endSpeculation();
        --closuresWanted_;
        return mergeValues(act, emitter_.operand(cond, TypeCode::Bool), a, b);
    } catch (...) {
        emitter_.endSpeculation();
        --closuresWanted_;
        throw;
    }
}

Value Evaluator::evalIndirectCall(Activation &act, gc_node_ref_t ref) {
    auto *g      = act.graph;
    const auto with = g->withInputsOf(ref);
    Value callee;
    if (!with.empty()) {
        ++closuresWanted_;
        try {
            callee = eval(act, with.front());
            --closuresWanted_;
        } catch (...) {
            --closuresWanted_;
            throw;
        }
    }
    if (with.empty() || !callee.isClosure()) {
        unsupported(
            act,
            "an indirect call remains after simplification; its callee must be known at export "
            "time",
            ExportError::Kind::CallRemains);
    }
    std::vector<Value> args = evalAll(act, with.subspan(1));
    const size_t withCount  = args.size();
    for (Value &v : evalAll(act, g->normInputsOf(ref))) {
        args.push_back(std::move(v));
    }
    return callClosure(act, callee, args, withCount);
}

Value Evaluator::callClosure(
    Activation &act, const Value &fn, const std::vector<Value> &args, size_t withCount) {
    switch (fn.closureKind) {
    case Value::ClosureKind::Hole:
        if (holeCall_ == nullptr) {
            unsupported(
                act,
                "the function returned by a recursive call is called while the recursion's "
                "own value is being computed; this form of recursion cannot be exported");
        }
        return (*holeCall_)(fn.closureRef, args);
    case Value::ClosureKind::Loop:
        return callLoopClosure(act, fn, args, withCount);
    case Value::ClosureKind::Select: {
        // (if c then f else g)(args) is if c then f(args) else g(args): the branch stays a
        // branch in the model, so the arm not taken is not evaluated. Calling both and
        // selecting the results would make a model that computes the arm it does not use (and
        // an arm's call may be a function that has no value here at all). A result of tuple or
        // struct shape becomes one If output per leaf: an If yields tensors, not aggregates.
        const std::string condName = fn.name;
        Graph bodies[2];
        Value results[2];
        std::vector<Value> arms[2];
        for (size_t i = 0; i < 2; ++i) {
            emitter_.pushScope(i == 0 ? "then_branch" : "else_branch");
            act.memo.emplace_back();
            try {
                results[i] = callClosure(act, fn.fields[i], args, withCount);
                if (results[i].isClosure() || holdsClosure(results[i]) ||
                    holdsDeferredClosure(results[i])) {
                    refuseFunctionBranch(act, results[i].camelType);
                }
                flattenValue(results[i], arms[i]);
                act.memo.pop_back();
                bodies[i] = emitter_.popScope();
            } catch (...) {
                act.memo.pop_back();
                emitter_.popScope();
                throw;
            }
            // The arm's leaves are values of the arm's own graph: emit an Identity for each into
            // the popped body (appendIdentity, not node(), which would reuse an Identity of the
            // enclosing scope and leave the arm empty).
            for (const Value &leaf : arms[i]) {
                const TensorFacts f = factsOf(leaf);
                const std::string out =
                    emitter_.appendIdentity(bodies[i], emitter_.operand(leaf), "arm_out");
                bodies[i].outputs.push_back(valueInfoOf(out, f));
            }
        }
        if (arms[0].size() != arms[1].size()) {
            unsupported(
                act,
                "the arms of a branch on a model-dependent condition yield different types");
        }
        // Arms that already agree need no selection (see evalSymbolicBranch).
        bool agree = true;
        for (size_t k = 0; k < arms[0].size() && agree; ++k) {
            const Value &x = arms[0][k], &y = arms[1][k];
            agree = (x.isConstant() && y.isConstant() && x.slot == y.slot && x.ty == y.ty) ||
                    (x.isSymbolic() && y.isSymbolic() && x.form == y.form && x.name == y.name &&
                     !x.name.empty());
        }
        if (agree) {
            return results[0];
        }
        std::vector<Value> selected;
        selected.reserve(arms[0].size());
        for (size_t k = 0; k < arms[0].size(); ++k) {
            const Value &x = arms[0][k], &y = arms[1][k];
            if (x.isSymbolic() && x.form == Value::Form::IntArray) {
                unsupported(
                    act, "a branch on a model-dependent condition cannot yield an int array");
            }
            const TensorFacts a = factsOf(x), b = factsOf(y);
            const bool sameForm = x.isConstant() || y.isConstant() || x.form == y.form;
            if (!a.dtype || a.dtype != b.dtype || !sameForm) {
                unsupported(
                    act, "the arms of a branch on a model-dependent condition yield different types");
            }
            std::optional<tensor::StaticShape> shape;
            if (a.shape && b.shape && a.shape->size() == b.shape->size()) {
                shape = a.shape;
                for (size_t d = 0; d < shape->size(); ++d) {
                    if ((*a.shape)[d] != (*b.shape)[d]) {
                        (*shape)[d] = std::nullopt;
                    }
                }
            }
            if (type::Type *scalar = scalarCamelTypeOf(x)) {
                selected.push_back(Value::symbolicScalar(std::string(), scalar));
            } else {
                selected.push_back(Value::symbolic(std::string(), a.dtype, shape));
            }
        }
        // One If for the call, one output per leaf of its result.
        const std::vector<std::string> names = emitter_.nodeN(
            "If",
            {condName},
            {Attribute::makeGraph("then_branch", std::move(bodies[0])),
             Attribute::makeGraph("else_branch", std::move(bodies[1]))},
            selected.size(),
            "branch_out");
        for (size_t k = 0; k < selected.size(); ++k) {
            selected[k].name = names[k];
        }
        size_t next = 0;
        return rebuildValue(results[0], selected, next);
    }
    case Value::ClosureKind::Plain:
        break;
    }
    auto *function = rtdata::fromSlot<::Function *>(fn.slot);
    auto *graph = function ? function->graph() : nullptr;
    if (graph == nullptr) {
        unsupported(act, "a call of a function without a body cannot be exported");
    }
    // The same refusal as evalCall's: a closure whose graph exits at a fault boundary is a call
    // the export cannot read, whichever way the callee reached it.
    refuseFaultBoundary(act, graph);
    const auto withPorts = graph->withPorts();
    const auto normPorts = graph->normPorts();
    const auto captured  = graph->closureNodes();
    if (withCount != withPorts.size() || args.size() - withCount != normPorts.size() ||
        captured.size() != fn.fields.size()) {
        unsupported(act, "a call does not pass one argument per parameter of its callee");
    }
    Activation inner{.graph = graph, .ports = {}, .memo = {{}}};
    for (size_t i = 0; i < withPorts.size(); ++i) {
        inner.ports.emplace(withPorts[i], args[i]);
    }
    for (size_t i = 0; i < normPorts.size(); ++i) {
        inner.ports.emplace(normPorts[i], args[withCount + i]);
    }
    for (size_t i = 0; i < captured.size(); ++i) {
        inner.ports.emplace(captured[i], fn.fields[i]);
    }
    ++closuresWanted_;
    try {
        Value v = eval(inner, runtime::resolveRuntimeTailValueRef(graph));
        --closuresWanted_;
        return v;
    } catch (...) {
        --closuresWanted_;
        throw;
    }
}

void Evaluator::refuseLinear(
    const LinearFrame &f, std::string_view what, ExportError::Kind kind) {
    // A condition on the function a recursion returns is reported at the recursive call, not
    // at the place where that function happens to be called (for a pullback: the
    // with_grad expression). Without a position there, the caller's node locates it.
    const std::string graph = f.fn->name().substr(0, f.fn->name().find('$'));
    const std::string text =
        isSourceName(graph) ? std::format("in '{}': {}", graph, what) : std::string(what);
    const uint64_t origin = f.fn->nodeOrigin(f.site);
    throw ExportError(text, locationOf(origin), origin, kind);
}

Value Evaluator::callLoopClosure(
    Activation &act, const Value &fn, const std::vector<Value> &args, size_t withCount) {
    const LoopClosureRef where = loopClosures_.at(fn.closureRef);
    const LinearFrame &f       = linearFrames_.at(where.frame);
    // The arguments (the cotangents, for a pullback) may be tuples or structs: they are not
    // carried by a Loop, every call of the chain receives them unchanged. Their leaves must be
    // values a Loop body can read: tensors, scalars and export-time constants.
    for (size_t k = 0; k < args.size(); ++k) {
        std::vector<Value> leaves;
        flattenValue(args[k], leaves);
        for (const Value &leaf : leaves) {
            if (leaf.isClosure() || (leaf.isSymbolic() && !isCarriable(leaf))) {
                refuseLinear(
                    f,
                    std::format(
                        "the function returned by a linear recursion is called with {} "
                        "(argument {}); its arguments can be tensors, scalars, constants and "
                        "tuples or structs of them",
                        leaf.isClosure() ? "a function"
                                         : "an array whose elements depend on the model input",
                        k));
            }
        }
    }
    std::vector<Value> baseLeaves;
    flattenValue(f.base, baseLeaves);
    // The recursive call's result as the function sees it: its values are those of the last
    // call (they are passed through unchanged), its functions are holes.
    std::vector<Value> holes = baseLeaves;
    for (size_t j = 0; j < holes.size(); ++j) {
        if (holes[j].isClosure()) {
            holes[j]            = Value::closure(Value::ClosureKind::Hole, baseLeaves[j].camelType);
            holes[j].closureRef = j;
        }
    }
    size_t at            = 0;
    const Value hole     = rebuildValue(f.base, holes, at);
    const auto closureAt = [&](std::span<const Value> state) {
        std::vector<Value> result;
        flattenValue(linearBody(f, state, f.recArm, &hole), result);
        return result.at(where.leaf);
    };
    const HoleCall *outer = holeCall_;
    const auto withHole   = [&](const HoleCall &handler, const auto &run) {
        holeCall_ = &handler;
        try {
            auto v    = run();
            holeCall_ = outer;
            return v;
        } catch (...) {
            holeCall_ = outer;
            throw;
        }
    };

    // A discarded evaluation: what the bottom call returns (its structure and types), how often
    // the function calls the one below it, and with what.
    size_t calls       = 0;
    bool sameArguments = true;
    std::vector<Value> shape; // leaves of the result, as placeholders
    Value shapeLike;
    emitter_.pushScope("loop_probe");
    try {
        std::vector<Value> state = f.args;
        for (size_t k = 0; k < state.size(); ++k) {
            if (f.carried[k]) {
                state[k] = placeholderLike(f.args[k], emitter_.fresh("probe"));
            }
        }
        std::vector<Value> probeArgs;
        for (const Value &a : args) {
            std::vector<Value> leaves;
            flattenValue(a, leaves);
            for (Value &leaf : leaves) {
                if (leaf.isSymbolic()) {
                    leaf = placeholderLike(leaf, emitter_.fresh("probe"));
                }
            }
            size_t next = 0;
            probeArgs.push_back(rebuildValue(a, leaves, next));
        }
        const HoleCall none = [&](size_t, const std::vector<Value> &) -> Value {
            refuseLinear(
                f,
                "the function of the call that ends a recursion calls a function of the recursion");
        };
        shapeLike = withHole(none, [&] {
            return callClosure(act, baseLeaves.at(where.leaf), probeArgs, withCount);
        });
        flattenValue(shapeLike, shape);
        for (Value &leaf : shape) {
            if (!isCarriable(leaf)) {
                refuseLinear(
                    f,
                    "the function returned by a linear recursion returns something other than "
                    "tensors and scalars");
            }
            leaf = placeholderLike(leaf, emitter_.fresh("probe"));
        }
        const HoleCall count = [&](size_t leaf, const std::vector<Value> &inner) -> Value {
            if (leaf != where.leaf) {
                refuseLinear(
                    f,
                    "a function of a linear recursion calls another function of the same "
                    "recursion");
            }
            ++calls;
            sameArguments = sameArguments && inner.size() == probeArgs.size();
            for (size_t k = 0; sameArguments && k < inner.size(); ++k) {
                sameArguments = sameValue(inner[k], probeArgs[k]);
            }
            size_t next = 0;
            return rebuildValue(shapeLike, shape, next);
        };
        std::vector<Value> result;
        flattenValue(
            withHole(
                count,
                [&] { return callClosure(act, closureAt(state), probeArgs, withCount); }),
            result);
        if (calls > 0 && result.size() != shape.size()) {
            refuseLinear(
                f,
                "the functions of a linear recursion return values of different structure");
        }
        emitter_.popScope();
    } catch (...) {
        emitter_.popScope();
        throw;
    }
    if (calls == 0) {
        // It never calls the function below it: the first call's function is the whole answer.
        const HoleCall none = [&](size_t, const std::vector<Value> &) -> Value {
            refuseLinear(
                f,
                "a function of a linear recursion calls the one below it on some paths only");
        };
        return withHole(none, [&] { return callClosure(act, closureAt(f.args), args, withCount); });
    }
    if (calls != 1 || !sameArguments) {
        refuseLinear(
            f,
            "the function returned by a linear recursion calls the function of the next call "
            "more than once or with changed arguments; only one call with the same arguments "
            "can be exported");
    }

    // Bottom: the function of the last call.
    const HoleCall none = [&](size_t, const std::vector<Value> &) -> Value {
        refuseLinear(
            f,
            "the function of the call that ends a recursion calls a function of the recursion");
    };
    const Value bottom = withHole(none, [&] {
        return callClosure(act, baseLeaves.at(where.leaf), args, withCount);
    });
    std::vector<Value> bottomLeaves;
    flattenValue(bottom, bottomLeaves);

    // Up: the functions of calls n-1 .. 0, each applied to the result of the one below.
    const std::vector<Value> ups = emitLoop(
        act,
        emitter_.operand(f.count, TypeCode::Int64),
        bottomLeaves,
        [&](const Value &iter, const std::vector<Value> &current) {
            const int64_t one[] = {1};
            const Value index   = Value::symbolicScalar(
                emitter_.node(
                    "Sub",
                    {emitter_.node(
                         "Sub",
                         {emitter_.operand(f.count, TypeCode::Int64),
                          emitter_.node("Squeeze", {emitter_.int64s(one)})}),
                     iter.name}),
                type::Type::Int64());
            const std::vector<Value> state = linearReplay(act, f, index);
            const HoleCall below           = [&](size_t, const std::vector<Value> &) -> Value {
                size_t next = 0;
                return rebuildValue(bottom, current, next);
            };
            std::vector<Value> result;
            flattenValue(
                withHole(
                    below,
                    [&] { return callClosure(act, closureAt(state), args, withCount); }),
                result);
            return std::pair<std::optional<std::string>, std::vector<Value>>{std::nullopt, result};
        });
    size_t next = 0;
    return rebuildValue(bottom, ups, next);
}

std::optional<Value> Evaluator::foldConstantOper(
    std::string_view uri, std::span<const Value> norm, std::span<const Value> with,
    type::Type *resultType) {
    auto found = ctx_.execMgr().find(std::string(uri));
    if (!found) {
        return std::nullopt;
    }
    std::vector<slot_t> withSlots, normSlots;
    std::vector<type::Type *> withTypes, normTypes;
    for (const Value &v : with) {
        withSlots.push_back(v.slot);
        withTypes.push_back(v.ty);
    }
    for (const Value &v : norm) {
        normSlots.push_back(v.slot);
        normTypes.push_back(v.ty);
    }
    FoldArgsView withView(std::move(withSlots), std::move(withTypes));
    FoldArgsView normView(std::move(normSlots), std::move(normTypes));
    withView.setResultType(resultType);
    normView.setResultType(resultType);
    slot_t result;
    try {
        result = (*found)(withView, normView, ctx_);
    } catch (...) {
        return std::nullopt; // leave the failure to be reported when the program runs
    }
    return keepFresh(result, resultType);
}

Value Evaluator::evalOper(Activation &act, gc_node_ref_t ref) {
    auto *g       = act.graph;
    const auto *body = g->nodeBodyAs<camel::runtime::GCOperBody>(ref);
    const std::string uri(body->uri());
    // A conversion, a copy, a construction and a member read are operations on the exporter's own
    // values, not on ONNX tensors: a tuple or a struct is a `Value::Aggregate` with no ONNX value
    // of its own (value.h), so reading a member out of one, or making one from a template, writes
    // no ONNX node at all -- what it does is choose or assemble the fields. They are asked of the
    // graph by the operation the node names, not by a node kind
    // (camel/execute/shaped_operators.h), because the front end builds them as operator calls
    // of the same four operations; the lowering table below is for operators that do become ONNX
    // nodes, and a call of one of these four has no row in it and must not be given one: a node
    // there would stand for a value ONNX does not have. The shape is the one the operator's record
    // states (`camel/graph/oper_shape.h`, `shapeOfOperator`), asked by the operator the node
    // names and not by the letters of its URI.
    switch (camel::runtime::shapeOfOperator(body->oper)) {
    case execute::OperShape::Conversion:
    case execute::OperShape::Entering:
        // Two shapes, one export -- and two labels, not a family: a cast is interpreted against the
        // safety table of its pair and an entering cannot fail, so the record states two shapes; to
        // ONNX the node's type is the target type and its one ordinary operand the value taken as
        // it, either way. A refinement keeps the generic operator path it has today (see the
        // lowering table above), so it is not a third label here.
        return evalCast(act, ref, eval(act, g->normInputsOf(ref).front()));
    case execute::OperShape::Clone:
        // Exported values are never mutated in place, so a copy can share its source.
        return eval(act, g->normInputsOf(ref).front());
    case execute::OperShape::Construction: {
        // `fill::<T, ...F>(template, ...fields)`: the template first, the values after it, in the
        // target type's layout order, so a value's place is its own position (prelude.cml, the
        // construction's declaration); that is the same reading std::cpp's lowerFill takes.
        const auto built = camel::runtime::fillPayloadOf(*g, ref);
        if (!built) {
            unsupported(act, "a construction with no template");
        }
        return evalFill(act, ref, eval(act, built->tmpl), built->slots, built->values);
    }
    case execute::OperShape::Access: {
        // `access::<T, U><at>(x)` by place, `access_key::<T, U><key>(x)` by name: the place or the
        // name is the call's `with` argument, a constant the program wrote, and the value it reads
        // is the call's one ordinary operand (`__access_value__`, builtin/operators/struct.cpp).
        // The two are one shape and two operators, so the shape does not say which; what does is
        // what the call hands over in that argument -- a place is an `int`, a name is a `string` --
        // and the export reads it there rather than off the letters of the URI, which is the one
        // thing a reader of an operator may not do (operator_table.h).
        const auto norm = g->normInputsOf(ref);
        const auto with = g->withInputsOf(ref);
        if (norm.size() != 1 || with.size() != 1) {
            unsupported(
                act,
                std::format(
                    "'{}' reads no value: a member read takes its place or its name as a with "
                    "argument and the value it reads",
                    uri));
        }
        const Value position = eval(act, with.front());
        MemberRead read;
        read.byName = position.ty != nullptr && position.ty->code() == TypeCode::String;
        if (read.byName) {
            if (!position.isConstant()) {
                unsupported(
                    act,
                    "a field is read by a name the program computes, and the export reads a name "
                    "at export time");
            }
            read.key = rtdata::fromSlot<::String *>(position.slot)->toString();
        } else {
            if (!position.isConstant() || position.ty == nullptr ||
                position.ty->code() != TypeCode::Int64) {
                unsupported(
                    act,
                    "a tuple element is read by a place the program computes, and the export reads "
                    "a place at export time");
            }
            const int64_t at = rtdata::fromSlot<int64_t>(position.slot);
            if (at < 0) {
                unsupported(act, std::format("a negative place {} reads no tuple element", at));
            }
            read.index = static_cast<size_t>(at);
        }
        return evalAccs(act, ref, norm.front(), read);
    }
    case execute::OperShape::Refining:
    case execute::OperShape::LastElement:
    case execute::OperShape::LengthOnly:
    case execute::OperShape::Emptiness:
    case execute::OperShape::None:
        break;
    }
    // The lowerings read the arguments in kernel order: an operator whose kernel takes its
    // with-arguments after the ordinary ones (`reshape<shape>(x)`) is lowered as `(x, shape)`.
    const camel::runtime::KernelArguments kernelArguments = camel::runtime::kernelArgumentsOf(*g, ref);
    std::vector<Value> norm = evalAll(act, kernelArguments.norm);
    std::vector<Value> with = evalAll(act, kernelArguments.with);
    return applyOper(act, uri, std::move(norm), g->node(ref)->dataType(), std::move(with));
}

/// The value of operator `uri` applied to `norm` (and `with`): folded when the arguments are
/// constants, lowered to ONNX otherwise.
Value Evaluator::applyOper(
    Activation &act, const std::string &uri, std::vector<Value> norm, type::Type *resultType,
    std::vector<Value> with) {
    const auto *def = tensor::ops::OpRegistry::instance().find(uri);

    // Simplification has evaluated every pure operator whose arguments are constants; what is
    // left is translated. Side effects have no ONNX counterpart.
    if (core::OperatorTable::instance().effectOf(uri) != core::sem::Effect::Pure) {
        unsupported(act, std::format("impure operator '{}' cannot be exported", uri));
    }
    if (allConstant(norm) && allConstant(with) && !std::ranges::any_of(norm, isDeferredClosure) &&
        !std::ranges::any_of(with, isDeferredClosure)) {
        if (auto folded = foldConstantOper(uri, norm, with, resultType)) {
            return *folded;
        }
    }
    // A terminal-read sequence is not a tensor either: the loop was exported to its final state
    // and the only questions the program asks of the sequence are its last element and its
    // emptiness, both already answers of that state. The carriers are the same two operators
    // `last` and `last_or` use (prelude.cml), so a call that was not inlined asks here.
    const auto isTerminalValue = [](const Value &v) { return v.isTerminal(); };
    if (std::ranges::any_of(norm, isTerminalValue) || std::ranges::any_of(with, isTerminalValue)) {
        if (norm.size() == 1 && with.empty() && norm.front().isTerminal()) {
            if (uri == std::string(camel::core::uri::StructLastArr)) {
                const Value &last  = norm.front().fields[0];
                const Value &empty = norm.front().fields[1];
                // `last` on an empty sequence faults; the final-state form has to keep that
                // answer rather than hand out the initial state. The guard below is a Gather
                // whose index is the empty flag: the model runs it only where `last` is chosen
                // (`last_or` asks `is_empty` first), and it fails the run only when there was no
                // round. When emptiness is already false, there is nothing to guard.
                const auto guardFor = [&](const Value &emptyFor) -> std::optional<std::string> {
                    if (emptyFor.isConstant() && emptyFor.ty != nullptr &&
                        !tensor::scalarToBool(emptyFor.ty->code(), emptyFor.slot)) {
                        return std::nullopt;
                    }
                    const std::string guardData = emitter_.node(
                        "Unsqueeze",
                        {int64ScalarOperand(emitter_, 0)},
                        {Attribute::makeInts("axes", {0})},
                        "last_guard_data");
                    const std::string guardIndex = emitter_.node(
                        "Cast",
                        {emitter_.operand(emptyFor, TypeCode::Bool)},
                        {Attribute::makeInt(
                            "to",
                            static_cast<int64_t>(elemTypeOf(TypeCode::Int64)))},
                        "last_guard_index");
                    const std::string guardAt = emitter_.node(
                        "Gather",
                        {guardData, guardIndex},
                        {Attribute::makeInt("axis", 0)},
                        "last_guard");
                    return emitter_.node("Equal", {guardAt, guardAt}, {}, "last_guard_nonempty");
                };
                // A last state can itself be a terminal (a loop inside a loop): unwrap it to the
                // value its own `last` names, and guard with its own emptiness.
                const auto guardLeaf =
                    [&](auto &&self, const Value &leaf, const Value &emptyFor) -> Value {
                    if (leaf.isTerminal()) {
                        return self(self, leaf.fields[0], leaf.fields[1]);
                    }
                    if (leaf.isAggregate()) {
                        std::vector<Value> fields;
                        fields.reserve(leaf.fields.size());
                        for (const Value &field : leaf.fields) {
                            fields.push_back(self(self, field, emptyFor));
                        }
                        return Value::aggregate(leaf.camelType, std::move(fields));
                    }
                    const TensorFacts facts = factsOf(leaf);
                    if (!facts.dtype || leaf.ty == nullptr) {
                        unsupported(
                            act,
                            std::format(
                                "the last element of a loop sequence has a field the model cannot "
                                "guard for an empty sequence (form {}, kind {}, type {})",
                                static_cast<int>(leaf.form),
                                static_cast<int>(leaf.kind),
                                leaf.ty != nullptr ? leaf.ty->toString() : std::string("none")));
                    }
                    const std::string input = emitter_.operand(leaf, facts.dtype);
                    const std::optional<std::string> guardFull = guardFor(emptyFor);
                    if (!guardFull.has_value()) {
                        return leaf;
                    }
                    const std::string name =
                        emitter_.node("Where", {*guardFull, input, input}, {}, "last_round");
                    return placeholderLike(leaf, name);
                };
                return guardLeaf(guardLeaf, last, empty);
            }
            if (uri == camel::core::uri::StructIsEmptyArr) {
                return norm.front().fields[1];
            }
            if (uri == std::string(camel::core::uri::StructLenArr)) {
                unsupported(
                    act,
                    "the length of a loop's delivered sequence is not carried by its final state; "
                    "the export carries the last round and its emptiness");
            }
        }
        unsupported(
            act,
            std::format(
                "operator '{}' receives a loop sequence read only for its last element or its "
                "emptiness, which the export resolved to a final state",
                uri));
    }
    // A value a Loop carries as a sequence (`sequenceCarried` in evalLoopNode) is not a tensor, and
    // the two operators that meet one are spelled here rather than as registry entries: they belong
    // to the carry, not to the operator, and an operator that receives no sequence keeps the path
    // it had -- this branch is reached only when an argument *is* a sequence.
    const auto isSequenceValue = [](const Value &v) { return v.isSequence(); };
    if (std::ranges::any_of(norm, isSequenceValue) || std::ranges::any_of(with, isSequenceValue)) {
        if (uri == camel::core::uri::StructAppendArr ||
            uri == camel::core::uri::StructAppendArrOwned) {
            // `append` into the array the loop grows is `SequenceInsert`: the array is the
            // sequence, and the element is what the round adds. A sequence of scalars is carried as
            // rank-1 elements, so a scalar element is unsqueezed first (see sequenceElementFacts).
            if (norm.size() != 1 || with.size() != 1 || !norm.front().isSequence()) {
                unsupported(
                    act,
                    "an append on a carried sequence must take the sequence and one element");
            }
            const Value &carried      = norm.front();
            const TensorFacts element = factsOf(with.front());
            const Value inserted      = sequenceElementValue(with.front(), emitter_);
            const std::string name    = emitter_.node(
                "SequenceInsert",
                {emitter_.operand(carried, factsOf(carried).dtype),
                 emitter_.operand(inserted, element.dtype)},
                {},
                "seq_insert");
            return Value::symbolicSequence(
                name,
                *element.dtype,
                sequenceElementFacts(element).shape);
        }
        // Anything else reading a carried sequence reads an *array*: the sequence's own inverse is
        // `ConcatFromSequence`, and the call then lowers as it always did. The conversion is here,
        // at the reader, and never on the sequence's own chain: an append's `norm` operand is the
        // round's state value, which is the prefix, exactly what the array is.
        std::vector<Value> coercedNorm, coercedWith;
        for (const Value &v : norm) {
            coercedNorm.push_back(v.isSequence() ? concatFromSequence(v, emitter_) : v);
        }
        for (const Value &v : with) {
            coercedWith.push_back(v.isSequence() ? concatFromSequence(v, emitter_) : v);
        }
        return applyOper(act, uri, std::move(coercedNorm), resultType, std::move(coercedWith));
    }
    const Lowering *lowering = LoweringRegistry::instance().find(uri, emitter_.opset());
    if (!lowering || !with.empty()) {
        // An append into an array inside a loop the export carries as a body is refused by name,
        // not by the generic message below: the exporter has no lowering that keeps the array the
        // append grows. The append's reverse reads only `dy`, but the forward body reads the array
        // every round -- so the column can only be an array, not its length, and lowering it means
        // carrying a sequence (SequenceInsert / SequenceAt) or a growing tensor (Concat). This is
        // work that is not written yet, not work ONNX cannot do: "No lowering at opset N" would
        // send the reader after a lowering that cannot exist.
        // The append is recognised by the id the table gives it: a URI is text, and the question
        // "which operator is this" is one the table answers.
        const std::optional<camel::core::OperId> append =
            camel::core::OperatorTable::instance().lookup(uri);
        if (append.has_value() &&
            (*append == camel::core::oper::Append || *append == camel::core::oper::AppendOwned)) {
            unsupported(
                act,
                "this exporter does not yet lower an append to an array (the array a collecting "
                "loop carries is lowered as an ONNX sequence; a growing array anywhere else is "
                "not)");
        }
        // A carried array's length is the number of rounds the loop has run: the export computed
        // that count already (the trip's extent when it is static, the Loop's iteration input
        // otherwise), so the length is that value. Emitting `Shape` + `Gather` would ask the
        // model for the shape of a value whose type the body does not state.
        if (uri == camel::core::uri::StructLenArr) {
            if (loopRounds_) {
                return Value::constant(rtdata::toSlot<int64_t>(*loopRounds_), type::Type::Int64());
            }
            if (loopCountValue_) {
                return *loopCountValue_;
            }
            unsupported(
                act,
                std::format(
                    "in '{}': the length of a value this loop carries is not nameable here: "
                    "the export is not inside a loop body it computed the rounds of",
                    act.graph->name()));
        }
        // A transform (`transforms:jvp`, `transforms:split`, `transforms:transpose`) is not a
        // tensor operator: it takes and answers a *function*, because the reverse mode is
        // run-time machinery. The library's `grad` and `with_grad` build a gradient as
        // `transpose(lin)(seed)` over the linear map `split(jvp(f))` answers, and that map is a
        // value, so the transposition reaches the graph as a run-time operator (the call-closure
        // branch of the transpose walk). A lowering maps an operator's tensor operands to ONNX
        // nodes, so no entry in the table can express one of these, and "has no ONNX lowering at
        // opset N" would send the reader after a lowering that cannot exist: what a static
        // rewriting leaves behind is a tensor graph, and that is what an export can lower.
        if (uri.rfind("transforms:", 0) == 0) {
            unsupported(
                act,
                std::format(
                    "'{}' is a run-time transform of the language, not an operator the export "
                    "could lower: it takes and answers a function value, so what exports is the "
                    "tensor graph a static rewriting leaves behind (or a gradient that the "
                    "tensor-level lowerings serve), never this node",
                    uri));
        }
        unsupported(
            act,
            std::format(
                "operator '{}' has no ONNX lowering at opset {}{}",
                uri,
                emitter_.opset(),
                allConstant(norm) && allConstant(with)
                    ? " and was not folded"
                    : " but receives a value that depends on the model input"));
    }

    TensorFacts facts;
    std::vector<type::Type *> types;
    std::vector<std::optional<tensor::ops::ConstArg>> constants;
    std::vector<std::optional<tensor::ops::PartialInts>> partials;
    for (const Value &v : norm) {
        types.push_back(inferenceTypeOf(v));
        constants.push_back(constArgOf(v));
        // A list the graph computes keeps the entries it knows (`Value::elements` is
        // `[dim<0>(t), -1]`'s first entry and a `-1`), and an operator's inference reads them the
        // way it reads a constant list's: a target written in place, and a reshape past a `-1`.
        // Handing inference only the length left every such list all-unknown, so a reshape whose
        // input it knew exactly still answered "extents unknown".
        partials.push_back(
            v.isSymbolic() && v.form == Value::Form::IntArray
                ? std::optional<tensor::ops::PartialInts>(v.elements)
                : std::nullopt);
    }
    tensor::ops::InferContext inferContext(types, constants, partials);
    // A creation operator's element type was settled by the call (`zeros::<f32>(shape)`): it is
    // the element type of the type its node carries.
    if (def != nullptr && def->elementFromCall && resultType != nullptr) {
        if (const auto *array = camel::core::type::asArrayType(
                camel::core::type::valueTypeOf(resultType));
            array != nullptr && array->elemType() != nullptr) {
            inferContext.withCallElement(array->elemTypeCode());
        }
    }
    if (def && def->infer) {
        try {
            if (auto inferred = def->infer(inferContext)) {
                // An operator's answer is a tensor, and its rank 0 is the element type itself
                // (the rule): `sum` and a vector-by-vector `matmul` answer the
                // element, not an array, and the facts of that answer are the rank-0 tensor a
                // scalar argument carries. Asking only for a numeric array here lost them —
                // the value became one with no dtype and no shape, and every lowering that
                // reads a rank of it (the gradient lowerings) refused.
                if (tensor::isTensorType(*inferred) ||
                    tensor::isSupportedTensorScalar((*inferred)->code())) {
                    facts = tensor::tensorFactsOf(*inferred);
                }
            }
        } catch (const tensor::ShapeError &e) {
            unsupported(act, std::format("'{}': {}", uri, e.what()));
        }
    }
    // A type name applied to an array is the core's conversion, not a tensor definition: extents
    // of the input, element type of the name. The node's own type is the generic one for a name
    // applied to an array -- the element type it writes, every extent unknown -- so reading it
    // lost extents the value has (a conversion moves no element). Which operators these are is
    // what the operator states when it is registered (`declareConversion`): one that reads an
    // array and writes the named element type. The letters of the URI are not that statement -- a
    // conversion a library registers need not spell `ato`, and one that spells it need not convert
    // an array -- so it is asked of the declaration, which is the one place it is written.
    const std::optional<core::ConversionTypes> conversion =
        def == nullptr ? core::OperatorTable::instance().conversionTypesOf(uri) : std::nullopt;
    if (conversion.has_value() && conversion->source == TypeCode::Array && resultType != nullptr) {
        if (type::Type *answer = camel::core::type::valueTypeOf(resultType);
            tensor::isTensorType(answer)) {
            const TensorFacts named = tensor::tensorFactsOf(answer);
            const TensorFacts given = norm.empty() ? TensorFacts{} : factsOf(norm.front());
            facts = given.shape ? TensorFacts{named.dtype, given.shape} : named;
        }
    }
    // The operator's index semantics declaration for this call: lowerings read the rules of
    // the operator from it (the legal range of a slice bound, the check that faults) instead
    // of restating them.
    std::optional<core::sem::IndexedInstance> instance;
    if (def && def->index) {
        instance = tensor::ops::instantiate(*def, inferContext);
    }
    if (options_.trace) {
        std::string args;
        for (const Value &v : norm) {
            args += (args.empty() ? "" : ", ") + describe(v);
        }
        std::cerr << std::format("[onnx] {} {}({})\n", act.graph->name(), uri, args);
    }
    try {
        Value result = lowering->lower(
            LowerContext(emitter_, uri, norm, std::move(facts), resultType, std::move(instance)));
        if (options_.trace) {
            std::cerr << std::format("[onnx]   -> {}\n", describe(result));
        }
        return result;
    } catch (const ExportError &e) {
        // Lowerings do not know where they are called from; name the function.
        unsupported(act, e.what());
    }
}

Value Evaluator::evalBranch(Activation &act, gc_node_ref_t join) {
    auto *g                  = act.graph;
    const gc_node_ref_t pick = join;
    const auto arms          = g->view().armResultsOf(join);
    if (act.linear != nullptr && g == act.linear->frame->fn && join == act.linear->frame->join) {
        return eval(act, arms[act.linear->arm]);
    }
    const auto caseRefs = g->withInputsOf(pick);
    const Value cond    = eval(act, g->normInputsOf(pick).front());
    if (!cond.isConstant()) {
        if (!caseRefs.empty() || arms.size() != 2 || cond.form != Value::Form::Scalar) {
            unsupported(
                act,
                "a match on a value that depends on the model input cannot be exported");
        }
        type::Type *joinType = g->node(join)->dataType();
        if (joinType && joinType->code() == TypeCode::Function) {
            refuseFunctionBranch(act, joinType);
        }
        if (joinType &&
            (joinType->code() == TypeCode::Tuple || joinType->code() == TypeCode::Struct)) {
            return evalSymbolicAggregateBranch(act, emitter_.operand(cond, TypeCode::Bool), arms);
        }
        return evalSymbolicBranch(act, cond, arms);
    }

    // Same selection rule as the VMs: if-then-else on a bool, or the first matching case.
    size_t arm = 0;
    if (caseRefs.empty()) {
        arm = tensor::scalarToBool(cond.ty->code(), cond.slot) ? 0 : 1;
    } else {
        arm = caseRefs.size();
        for (size_t i = 0; i < caseRefs.size() && arm == caseRefs.size(); ++i) {
            const Value c = eval(act, caseRefs[i]);
            if (!c.isConstant()) {
                unsupported(act, "a match case that depends on the model input cannot be exported");
            }
            const bool equal = type::isGCTraced(cond.ty->code())
                                   ? rtdata::fromSlot<rtdata::Object *>(cond.slot)->equals(
                                         rtdata::fromSlot<rtdata::Object *>(c.slot),
                                         cond.ty,
                                         false)
                                   : cond.slot == c.slot;
            if (equal) {
                arm = i;
            }
        }
    }
    if (arm >= arms.size()) {
        unsupported(act, "branch selects a missing arm");
    }
    return eval(act, arms[arm]);
}

void Evaluator::refuseFunctionBranch(Activation &act, type::Type *functionType) {
    // An If yields tensors. A function is no value of the model, and which function is called
    // would only be known when the model runs. (The exception, handled before this is
    // reached: the function a recursion with one recursive call returns, see translateLinear.)
    unsupported(
        act,
        std::format(
            "a branch on a condition that depends on the model input chooses between "
            "functions{}: a model has no function values, so which function is called cannot "
            "be decided when the model runs. Call the functions inside the arms and let the "
            "branch choose between their results",
            functionType ? std::format(" (its value is a '{}')", functionType->toString())
                         : std::string()));
}

/// if-then-else on a condition that depends on the input: ONNX If with one subgraph per arm.
/// Both arms must yield values of the same form and dtype.
Value Evaluator::evalSymbolicBranch(
    Activation &act, const Value &cond, std::span<const gc_node_ref_t> arms) {
    const std::string condName = emitter_.operand(cond, TypeCode::Bool);
    Graph bodies[2];
    Value results[2];
    for (size_t i = 0; i < 2; ++i) {
        emitter_.pushScope(i == 0 ? "then_branch" : "else_branch");
        act.memo.emplace_back();
        try {
            results[i] = eval(act, arms[i]);
            if (results[i].isClosure() || (results[i].isConstant() && results[i].ty &&
                                           results[i].ty->code() == TypeCode::Function)) {
                refuseFunctionBranch(
                    act,
                    results[i].isClosure() ? results[i].camelType : results[i].ty);
            }
            const TensorFacts f = factsOf(results[i]);
            const std::string out = emitter_.armOutput(emitter_.operand(results[i]), "arm_out");
            act.memo.pop_back();
            bodies[i] = emitter_.popScope();
            bodies[i].outputs.push_back(valueInfoOf(out, f));
        } catch (...) {
            act.memo.pop_back();
            emitter_.popScope();
            throw;
        }
    }
    // Arms that already agree need no selection: the same constant (duplicated constant nodes
    // fold to the same slot, e.g. a loop counter carried across a decision tree) or the same
    // symbolic value. Emitting an If here would needlessly make the result input-dependent.
    if (results[0].isConstant() && results[1].isConstant() && results[0].slot == results[1].slot &&
        results[0].ty == results[1].ty) {
        return results[0];
    }
    if (results[0].isSymbolic() && results[1].isSymbolic() && results[0].form == results[1].form &&
        results[0].name == results[1].name && !results[0].name.empty()) {
        return results[0];
    }
    const TensorFacts a = factsOf(results[0]), b = factsOf(results[1]);
    const bool sameForm =
        results[0].isConstant() || results[1].isConstant() || results[0].form == results[1].form;
    if (!a.dtype || a.dtype != b.dtype || !sameForm) {
        unsupported(
            act,
            "the arms of a branch on a model-dependent condition yield different types");
    }
    // Extents that agree survive; others become dynamic.
    std::optional<tensor::StaticShape> shape;
    if (a.shape && b.shape && a.shape->size() == b.shape->size()) {
        shape = a.shape;
        for (size_t d = 0; d < shape->size(); ++d) {
            if ((*a.shape)[d] != (*b.shape)[d]) {
                (*shape)[d] = std::nullopt;
            }
        }
    }
    const std::string out = emitter_.node(
        "If",
        {condName},
        {Attribute::makeGraph("then_branch", std::move(bodies[0])),
         Attribute::makeGraph("else_branch", std::move(bodies[1]))});
    // The If stands for a Camel scalar when the arms do (symbolic scalars or scalar constants).
    for (const Value &r : results) {
        if (r.isSymbolic() && r.form == Value::Form::IntArray) {
            unsupported(act, "a branch on a model-dependent condition cannot yield an int array");
        }
    }
    if (type::Type *scalar = scalarCamelTypeOf(results[0])) {
        return Value::symbolicScalar(out, scalar);
    }
    return Value::symbolic(out, a.dtype, shape);
}

void Evaluator::collectArmLeaves(
    Activation &act, const Value &a, const Value &b, std::vector<ArmLeaf> &leaves) {
    const auto isAggregateForm = [](const Value &v) {
        return v.isAggregate() ||
               (v.isConstant() && v.ty &&
                (v.ty->code() == TypeCode::Tuple || v.ty->code() == TypeCode::Struct));
    };
    const auto asAggregate = [](const Value &v) {
        if (v.isAggregate()) {
            return v;
        }
        return Value::aggregate(v.ty, elementsOf(v.slot, v.ty));
    };
    if (isAggregateForm(a) != isAggregateForm(b)) {
        unsupported(
            act,
            "the arms of a branch on a model-dependent condition yield different types");
    }
    if (isAggregateForm(a)) {
        const Value va = asAggregate(a), vb = asAggregate(b);
        if (!sameStructRepresentation(va.camelType, vb.camelType) ||
            va.fields.size() != vb.fields.size()) {
            unsupported(
                act,
                "the arms of a branch on a model-dependent condition yield different types");
        }
        for (size_t i = 0; i < va.fields.size(); ++i) {
            collectArmLeaves(act, va.fields[i], vb.fields[i], leaves);
        }
        return;
    }
    leaves.push_back({{a, b}});
}

Value Evaluator::rebuildArmAggregate(
    type::Type *camelType, std::span<const Value> combined, size_t &next) {
    const bool isTuple = camelType->code() == TypeCode::Tuple;
    const size_t count = isTuple ? static_cast<type::TupleType *>(camelType)->size()
                                 : static_cast<type::StructType *>(camelType)->size();
    const auto typeAt  = [&](size_t i) {
        return isTuple ? static_cast<type::TupleType *>(camelType)->typeAt(i)
                       : static_cast<type::StructType *>(camelType)->typeAt(i);
    };
    std::vector<Value> fields;
    fields.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        type::Type *fieldType = typeAt(i);
        if (fieldType->code() == TypeCode::Tuple || fieldType->code() == TypeCode::Struct) {
            fields.push_back(rebuildArmAggregate(fieldType, combined, next));
        } else {
            fields.push_back(combined[next++]);
        }
    }
    return Value::aggregate(camelType, std::move(fields));
}

/// if-then-else on a condition that depends on the input, with tuple/struct-typed arms: one
/// multi-output If whose subgraphs yield every leaf value (a deferred closure element produces
/// no output; two identical constants need no selection).
Value Evaluator::evalSymbolicAggregateBranch(
    Activation &act, const std::string &condName, std::span<const gc_node_ref_t> arms) {
    Graph bodies[2];
    Value results[2];
    for (size_t i = 0; i < 2; ++i) {
        emitter_.pushScope(i == 0 ? "then_branch" : "else_branch");
        act.memo.emplace_back();
        try {
            results[i] = eval(act, arms[i]);
            act.memo.pop_back();
            bodies[i] = emitter_.popScope();
        } catch (...) {
            act.memo.pop_back();
            emitter_.popScope();
            throw;
        }
    }
    if (holdsClosure(results[0]) || holdsClosure(results[1]) || holdsDeferredClosure(results[0]) ||
        holdsDeferredClosure(results[1])) {
        // An arm yields a function that exists only at export time (what a linear recursion
        // returns, or the pullback of a branch arm), or one that evalFill deferred because
        // nothing had called it yet. Its captured values must stay visible where it is called,
        // so the arms cannot live in If subgraphs: both are evaluated here and the condition
        // selects.
        Value cond = Value::symbolicScalar(condName, type::Type::Bool());
        return evalEagerBranch(act, cond, arms);
    }
    std::vector<ArmLeaf> leaves;
    collectArmLeaves(act, results[0], results[1], leaves);

    std::vector<Value> combined(leaves.size());
    std::vector<size_t> selected;
    for (size_t j = 0; j < leaves.size(); ++j) {
        const Value &a = leaves[j].arms[0];
        const Value &b = leaves[j].arms[1];
        if (isDeferredClosure(a) || isDeferredClosure(b)) {
            combined[j] = isDeferredClosure(a) ? a : b;
            continue;
        }
        if (a.isConstant() && b.isConstant() && a.slot == b.slot && a.ty == b.ty) {
            combined[j] = a;
            continue;
        }
        // Arms that already agree need no selection (see evalSymbolicBranch).
        if (a.isSymbolic() && b.isSymbolic() && a.form == b.form && a.name == b.name &&
            !a.name.empty()) {
            combined[j] = a;
            continue;
        }
        const TensorFacts fa = factsOf(a), fb = factsOf(b);
        const bool sameForm = a.isConstant() || b.isConstant() || a.form == b.form;
        if (!fa.dtype || fa.dtype != fb.dtype || !sameForm) {
            unsupported(
                act,
                "the arms of a branch on a model-dependent condition yield different types");
        }
        if ((a.isSymbolic() && a.form == Value::Form::IntArray) ||
            (b.isSymbolic() && b.form == Value::Form::IntArray)) {
            unsupported(act, "a branch on a model-dependent condition cannot yield an int array");
        }
        selected.push_back(j);
    }
    for (size_t i = 0; i < 2; ++i) {
        for (size_t j : selected) {
            const Value &leaf = leaves[j].arms[i];
            const std::string out =
                emitter_.appendIdentity(bodies[i], emitter_.operand(leaf), "arm_out");
            bodies[i].outputs.push_back(valueInfoOf(out, factsOf(leaf)));
        }
    }
    const std::vector<std::string> outputs = emitter_.nodeN(
        "If",
        {condName},
        {Attribute::makeGraph("then_branch", std::move(bodies[0])),
         Attribute::makeGraph("else_branch", std::move(bodies[1]))},
        selected.size());
    for (size_t k = 0; k < selected.size(); ++k) {
        const size_t j       = selected[k];
        const Value &a       = leaves[j].arms[0];
        const Value &b       = leaves[j].arms[1];
        const TensorFacts fa = factsOf(a), fb = factsOf(b);
        // Extents that agree survive; others become dynamic.
        std::optional<tensor::StaticShape> shape;
        if (fa.shape && fb.shape && fa.shape->size() == fb.shape->size()) {
            shape = fa.shape;
            for (size_t d = 0; d < shape->size(); ++d) {
                if ((*fa.shape)[d] != (*fb.shape)[d]) {
                    (*shape)[d] = std::nullopt;
                }
            }
        }
        if (type::Type *scalar = scalarCamelTypeOf(a)) {
            combined[j] = Value::symbolicScalar(outputs[k], scalar);
        } else {
            combined[j] = Value::symbolic(outputs[k], fa.dtype, shape);
        }
    }
    size_t next           = 0;
    type::Type *camelType = results[0].isAggregate() ? results[0].camelType : results[0].ty;
    return rebuildArmAggregate(camelType, combined, next);
}

Value Evaluator::evalFill(
    Activation &act, gc_node_ref_t ref, const Value &source, std::span<const gc_slot_idx_t> slots,
    std::span<const gc_node_ref_t> refs) {
    GCGraph *g             = act.graph;
    type::Type *targetType = g->node(ref)->dataType();
    const auto elemTypeAt  = [&](size_t k) -> type::Type  *{
        if (targetType->code() == TypeCode::Tuple) {
            return static_cast<type::TupleType *>(targetType)->typeAt(slots[k]);
        }
        if (targetType->code() == TypeCode::Struct) {
            return static_cast<type::StructType *>(targetType)->typeAt(slots[k]);
        }
        return nullptr;
    };
    const bool isAggregate =
        targetType->code() == TypeCode::Tuple || targetType->code() == TypeCode::Struct;
    std::vector<Value> values(refs.size());
    bool allConst = true;
    for (size_t k = 0; k < refs.size(); ++k) {
        // A closure element of a tuple or struct that simplification did not fold captures a
        // value that depends on the model input (e.g. a branch arm's (value, pullback) tuple
        // whose pullback is never called on the exported path). It has no ONNX representation
        // and emits nothing, so it is deferred instead of failing the whole aggregate: the
        // element is evaluated only if an access reads it back. The marker carries the function
        // type; anything that tries to use it as a value fails on the type.
        type::Type *elemType = isAggregate ? elemTypeAt(k) : nullptr;
        if (elemType && elemType->code() == TypeCode::Function && source.isConstant()) {
            // A function kept as a value where a linear recursion needs it: always inside
            // one, and elsewhere only when it is (or holds) the function such a recursion
            // returned. Otherwise it stays deferred, as before.
            if (closuresWanted_ > 0) {
                values[k] = eval(act, refs[k]);
                allConst  = allConst && values[k].isConstant();
                continue;
            }
            if (auto special = probeSpecialClosure(act, refs[k])) {
                values[k] = std::move(*special);
                allConst  = false;
                continue;
            }
            values[k]   = Value::constant(NullSlot, elemType);
            continue;
        }
        values[k] = eval(act, refs[k]);
        allConst  = allConst && values[k].isConstant();
    }
    // (Also when every element is a constant: simplification folds an array literal only where
    // replacing it is execution-safe, and one inside a branch arm, e.g. `[k, k + 1]` in the
    // first, specialised call of a recursion, reaches the export unfolded.)
    if (source.isConstant() && isIntArrayType(targetType)) {
        return symbolicIntArray(act, ref, source, slots, values);
    }
    if (source.isConstant() && isFloatArrayType(targetType)) {
        return symbolicFloatArray(act, ref, source, slots, values);
    }
    if (source.isConstant() && isAggregate) {
        // A tuple or struct of input-dependent values (e.g. gradients) exists only at export
        // time; its elements are read back by accesses or become graph outputs. One whose
        // elements are all constants and that simplification left in a branch arm (the zero
        // gradient of the path on which a loop takes no step) is kept the same way.
        std::vector<Value> fields = elementsOf(source.slot, targetType);
        for (size_t k = 0; k < slots.size(); ++k) {
            fields[static_cast<size_t>(slots[k])] = values[k];
        }
        return Value::aggregate(targetType, std::move(fields));
    }
    if (source.isConstant() && targetType->code() == TypeCode::Function &&
        (closuresWanted_ > 0 ||
         std::ranges::any_of(values, [](const Value &v) { return v.isClosure(); }))) {
        // A closure: the function and its captured values, kept until it is called.
        auto *fn = rtdata::fromSlot<::Function *>(source.slot);
        if (fn == nullptr || fn->graph() == nullptr) {
            unsupported(act, "a closure without a function body cannot be exported");
        }
        const auto closureNodes = fn->graph()->closureNodes();
        Value closure           = Value::closure(Value::ClosureKind::Plain, targetType);
        closure.slot            = source.slot;
        closure.fields.resize(closureNodes.size());
        if (const auto *captured = fn->tuple()) {
            for (size_t i = 0; i < closureNodes.size() && i < captured->size(); ++i) {
                closure.fields[i] = Value::constant(
                    captured->get<slot_t>(i),
                    fn->graph()->node(closureNodes[i])->dataType());
            }
        }
        for (size_t k = 0; k < slots.size(); ++k) {
            const size_t slot = static_cast<size_t>(slots[k]);
            if (slot >= closure.fields.size()) {
                unsupported(act, "a closure captures more values than its function declares");
            }
            closure.fields[slot] = values[k];
        }
        return closure;
    }
    if (targetType->code() == TypeCode::Function && closuresWanted_ == 0) {
        // A closure the aggregate *captures* while nothing on the export path calls it -- the same
        // shape the element deferral above handles (a branch arm's (value, pullback) tuple whose
        // pullback is never called on the exported path). It has no ONNX representation and emits
        // nothing, so it is deferred instead of failing the aggregate that carries it: a value is
        // materialised only if something reads it back. `closuresWanted_` is raised exactly where a
        // value is about to be called or probed (`linearBody`, `probeSpecialClosure`,
        // `evalEagerBranch`, `evalIndirectCall`, `applyClosure`), so 0 here means this path does
        // not call it, and there is no value to materialise.
        return Value::constant(NullSlot, targetType);
    }
    if (!source.isConstant() || !allConst) {
        unsupported(
            act,
            "a value that depends on the model input is stored in an array or a closure; pass "
            "it as a function argument instead");
    }
    unsupported(act, "a tuple, struct or array of constants was not folded");
}

Value Evaluator::evalBind(Activation &act, gc_node_ref_t ref) {
    GCGraph *g             = act.graph;
    type::Type *targetType = g->node(ref)->dataType();
    const auto captures    = g->withInputsOf(ref);
    std::vector<Value> values(captures.size());
    for (size_t k = 0; k < captures.size(); ++k) {
        values[k] = eval(act, captures[k]);
    }
    if (closuresWanted_ > 0 ||
        std::ranges::any_of(values, [](const Value &v) { return v.isClosure(); })) {
        // A closure: the function and its captured values, kept until it is called.
        const camel::runtime::Program &program = programOf(g);
        GCGraph *target = program.calleeOf(program.enclosingTable(*g), *g, ref);
        if (target == nullptr) {
            unsupported(act, "a closure without a function body cannot be exported");
        }
        auto *fn = ::Function::create(
            target,
            target->closureTupleType(),
            core::mm::permSpace(),
            camel::runtime::holderTableOf(program, target));
        Value closure = Value::closure(Value::ClosureKind::Plain, targetType);
        closure.slot  = rtdata::toSlot<::Function *>(fn);
        closure.fields.resize(target->closureNodes().size());
        for (size_t k = 0; k < values.size(); ++k) {
            if (k >= closure.fields.size()) {
                unsupported(act, "a closure captures more values than its function declares");
            }
            closure.fields[k] = values[k];
        }
        return closure;
    }
    // A closure nothing on the export path calls has no ONNX representation and emits nothing: it
    // is deferred, and a value is materialised only if something reads it back. `closuresWanted_`
    // is raised exactly where a value is about to be called or probed, so 0 here means this path
    // does not call it.
    return Value::constant(NullSlot, targetType);
}

/// An int[] literal with elements that depend on the input (e.g. [shape(x)[0], 128]) becomes a
/// 1-D int64 tensor: constant and symbolic elements concatenated.
// A float array literal with elements that depend on the model input (`[loss]`, as in
// `reshape([loss], [1])`). An array of numbers is a tensor to every tensor operator, with the
// dtype a constant array of that element type gets, so it is emitted as that 1-D tensor: each
// element unsqueezed and the elements concatenated.
Value Evaluator::symbolicFloatArray(
    Activation &act, gc_node_ref_t ref, const Value &source,
    std::span<const gc_slot_idx_t> fillSlots, std::span<const Value> values) {
    auto *templ = rtdata::fromSlot<::Array *>(source.slot);
    templ->requireHostElements("onnx:export");
    type::Type *elemType =
        static_cast<type::ArrayType *>(act.graph->node(ref)->dataType())->elemType();
    const TypeCode dtype = elemType->code();
    std::vector<std::optional<Value>> elems(templ->size());
    for (size_t k = 0; k < fillSlots.size(); ++k) {
        elems[static_cast<size_t>(fillSlots[k])] = values[k];
    }
    if (elems.empty()) {
        unsupported(act, "an empty array cannot be exported");
    }
    const int64_t axis[] = {0};
    std::vector<std::string> parts;
    for (size_t i = 0; i < elems.size(); ++i) {
        const Value elem = elems[i] ? *elems[i] : Value::constant(templ->get<slot_t>(i), elemType);
        if (elem.isSymbolic() && elem.form != Value::Form::Scalar) {
            unsupported(
                act,
                "a float array element that depends on the model input must be a float");
        }
        parts.push_back(
            emitter_.node("Unsqueeze", {emitter_.operand(elem, dtype), emitter_.int64s(axis)}));
    }
    return Value::symbolic(
        emitter_.node("Concat", std::move(parts), {Attribute::makeInt("axis", 0)}),
        dtype,
        tensor::StaticShape{static_cast<int64_t>(elems.size())});
}

Value Evaluator::symbolicIntArray(
    Activation &act, gc_node_ref_t ref, const Value &source,
    std::span<const gc_slot_idx_t> fillSlots, std::span<const Value> values) {
    auto *templ = rtdata::fromSlot<::Array *>(source.slot);
    templ->requireHostElements("onnx:export");
    std::vector<std::optional<Value>> elems(templ->size());
    for (size_t k = 0; k < fillSlots.size(); ++k) {
        elems[static_cast<size_t>(fillSlots[k])] = values[k];
    }
    std::vector<std::optional<int64_t>> known;
    std::vector<bool> symbolic;
    for (size_t i = 0; i < elems.size(); ++i) {
        if (!elems[i] || elems[i]->isConstant()) {
            const int64_t v = elems[i] ? tensor::scalarToInt64(elems[i]->ty->code(), elems[i]->slot)
                                       : templ->get<rtdata::Int64>(i);
            known.push_back(v);
            symbolic.push_back(false);
            continue;
        }
        if (elems[i]->form != Value::Form::Scalar) {
            unsupported(act, "an int array element that depends on the model input must be an int");
        }
        known.push_back(std::nullopt);
        symbolic.push_back(true);
    }
    if (std::ranges::none_of(symbolic, [](bool s) { return s; })) {
        // Every element is a constant: simplification folds an array literal only where replacing
        // it is execution-safe, and one inside a branch arm reaches the export unfolded, so this
        // path sees literals the model already holds the value of. The vector is then one
        // initializer; a Concat of constant parts would compute at model-run time what the
        // exporter already knows, and where the same shape is also a literal the model folds, the
        // two writings of one shape disagree over a `Concat` that need not be in the model.
        std::vector<int64_t> initializer;
        initializer.reserve(known.size());
        for (const std::optional<int64_t> &entry : known) {
            // No element here is symbolic, so every entry was given a value above.
            ASSERT(entry.has_value(), "an int array with no symbolic element has every entry");
            initializer.push_back(*entry);
        }
        return Value::symbolicIntArray(emitter_.int64s(initializer), known);
    }
    std::vector<std::string> parts;
    const int64_t axis[] = {0};
    for (size_t i = 0; i < elems.size(); ++i) {
        if (!symbolic[i]) {
            const int64_t one[] = {*known[i]};
            parts.push_back(emitter_.int64s(one));
            continue;
        }
        parts.push_back(emitter_.node(
            "Unsqueeze",
            {emitter_.operand(*elems[i], TypeCode::Int64), emitter_.int64s(axis)}));
    }
    return Value::symbolicIntArray(
        emitter_.node("Concat", std::move(parts), {Attribute::makeInt("axis", 0)}),
        std::move(known));
}

Value Evaluator::evalAccs(
    Activation &act, gc_node_ref_t ref, gc_node_ref_t from, const MemberRead &read) {
    GCGraph *g         = act.graph;
    // A read by name is a struct's: the type the value is declared with says whether it has fields
    // to look a name up in, and a graph that disagrees is refused rather than read by place. Both
    // readings walk the same run of fields, so the wrong one has a shape and no error.
    if (read.byName) {
        const type::Type *declared = g->node(from)->dataType();
        if (declared != nullptr && declared->code() != TypeCode::Struct) {
            unsupported(
                act,
                "a member is read by name of a value that is not a struct, and only a struct has "
                "fields to read by name");
        }
    }
    const Value source = eval(act, from);

    // The read-back a deferred closure waits for (see deferredElement): the element is wanted
    // here, so it is evaluated instead of being passed on as the marker evalFill left.
    const auto element = [&](size_t index) -> Value {
        if (!isDeferredClosure(source.fields.at(index))) {
            return source.fields.at(index);
        }
        if (std::optional<Value> deferred = deferredElement(act, from, index)) {
            return *deferred;
        }
        return source.fields.at(index);
    };
    type::Type *result = g->node(ref)->dataType();
    if (source.isAggregate()) {
        if (!read.byName) {
            return element(read.index);
        }
        const auto field = static_cast<type::StructType *>(source.camelType)->findField(read.key);
        if (!field) {
            unsupported(act, std::format("no field '{}'", read.key));
        }
        return element(*field);
    }
    if (!source.isConstant()) {
        unsupported(act, "field access on a value that depends on the model input");
    }
    if (!read.byName) {
        auto *tuple = rtdata::fromSlot<::Tuple *>(source.slot);
        Value v     = Value::constant(tuple->get<slot_t>(read.index), result);
        v.label     = std::format("{}_{}", source.label.empty() ? "t" : source.label, read.index);
        return v;
    }
    const std::string key(read.key);
    auto *object = rtdata::fromSlot<::Struct *>(source.slot);
    Value v      = Value::constant(object->get<slot_t>(key, source.ty), result);
    v.label      = key;
    return v;
}

/// Names the objects reachable from `slot` through struct fields and tuple elements.
void collectNames(
    slot_t slot, type::Type *ty, const std::string &name,
    std::unordered_map<slot_t, std::string> &names) {
    if (!ty || !type::isGCTraced(ty->code()) || slot == NullSlot) {
        return;
    }
    if (!name.empty()) {
        names.try_emplace(slot, name);
    }
    if (ty->code() == TypeCode::Struct) {
        auto *strct  = static_cast<type::StructType *>(ty);
        auto *object = rtdata::fromSlot<::Struct *>(slot);
        for (size_t i = 0; i < strct->size(); ++i) {
            const std::string key(strct->fieldName(i));
            collectNames(object->get<slot_t>(key, ty), strct->typeAt(i), key, names);
        }
    } else if (ty->code() == TypeCode::Tuple) {
        auto *tuple  = static_cast<type::TupleType *>(ty);
        auto *object = rtdata::fromSlot<::Tuple *>(slot);
        for (size_t i = 0; i < tuple->size() && i < object->size(); ++i) {
            collectNames(
                object->get<slot_t>(i),
                tuple->typeAt(i),
                std::format("{}_{}", name.empty() ? "t" : name, i),
                names);
        }
    }
}

/// The names of the constants a program holds, for the initializers. A program re-encodes the
/// values it was built from: the object `fn->tuple()`, a closure capture or a value given with
/// `--arg` points at is not the object the program's graphs read, so naming those
/// alone leaves the initializers anonymous. The constants of every graph of `program` are named
/// here: a struct by its fields (the same walk), and a value the entry-arg binder read again by
/// its type and its value, because an array has no field path to be found by.
void collectProgramNames(
    const camel::runtime::Program &program, std::unordered_map<slot_t, std::string> &names) {
    const std::vector<execute::BoundEntryArgument> bound = execute::boundEntryArguments();
    const auto nameGivenConstant = [&](slot_t slot, const type::Type *ty) {
        if (bound.empty() || ty == nullptr || names.contains(slot)) {
            return;
        }
        const auto *object = rtdata::fromSlot<const camel::core::rtdata::Object *>(slot);
        if (object == nullptr) {
            return;
        }
        for (const execute::BoundEntryArgument &argument : bound) {
            const auto *given =
                rtdata::fromSlot<const camel::core::rtdata::Object *>(argument.value);
            if (argument.name.empty() || given == nullptr ||
                (ty != argument.type && !ty->equals(argument.type))) {
                continue;
            }
            if (object->equals(given, ty, /*deep=*/true)) {
                names.try_emplace(slot, argument.name);
                return;
            }
        }
    };
    for (const auto *graph : program.graphs()) {
        const ::Tuple *area              = graph->staticArea();
        const type::TupleType *slotTypes = graph->staticDataType();
        if (area == nullptr || slotTypes == nullptr) {
            continue;
        }
        for (size_t i = 0; i < slotTypes->size() && i < area->size(); ++i) {
            const slot_t slot = area->get<slot_t>(i);
            type::Type *ty    = slotTypes->typeAt(i);
            if (ty == nullptr) {
                continue;
            }
            if (ty->code() == TypeCode::Struct) {
                collectNames(slot, ty, "", names);
            } else if (tensor::isTensorType(ty)) {
                nameGivenConstant(slot, ty);
            }
        }
    }
}

/// Frees the graphs an export produced when it ends, however it ends.
struct DetachedGraphsGuard {
    core::context::Context &ctx;
    ~DetachedGraphsGuard() { ctx.releaseDetachedRuntimeGraphs(); }
};

/// Applies the `dynamic_axes` parameter to a tensor input's declared shape: an axis is counted
/// from the end when negative, an axis outside the rank is refused, and every axis that applies is
/// left without a fixed extent. Both binders call this one definition: the function export reads
/// the rank off an example and the entry export off the declared type, and the axis means the same
/// thing in both. The dynamism itself is remembered in one place, the `ValueInfo.shape` symbolic
/// dim the binders write (`<parameter>_dim<axis>`), which is the same place a negative extent lands
/// -- not a second list kept beside it.
void applyDynamicAxes(tensor::StaticShape &shape, const std::vector<int64_t> &axes) {
    const auto rank = static_cast<int64_t>(shape.size());
    for (int64_t axis : axes) {
        const int64_t a = axis < 0 ? axis + rank : axis;
        if (a < 0 || a >= rank) {
            throw ExportError(
                std::format("dynamic axis {} is out of range for a rank-{} input", axis, rank));
        }
        shape[static_cast<size_t>(a)] = std::nullopt;
    }
}
/// Binds the exported function's parameters to graph inputs shaped like the examples.
class InputBinder {
  public:
    /// `sharedBatch`: whether dynamic axis 0 is named "batch" (one tensor argument) or gets a
    /// symbolic size per argument (several: see bindInputs).
    InputBinder(Emitter &emitter, const ExportOptions &options, bool sharedBatch = true)
        : emitter_(emitter), options_(options), sharedBatch_(sharedBatch) {}

    /// The input value of a parameter like `example`, and the exact type that goes with it.
    std::pair<Value, type::Type *> bind(const Example &example, const std::string &name, bool top) {
        type::Type *ty = example.type;
        if (tensor::isTensorType(ty) || isTensor(example)) {
            const auto *t = rtdata::fromSlot<tensor::Array *>(example.value);
            tensor::StaticShape shape(t->shapeSpan().begin(), t->shapeSpan().end());
            std::vector<size_t> dynamic;
            if (top) {
                // Dynamic axes apply to tensor arguments (data), not to parameter trees.
                applyDynamicAxes(shape, options_.dynamicAxes);
                for (size_t a = 0; a < shape.size(); ++a) {
                    if (!shape[a]) {
                        dynamic.push_back(a);
                    }
                }
            }
            if (!names_.insert(name).second) {
                throw ExportError(std::format("two inputs are named '{}'", name));
            }
            const Value input   = Value::symbolic(name, t->dtype(), shape);
            ValueInfo inputInfo = valueInfoOf(name, factsOf(input));
            for (size_t a : dynamic) {
                (*inputInfo.shape)[a] =
                    Dim{a == 0 && sharedBatch_ ? std::string("batch")
                                               : std::format("{}_dim{}", name, a)};
            }
            emitter_.addInput(std::move(inputInfo));
            return {input, tensor::ops::tensorOf(t->dtype(), std::move(shape))};
        }
        if (ty->code() == camel::nn::OptimizerStateType::typeCode()) {
            // An optimizer state flattens to its two moment trees (one input per leaf, named
            // adam_m_<path> / adam_v_<path> like a parameter tree) plus the step count as a
            // rank-0 int64 input adam_t.
            auto *state    = rtdata::fromSlot<camel::nn::OptimizerStateObject *>(example.value);
            ::Tuple *trees = state->trees();
            type::TupleType *treesType = state->treesType();
            auto [m, mType] = bind({trees->get<slot_t>(0), treesType->typeAt(0)}, "adam_m", false);
            auto [v, vType] = bind({trees->get<slot_t>(1), treesType->typeAt(1)}, "adam_v", false);
            (void)mType;
            (void)vType;
            Value t = Value::symbolicScalar("adam_t", type::Type::Int64());
            if (!names_.insert("adam_t").second) {
                throw ExportError(std::string("two inputs are named 'adam_t'"));
            }
            emitter_.addInput(valueInfoOf("adam_t", factsOf(t)));
            return {
                optimizerStateValue(std::move(m), std::move(v), std::move(t)),
                camel::nn::OptimizerStateType::Default()};
        }
        if (ty->code() == TypeCode::Struct) {
            auto *structType = static_cast<type::StructType *>(ty);
            auto *object     = rtdata::fromSlot<::Struct *>(example.value);
            type::StructTypeFactory factory;
            std::vector<Value> fields;
            for (size_t i = 0; i < structType->size(); ++i) {
                const std::string key(structType->fieldName(i));
                auto [field, fieldType] = bind(
                    {object->get<slot_t>(i), structType->typeAt(i)},
                    top ? key : name + "_" + key,
                    false);
                fields.push_back(std::move(field));
                factory.add(key, fieldType);
            }
            type::Type *exact = factory.build();
            return {Value::aggregate(exact, std::move(fields)), exact};
        }
        if (ty->code() == TypeCode::Tuple) {
            auto *tupleType = static_cast<type::TupleType *>(ty);
            auto *tuple     = rtdata::fromSlot<::Tuple *>(example.value);
            std::vector<type::Type *> types;
            std::vector<Value> fields;
            for (size_t i = 0; i < tupleType->size(); ++i) {
                auto [field, fieldType] = bind(
                    {tuple->get<slot_t>(i), tupleType->typeAt(i)},
                    std::format("{}_{}", name, i),
                    false);
                fields.push_back(std::move(field));
                types.push_back(fieldType);
            }
            type::Type *exact = type::TupleType::create(std::move(types));
            return {Value::aggregate(exact, std::move(fields)), exact};
        }
        throw ExportError(
            std::format(
                "an exported function's arguments must be tensors or tuples/structs of tensors, "
                "not "
                "'{}'",
                ty->toString()));
    }

  private:
    static bool isTensor(const Example &example) {
        return tensor::isTensorType(example.type);
    }

    Emitter &emitter_;
    const ExportOptions &options_;
    bool sharedBatch_ = true;
    std::unordered_set<std::string> names_;
};

/// Makes the graph outputs of a result: one per tensor or scalar, named by its path in the
/// result (`output`, `output_0`, `output_1_fc1_w`, ...).
void emitOutputs(Emitter &emitter, const Value &result, const std::string &name) {
    if (result.isAggregate()) {
        const bool isStruct = result.camelType->code() == TypeCode::Struct;
        for (size_t i = 0; i < result.fields.size(); ++i) {
            const std::string key =
                isStruct
                    ? std::string(static_cast<type::StructType *>(result.camelType)->fieldName(i))
                    : std::to_string(i);
            emitOutputs(emitter, result.fields[i], name + "_" + key);
        }
        return;
    }
    if (result.isConstant() && result.ty &&
        (result.ty->code() == TypeCode::Tuple || result.ty->code() == TypeCode::Struct)) {
        emitOutputs(emitter, Value::aggregate(result.ty, elementsOf(result.slot, result.ty)), name);
        return;
    }
    const TensorFacts facts = factsOf(result);
    if (!facts.dtype) {
        throw ExportError(
            std::format(
                "output '{}' must be a tensor or a number, not '{}'",
                name,
                result.ty ? result.ty->toString() : "a value of unknown type"));
    }
    // A graph output is a value of its own: two outputs that are the same result (the same
    // tensor and scalar, or one returned twice) need two Identity nodes with two names, because
    // a model's graph may not name one value as two outputs. node() would merge the second
    // Identity into the first by structural CSE.
    const std::string output =
        emitter.appendIdentity(emitter.graph(), emitter.operand(result), name);
    emitter.graph().outputs.push_back(valueInfoOf(output, facts));
}

/// The capability table of the export target, or null when the check is off. Throws on an
/// unknown target.
const CapabilityTable *capabilitiesFor(const ExportOptions &options) {
    if (options.target.empty() || options.target == "none") {
        return nullptr;
    }
    const CapabilityTable *capabilities = CapabilityTable::forTarget(options.target);
    if (!capabilities) {
        std::string known;
        for (const std::string &t : CapabilityTable::targets()) {
            known += (known.empty() ? "" : ", ") + t;
        }
        throw ExportError(
            std::format(
                "unknown export target '{}' (known: {}, or 'none')",
                options.target,
                known));
    }
    return capabilities;
}

/// The function's own parameters, by group, and its name: the three readings this check makes are
/// all on the view (`ports` and `name`), so it asks the view and not the representation.
void checkArity(const graph::GraphView &g, size_t examples) {
    const size_t with = g.ports(graph::PortGroup::Context).size();
    const size_t norm = g.ports(graph::PortGroup::Normal).size();
    if (with != 0 || norm != examples) {
        throw ExportError(
            std::format(
                "'{}' takes {} arguments but {} examples were given",
                g.name(),
                with + norm,
                examples));
    }
}

/// Whether a value of type `have` (the exact type of an example) can be the argument of a
/// parameter declared `want`: a tensor where a tensor is declared, of an element type and a
/// shape the declaration does not contradict, and the same through tuples and structs. Only
/// what the two types contradict is refused; a declaration that says less than the example
/// (a plain `Tensor`) accepts it.
bool exampleFits(type::Type *want, type::Type *have) {
    if (!want || !have || want == have) {
        return true;
    }
    if (tensor::isTensorType(want)) {
        return tensor::isTensorType(have) &&
               want->castSafetyFrom(have) != type::CastSafety::Forbidden;
    }
    if (want->code() == TypeCode::Tuple) {
        auto *w = static_cast<type::TupleType *>(want);
        if (have->code() != TypeCode::Tuple) {
            return false;
        }
        auto *h = static_cast<type::TupleType *>(have);
        if (w->size() != h->size()) {
            return false;
        }
        for (size_t i = 0; i < w->size(); ++i) {
            if (!exampleFits(w->typeAt(i), h->typeAt(i))) {
                return false;
            }
        }
        return true;
    }
    if (want->code() == TypeCode::Struct) {
        if (have->code() != TypeCode::Struct) {
            return false;
        }
        auto *w = static_cast<type::StructType *>(want);
        auto *h = static_cast<type::StructType *>(have);
        for (size_t i = 0; i < w->size(); ++i) {
            const auto field = h->findField(w->fieldName(i));
            if (!field || !exampleFits(w->typeAt(i), h->typeAt(*field))) {
                return false;
            }
        }
        return true;
    }
    return true;
}

/// Refuses an example that cannot be the argument of the parameter it is given for. The
/// function is specialized for the examples' types whatever its parameters declare, so without
/// this a tuple given where a tensor is declared surfaces later, as a failure of whatever
/// operator first uses the parameter.
void checkExamples(const graph::GraphView &g, std::span<type::Type *const> exact) {
    const auto *funcType = g.funcType();
    if (!funcType) {
        return;
    }
    const std::string fn(g.name().substr(0, g.name().find('$')));
    for (size_t i = 0; i < exact.size() && i < funcType->normTypesCount(); ++i) {
        type::Type *declared = funcType->normTypeAt(i);
        if (exampleFits(declared, exact[i])) {
            continue;
        }
        const size_t nameIndex = funcType->withTypesCount() + i;
        const std::string param =
            nameIndex < funcType->argNamesCount()
                ? std::format("parameter '{}'", std::string(funcType->argNameAt(nameIndex)))
                : std::format("parameter {}", i);
        std::string hint;
        if (exact.size() == 1 && exact[0]->code() == TypeCode::Tuple) {
            auto *tuple = static_cast<type::TupleType *>(exact[0]);
            if (tuple->size() == 1 && exampleFits(declared, tuple->typeAt(0))) {
                hint = "; the example of a function of one parameter is its argument itself, "
                       "not a tuple of arguments: pass the value, not a tuple that holds it";
            }
        }
        throw ExportError(
            std::format(
                "the example given for {}{} is a '{}', but the parameter is declared '{}'{}",
                param,
                isSourceName(fn) ? std::format(" of '{}'", fn) : std::string(),
                exact[i]->toString(),
                declared->toString(),
                hint));
    }
}

struct BoundInputs {
    std::vector<Value> values;
    std::vector<type::Type *> types; // the exact type of each input (dtypes and shapes)
};

/// Declares one graph input per tensor of `examples` and returns the parameters' values.
BoundInputs
bindInputs(Emitter &emitter, const ExportOptions &options, std::span<const Example> examples) {
    // Dynamic axis 0 is the symbolic size "batch" when the function has one tensor argument.
    // With several, the option cannot say which of them are data: weights passed next to the
    // data would be declared to have the batch's extent (a model that loads and then fails on
    // ONNX Runtime at other batch sizes), so each argument gets its own symbolic size and
    // nothing is claimed about their equality.
    size_t batched = 0;
    for (const Example &example : examples) {
        if (!tensor::isTensorType(example.type)) {
            continue;
        }
        const auto *t = rtdata::fromSlot<tensor::Array *>(example.value);
        batched += t->shapeSpan().empty() ? 0 : 1;
    }
    const bool sharedBatch = batched <= 1;
    InputBinder binder(emitter, options, sharedBatch);
    BoundInputs inputs;
    size_t tensorArgs = 0;
    for (const Example &example : examples) {
        tensorArgs += tensor::isTensorType(example.type) ? 1 : 0;
    }
    for (size_t i = 0; i < examples.size(); ++i) {
        const std::string name  = tensorArgs == 1 && examples.size() == 1
                                      ? options.inputName
                                      : std::format("{}{}", options.inputName, i);
        auto [input, exactType] = binder.bind(examples[i], name, true);
        inputs.values.push_back(std::move(input));
        inputs.types.push_back(exactType);
    }
    return inputs;
}

Model finishModel(Emitter &emitter, const ExportOptions &options) {
    // The zero-chain fold has run while the graph was emitted; what it left behind is read here,
    // before the graph is handed out.
    emitter.finishZeroChainStats();
    if (options.prepStats) {
        const Emitter::ZeroChainStats &zero = emitter.zeroChainStats();
        std::cerr << "ONNX_ZERO_CHAIN adds_removed=" << zero.addsRemoved
                  << " chains_folded=" << zero.chainsFolded
                  << " adds_left_unknown=" << zero.addsLeftUnknown
                  << " unused_zero_initializers=" << zero.unusedZeroInitializers << std::endl;
    }
    Model model;
    model.graph    = std::move(emitter.graph());
    model.opset    = options.opset;
    model.metadata = emitter.metadata();
    return model;
}

/// How both export entries simplify the bound function: the std::opt fixpoint with
/// everything that is not recursive inlined, and the export-only split of branched calls.
OptimizeRewriteConfig exportRewriteConfig() {
    OptimizeRewriteConfig config;
    // Everything that is not recursive is inlined; ONNX has no calls.
    config.inlineConfig.smallSubgraphMaxComputeNodes = std::numeric_limits<size_t>::max();
    // An export has to reach straight-line code or it is refused, so it is not held to the growth
    // bounds that keep an optimization pass cheap (the growth_budget parameter belongs to the
    // pass on the pipeline, and an export that runs after it may be held to it). A graph too
    // large for the runtime representation fails at commit.
    config.growthBudget.nodes         = std::numeric_limits<size_t>::max();
    config.inlineConfig.maxOwnerNodes = std::numeric_limits<size_t>::max();
    // The same for the size of a folded constant: a model's weights are constants the file has to
    // hold anyway, so an export that had to leave a large one as a computation would refuse the
    // program (constant_budget belongs to the pass on the pipeline, like growth_budget).
    config.constantBudgetBytes = std::numeric_limits<size_t>::max();
    return config;
}

// Recursion unrolls about one level per round; one of dynamic depth stops changing instead.
constexpr size_t kMaxExportRounds = 4096;

/// The simplification onnx::model performs on the bound function: macro expansion and the
/// export simplification, to a fixpoint of the two.
const camel::runtime::Program *simplifyFully(
    const core::context::context_ptr_t &context, const camel::runtime::Program *program,
    std::ostream &log) {
    OptimizeRewriteConfig config = exportRewriteConfig();
    // The runs in a row that changed one graph: this loop asks the engine again and again, so the
    // count has to live as long as the export does. The engine requires the state and refuses a run
    // given none (engine.cpp); with a count of its own per run it could never reach `settle_runs`,
    // so a recursion it unrolls level by level would export instead of being reported.
    SettleStreak settleStreak;
    config.settleStreak = &settleStreak;
    constexpr size_t kMaxRounds        = kMaxExportRounds;
    // Macros (grad, with_grad) expand once their arguments are constants, which
    // simplification may be what makes them.
    const auto expandedFunction = [&](const camel::runtime::Program *base) {
        const Function *result = MacroRewritePass(context).apply(base, log);
        return result != nullptr && result->graph() != nullptr
                   ? camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraph(
                         *result->graph())
                   : nullptr;
    };
    program = expandedFunction(program);
    while (program != nullptr) {
        program = simplifyGraph(context, program, config, log, kMaxRounds);
        const camel::runtime::Program *expanded = expandedFunction(program);
        if (expanded == nullptr || expanded == program) {
            break;
        }
        program = expanded;
    }
    return program;
}

/// The type of a constant with everything its value fixes: a tensor's element type and shape,
/// through structs and tuples. `declared` itself when the value adds nothing to it. The static
/// type of a captured value says what the program declared (`{ w: Tensor }` for weights read
/// from a file), and types only flow into the functions a constant is passed to (an object is
/// not bound into its callee): with the declared type the body of a loop knows less about the
/// weights than the place that calls it, every level of the recursion the simplification
/// unrolls there is again more precisely typed than the loop, and the unrolling never ends.
type::Type *exactTypeOf(slot_t value, type::Type *declared) {
    if (!declared || value == NullSlot) {
        return declared;
    }
    if (tensor::isTensorType(declared)) {
        const auto *t = rtdata::fromSlot<tensor::Array *>(value);
        return tensor::ops::tensorOf(
            t->dtype(),
            tensor::StaticShape(t->shapeSpan().begin(), t->shapeSpan().end()));
    }
    if (declared->code() == TypeCode::Struct) {
        auto *structType = static_cast<type::StructType *>(declared);
        auto *object     = rtdata::fromSlot<::Struct *>(value);
        type::StructTypeFactory factory;
        bool changed = false;
        for (size_t i = 0; i < structType->size(); ++i) {
            type::Type *field = exactTypeOf(object->get<slot_t>(i), structType->typeAt(i));
            changed           = changed || field != structType->typeAt(i);
            factory.add(std::string(structType->fieldName(i)), field);
        }
        return changed ? factory.build() : declared;
    }
    if (declared->code() == TypeCode::Tuple) {
        auto *tupleType = static_cast<type::TupleType *>(declared);
        auto *object    = rtdata::fromSlot<::Tuple *>(value);
        if (tupleType->isCell() || object->size() != tupleType->size()) {
            return declared;
        }
        std::vector<type::Type *> types;
        bool changed = false;
        for (size_t i = 0; i < tupleType->size(); ++i) {
            types.push_back(exactTypeOf(object->get<slot_t>(i), tupleType->typeAt(i)));
            changed = changed || types.back() != tupleType->typeAt(i);
        }
        return changed ? type::TupleType::create(std::move(types)) : declared;
    }
    return declared;
}

/// Binds the closure slots of the graph `transaction` owns to the constants `captures` (a
/// closure the program builds from constants, which exists only as a FILL node until the
/// program runs).
void bindCaptures(camel::runtime::GraphTransaction &transaction, std::span<const Example> captures) {
    auto &draft = transaction.edit();
    const std::vector<gc_node_ref_t> nodes(
        draft.closureNodes().begin(),
        draft.closureNodes().end());
    if (nodes.size() != captures.size()) {
        throw ExportError(
            std::format(
                "the function captures {} values but {} are bound",
                nodes.size(),
                captures.size()));
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        const gc_node_ref_t value = draft.materializeStaticValue(
            captures[i].value,
            exactTypeOf(captures[i].value, captures[i].type),
            0);
        draft.replaceAllValueUses(nodes[i], value);
        draft.removeClosureNode(nodes[i]);
        draft.eraseNode(nodes[i]);
    }
}

/// How much of the function's simplification an export performs itself.
enum class Preparation {
    /// The function export with example types (`onnx::model`): macro expansion and the whole
    /// export simplification.
    Full,
    /// `translateFunction` and the pass: the same simplification without macro expansion, which
    /// is the business of std::macro before them.
    ShapesOnly,
};

/// The second half of every export: simplifies `program` (whose entry graph has parameters that
/// already have the types of `inputs`), translates its entry with its parameters bound to
/// `inputs` and declares the outputs. `names` are the source names of constant objects, for the
/// initializers.
Model translatePrepared(
    core::context::Context &ctx, Emitter &emitter, const camel::runtime::Program *program,
    std::span<const Value> inputs, std::unordered_map<slot_t, std::string> names,
    const ExportOptions &options, Preparation preparation);

Model exportBound(
    core::context::Context &ctx, ::Function *fn, std::span<const Example> captures,
    std::span<const Example> examples, const ExportOptions &options, Preparation preparation) {
    if (!fn || !fn->graph()) {
        throw ExportError("expected a function value");
    }
    auto *graph = fn->graph();
    checkArity(graph->view(), examples.size());

    Emitter emitter(options.opset, capabilitiesFor(options), options.target);
    emitter.graph().name                        = options.graphName;
    const BoundInputs bound                     = bindInputs(emitter, options, examples);
    const std::vector<Value> &inputs            = bound.values;
    const std::vector<type::Type *> &inputTypes = bound.types;
    checkExamples(graph->view(), inputTypes);

    // The function applied to inputs of the examples' types, with its captures bound, is a
    // program of its own: simplification specializes it for the input shapes, inlines its
    // calls, unrolls recursion of static depth and folds everything that does not depend on the
    // inputs. The running program is left as it is. Simplification allocates and may collect:
    // what is read afterwards stays rooted.
    std::optional<core::mm::RootHandle> rooted;
    if (fn->tuple()) {
        rooted.emplace(
            core::mm::autoSpace(),
            const_cast<::Tuple *>(fn->tuple()),
            fn->tupleType(),
            "onnx::export_model");
    }
    DetachedGraphsGuard guard{ctx};
    const auto context = ctx.shared_from_this();
    const camel::runtime::Program *prepared = nullptr;
    {
        // The base the export reads through is the closure of the function value it exports. A
        // program that owns this graph -- the load that made it, or the commit that produced this
        // version -- owns the table that resolves the names the function calls; it is preferred,
        // because a satellite a transform built over an earlier program holds the versions the
        // transform read before it staged its result, and its table would resolve the function's
        // captured function values to those stale versions. A graph no program owns, and the
        // value's closure otherwise, is read from the value's own graph and table.
        const camel::runtime::Program *owner =
            camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraph(*graph);
        const bool ownerHoldsGraph =
            owner != nullptr && owner->owns(graph->id()) && owner->graph(graph->id()) == graph;
        camel::runtime::RuntimeGraphDraftSession session =
            ownerHoldsGraph ? camel::runtime::RuntimeGraphDraftSession(context, owner, graph)
                            : camel::runtime::RuntimeGraphDraftSession(context, *fn);
        if (!captures.empty()) {
            bindCaptures(session.rootDraft(), captures);
        }
        // Captured values are constants of the model: they get the types their values fix.
        std::vector<type::Type *> captureTypes;
        if (const ::Tuple *captured = fn->tuple(); captured && fn->tupleType()) {
            // The tuple and its type describe one closure, so a size difference is the fact to
            // report: clamping the loop to the shorter of the two would read a closure that is not
            // the one either of them names, and hide the difference instead of naming it.
            if (captured->size() != fn->tupleType()->size()) {
                throw ExportError(
                    std::format(
                        "the function carries {} captured values but its type names {}",
                        captured->size(),
                        fn->tupleType()->size()));
            }
            for (size_t i = 0; i < captured->size(); ++i) {
                captureTypes.push_back(
                    exactTypeOf(captured->get<slot_t>(i), fn->tupleType()->typeAt(i)));
            }
        }
        // `bindCaptures` above is what binds the captures, and it only runs when the caller
        // supplied their values: with no examples the draft still carries the closure formals, and
        // this call is the one that has to hand them their values.
        camel::runtime::bindFunctionCall(
            session.rootDraft(),
            fn,
            inputTypes,
            captureTypes,
            !captures.empty());
        prepared = session.commit();
        // The commit returns the program without installing it; the guard below is what lets go of
        // it when the export is done, so register it here while the session still holds it.
        ctx.trackDetachedRuntimeProgram(prepared);
    }
    std::unordered_map<slot_t, std::string> names;
    for (const Example &capture : captures) {
        collectNames(capture.value, capture.type, "", names);
    }
    if (rooted) {
        const auto *captured = rooted->getAs<::Tuple>();
        const auto *layout   = static_cast<const type::TupleType *>(rooted->type());
        for (size_t i = 0; i < captured->size(); ++i) {
            collectNames(captured->get<slot_t>(i), layout->typeAt(i), "", names);
        }
    }
    return translatePrepared(
        ctx,
        emitter,
        prepared,
        inputs,
        std::move(names),
        options,
        preparation);
}

/// The export's simplification filled the space graphs live in. With a recursion in the
/// function that is an unrolling that did not end: said so, with what could not be placed, at
/// the recursive call. Returns (the caller rethrows `error`) when `error` is something else or
/// the function has no recursion.
void refuseUnendedUnrolling(
    core::context::Context &ctx, const GCGraph *received, const std::exception &error) {
    const auto *full = dynamic_cast<const camel::runtime::GraphSpaceExhausted *>(&error);
    if (!full) {
        return;
    }
    const auto call = findRecursiveCall(programOf(ctx, received), received);
    if (!call) {
        return;
    }
    const uint64_t origin = call->first->nodeOrigin(call->second);
    std::string location;
    if (const auto source = ctx.sourceContext();
        source && origin != camel::source::kInvalidOriginId) {
        if (const auto *file = source->fileForOrigin(origin)) {
            const auto range = source->resolveOrigin(origin);
            location         = std::format(
                "{}:{}:{}",
                file->path,
                range.start.line + 1,
                range.start.character + 1);
        }
    }
    const std::string name = call->first->name().substr(0, call->first->name().find('$'));
    // What the export received, for scale: the graphs and nodes reachable by direct calls.
    size_t graphs = 0, nodes = 0;
    {
        std::unordered_set<const GCGraph *> seen;
        std::vector<const GCGraph *> work{received};
        while (!work.empty()) {
            const auto *g = work.back();
            work.pop_back();
            if (g == nullptr || !seen.insert(g).second || !g->hasNodePayload()) {
                continue;
            }
            ++graphs;
            for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
                if (*it == nullptr) {
                    continue;
                }
                ++nodes;
                if (g->view().kindOf(it.ref()) == camel::graph::NodeKind::Func) {
                    work.push_back(programOf(ctx, g).calleeOf(
                        programOf(ctx, g).enclosingTable(*g),
                        *g,
                        it.ref()));
                }
            }
        }
    }
    throw ExportError(
        std::format(
            "the simplification of the exported function did not end: unrolling the "
            "recursion{} filled the memory the compiler keeps graphs in (the graph '{}' it was "
            "building takes {} bytes and no longer fits; the function the export received had "
            "{} nodes in {} graphs). A recursion "
            "whose depth depends on the model input is exported as a loop once its body stops "
            "changing; here every level that was unrolled gave the next call arguments more "
            "specific than the loop's own (a more precise type, or a constant), so one more "
            "level was unrolled each time. Give the values the recursion carries and the "
            "constants it uses types that say their element type and shape (`x as f32[...]`, "
            "`x as f32[n, 1024]`)",
            isSourceName(name) ? std::format(" of '{}'", name) : std::string(),
            full->graph(),
            full->bytes(),
            nodes,
            graphs),
        location,
        origin,
        ExportError::Kind::Other);
}

Model translatePrepared(
    core::context::Context &ctx, Emitter &emitter, const camel::runtime::Program *program,
    std::span<const Value> inputs, std::unordered_map<slot_t, std::string> names,
    const ExportOptions &options, Preparation preparation) {
    const auto context = ctx.shared_from_this();
    // The function the export translates is private: no context holds it, and the simplification
    // below makes a program of its own. Hold each one while the export reads it.
    camel::runtime::ProgramHold preparedHold(ctx, program);
    auto *root      = program->root();
    std::ostringstream log;
    // The pass entry (ShapesOnly): the preceding passes simplified the program without two
    // things only the export knows: the shapes of the examples (binding their types above
    // re-inferred the node types, so the shape of a tensor and the arithmetic on it are
    // constants now, and a recursion bounded by a shape can unroll) and the split of branched
    // calls, which is valid only for a consumer that never executes the graph. The same
    // simplification as onnx::model finishes the job with them, so that the two entries accept
    // the same functions. Macros are not expanded here: that stays the business of std::macro
    // before this pass.
    const auto *beforeSimplify                        = root;
    const camel::runtime::Program *programBeforeSimplify = program;
    // Measurement aid: what the bound function looks like when the export receives it and
    // after the export's own simplification (one line each on stderr).
    const bool prepStats = options.prepStats;
    if (prepStats) {
        std::cerr << "ONNX_PREP_STATS received " << reachableStats(*program, root) << std::endl;
    }
    // A program that does more than compute is refused here, on what the export received, because
    // the simplification is not what decides it and it is not always able to run: the export
    // unrolls a recursion level by level, so a recursion whose depth is a constant asks for that
    // many levels, and the rewrite engine gives up first (`Pass 'std::opt' failed with an internal
    // error: the rewrite of graph '__root__' did not settle: 32 consecutive runs each changed the
    // program`, a defect of the compiler blamed on the program). The operators whose verdict the
    // simplification can still change are left to the check after it (defect A5).
    refuseEffectsOf(ctx, ctx.sourceContext(), root, /*beforeSimplification=*/true);
    // The loop forms the export makes of the folds it finds: each is a program of its own, and the
    // export reads it afterwards, so they live as long as this function does.
    std::vector<camel::runtime::ProgramHold> foldForms;
    std::string foldWhy;
    try {
        // One export, one count of the runs that changed a graph: the engine requires the state,
        // and a run given none is refused (engine.cpp).
        SettleStreak settleStreak;
        OptimizeRewriteConfig exportConfig = exportRewriteConfig();
        exportConfig.settleStreak          = &settleStreak;
        program =
            preparation == Preparation::ShapesOnly
                ? simplifyGraph(context, program, exportConfig, log, kMaxExportRounds)
                : simplifyFully(context, program, log);
        preparedHold = camel::runtime::ProgramHold(ctx, program);
        if (program == nullptr) {
            // The engine gave up without an exception: it committed its diagnostic and returned
            // no program. A program that is refused for a reason of its own is refused here (the
            // diagnostic is already written, so this only adds what it could not say).
            refuseEffectsOf(ctx, ctx.sourceContext(), beforeSimplify, false);
            throw ExportError(
                "the simplification of the exported function did not end",
                std::string(),
                camel::source::kInvalidOriginId,
                ExportError::Kind::Other);
        }
        // The simplified program is the export's private program: no context installs it, so the
        // guard that owns this export keeps it alive until the translation is done.
        ctx.trackDetachedRuntimeProgram(program);
        root = program->root();
        collectProgramNames(*program, names);
        // The folds the simplified function holds are the loops they are: ONNX has a `Loop` and no
        // fold, and a loop is what the export translates (`evalLoopNode`). The rewrite is
        // `foldLoopOf`, the one place a fold is read as a loop (`transforms/fold_loop.h`); a
        // function with several folds loses one per call, so the question is asked again of the
        // graph the answer is written in. A fold the rewrite declines leaves its reason in
        // `foldWhy`, and the export refuses with that sentence rather than handing the translator
        // an operator it cannot read.
        while (camel::runtime::GCGraph *loop =
                   foldLoopOf(context, program, *root, foldForms, &foldWhy)) {
            root = loop;
        }
    } catch (const ExportError &) {
        throw;
    } catch (const std::exception &e) {
        // The simplification gave up on a program that cannot be exported for a reason of its
        // own: an impure operator is not a computation, whatever the simplification makes of the
        // recursion around it. That reason is looked for here, on the graph the export received,
        // because the simplification's own failure is a budget running out -- a recursion whose
        // depth is a constant is unrolled that many levels -- and reporting it as the export's
        // internal error said nothing about the program. A program whose simplification failed
        // without such an operator goes on to the diagnostics below.
        refuseEffectsOf(ctx, ctx.sourceContext(), beforeSimplify, false);
        // Simplification unrolls a recursion level by level. A function that calls itself
        // twice on one path doubles with every level, and when its depth depends on the model
        // input nothing ends that before memory runs out. Say so, at
        // the call, instead of reporting the allocation failure.
        const auto tree = findTreeRecursion(*programBeforeSimplify, beforeSimplify);
        if (!tree) {
            // The other way an unrolling ends badly: the
            // space all graphs live in is full (a recursion that is unrolled without end).
            refuseUnendedUnrolling(ctx, beforeSimplify, e);
            throw;
        }
        const uint64_t origin = tree->first->nodeOrigin(tree->second);
        std::string location;
        if (const auto source = ctx.sourceContext();
            source && origin != camel::source::kInvalidOriginId) {
            if (const auto *file = source->fileForOrigin(origin)) {
                const auto range = source->resolveOrigin(origin);
                location         = std::format(
                    "{}:{}:{}",
                    file->path,
                    range.start.line + 1,
                    range.start.character + 1);
            }
        }
        throw ExportError(
            std::format(
                "a function calls itself more than once on one path (tree recursion) and "
                "the depth does not become a constant, so the recursion cannot be unrolled "
                "(simplification stopped with: {}); only a recursion with one recursive call "
                "can be exported as loops",
                e.what()),
            location,
            origin,
            ExportError::Kind::CallRemains);
    }
    if (prepStats) {
        std::cerr << "ONNX_PREP_STATS simplified " << reachableStats(*program, root) << std::endl;
    }
    // A fold the loop rewrite declined: the sentence is that rewrite's (`fold_loop.h`), and it
    // names what stopped it -- the fold's function captures values, the function it folds has an
    // effect, and so on. The export does not add a reading of its own to it.
    if (!foldWhy.empty()) {
        throw ExportError(
            std::format("an array fold cannot be exported: {}", foldWhy),
            std::string(),
            camel::source::kInvalidOriginId,
            ExportError::Kind::Other);
    }
    if (options.dump) {
        (void)GraphVizDumpPass(context).apply(program, std::cerr);
    }

    Evaluator evaluator(emitter, options, ctx, std::move(names), ctx.sourceContext());
    evaluator.refuseEffects(root);
    emitOutputs(emitter, evaluator.translate(root, inputs), options.outputName);
    return finishModel(emitter, options);
}

/// Declares the model inputs of a parameter of the entry function from its declared type:
/// one input per tensor or number, named after the parameter (`x`), a struct field or tuple
/// element by its path (`m_fc1_w`, `t_0`).
class DeclaredInputBinder {
  public:
    DeclaredInputBinder(Emitter &emitter, const ExportOptions &options)
        : emitter_(emitter), options_(options) {}

    Value bind(type::Type *ty, const std::string &name, const std::string &param) {
        if (!ty) {
            refuse(param, name, "has no declared type");
        }
        if (tensor::isTensorType(ty)) {
            const tensor::TensorFacts declared = tensor::tensorFactsOf(ty);
            if (!declared.dtype || !declared.shape) {
                refuse(
                    param,
                    name,
                    std::format(
                        "is declared '{}', which leaves its {} unknown; a model input needs "
                        "both: write the type with them, e.g. f32[2, 3] (write `?` "
                        "or a dimension name where a dimension is not known), or give the "
                        "parameter a value "
                        "with --arg, which makes it a constant of the model",
                        ty->toString(),
                        !declared.shape ? (declared.dtype ? "shape" : "element type and shape")
                                        : "element type"));
            }
            tensor::StaticShape shape = *declared.shape;
            std::vector<size_t> dynamic;
            for (size_t a = 0; a < shape.size(); ++a) {
                if (shape[a] < 0) {
                    shape[a] = std::nullopt;
                }
            }
            for (size_t a = 0; a < shape.size(); ++a) {
                if (!shape[a]) {
                    dynamic.push_back(a);
                }
            }
            declare(name);
            const Value input   = Value::symbolic(name, declared.dtype, shape);
            ValueInfo inputInfo = valueInfoOf(name, factsOf(input));
            for (size_t a : dynamic) {
                (*inputInfo.shape)[a] = Dim{std::format("{}_dim{}", name, a)};
            }
            emitter_.addInput(std::move(inputInfo));
            return input;
        }
        switch (ty->code()) {
        case TypeCode::Int32:
        case TypeCode::Int64:
        case TypeCode::Float32:
        case TypeCode::Float64:
        case TypeCode::Bool: {
            declare(name);
            Value input = Value::symbolicScalar(name, ty);
            emitter_.addInput(valueInfoOf(name, factsOf(input)));
            return input;
        }
        case TypeCode::Struct: {
            auto *structType = static_cast<type::StructType *>(ty);
            std::vector<Value> fields;
            for (size_t i = 0; i < structType->size(); ++i) {
                fields.push_back(bind(
                    structType->typeAt(i),
                    name + "_" + std::string(structType->fieldName(i)),
                    param));
            }
            return Value::aggregate(ty, std::move(fields));
        }
        case TypeCode::Tuple: {
            auto *tupleType = static_cast<type::TupleType *>(ty);
            std::vector<Value> fields;
            for (size_t i = 0; i < tupleType->size(); ++i) {
                fields.push_back(bind(tupleType->typeAt(i), std::format("{}_{}", name, i), param));
            }
            return Value::aggregate(ty, std::move(fields));
        }
        default:
            break;
        }
        refuse(
            param,
            name,
            std::format(
                "has type '{}'; a model input is a tensor, a number, or a struct or tuple of "
                "those (give the parameter a value with --arg to make it a constant of the "
                "model)",
                ty->toString()));
    }

  private:
    [[noreturn]] static void
    refuse(const std::string &param, const std::string &name, const std::string &why) {
        throw ExportError(
            name == param ? std::format("parameter '{}' of 'main' {}", param, why)
                          : std::format("'{}' of parameter '{}' of 'main' {}", name, param, why));
    }

    void declare(const std::string &name) {
        if (!names_.insert(name).second) {
            throw ExportError(std::format("two inputs are named '{}'", name));
        }
    }

    Emitter &emitter_;
    const ExportOptions &options_;
    std::unordered_set<std::string> names_;
};

} // namespace

Model translateEntryGraph(
    core::context::Context &ctx, const camel::runtime::Program *program,
    const ExportOptions &options) {
    auto *root = program->root();
    Emitter emitter(options.opset, capabilitiesFor(options), options.target);
    emitter.graph().name = options.graphName;

    // One model input per parameter the entry graph still has, `with` ones first: the order
    // the parameters are bound in.
    DeclaredInputBinder binder(emitter, options);
    std::vector<Value> inputs;
    const auto *funcType   = root->funcType();
    const size_t withCount = root->withPorts().size();
    const size_t portCount = withCount + root->normPorts().size();
    for (size_t i = 0; i < portCount; ++i) {
        const bool isWith        = i < withCount;
        const size_t k           = isWith ? i : i - withCount;
        const gc_node_ref_t port = isWith ? root->withPorts()[k] : root->normPorts()[k];
        const std::string name   = funcType && i < funcType->argNamesCount()
                                       ? std::string(funcType->argNameAt(i))
                                       : std::format("{}{}", options.inputName, i);
        const bool known =
            funcType && (isWith ? k < funcType->withTypesCount() : k < funcType->normTypesCount());
        if (known && (isWith ? funcType->withIsVarAt(k) : funcType->normIsVarAt(k))) {
            throw ExportError(
                std::format(
                    "parameter '{}' of 'main' is a 'var' parameter, a variable of the caller; "
                    "a model has no such input",
                    name));
        }
        type::Type *declared = known ? (isWith ? funcType->withTypeAt(k) : funcType->normTypeAt(k))
                                     : root->node(port)->dataType();
        inputs.push_back(binder.bind(declared, name, name));
    }

    // The objects given with --arg are constants of the graph; the initializers they become
    // are named after the parameter (a struct's leaves after their fields).
    std::unordered_map<slot_t, std::string> names;
    for (const auto &argument : execute::boundEntryArguments()) {
        collectNames(argument.value, argument.type, argument.name, names);
    }
    DetachedGraphsGuard guard{ctx};
    return translatePrepared(
        ctx,
        emitter,
        program,
        inputs,
        std::move(names),
        options,
        Preparation::ShapesOnly);
}

Model translateFunction(
    core::context::Context &ctx, ::Function *fn, std::span<const Example> captures,
    std::span<const Example> examples, const ExportOptions &options) {
    return exportBound(ctx, fn, captures, examples, options, Preparation::ShapesOnly);
}

Model exportFunction(
    core::context::Context &ctx, ::Function *fn, std::span<const Example> examples,
    const ExportOptions &options) {
    return exportBound(ctx, fn, {}, examples, options, Preparation::Full);
}

} // namespace camel::onnx


