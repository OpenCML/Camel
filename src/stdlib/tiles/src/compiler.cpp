// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Translate the supported pure tensor subgraphs without running user operators on the host.

#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/tree.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/facts/core_values.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/terminal_readers.h"
#include "src/stdlib/tensor/attrs.h"
#include "src/stdlib/tensor/kernels/normalization.h"
#include "src/stdlib/tensor/ops/registry.h"
#include "src/stdlib/tensor/ops/support.h"
#include "src/stdlib/tensor/tensor.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/access.h"
#include "tiles/internal/adam_decomposition.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/dtype_map.h"
#include "tiles/internal/kernel_ir.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/resident_block.h"
#include "tiles/program.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace camel::tiles {
namespace rt = runtime;
namespace ty = core::type;
namespace td = core::rtdata;
using tensor::ops::ConstArg;

const OperatorLowering *operatorLowering(core::OperId oper) {
    using Kind                  = LoweringKind;
    static const auto lowerings = [] {
        std::unordered_map<core::OperId, OperatorLowering> table;
        auto &operators = core::OperatorTable::instance();
        const auto add  = [&](std::string_view uri,
                              Kind kind,
                              std::string_view opcode   = {},
                              DType width               = DType::F32,
                              uint64_t staticOperands   = 0,
                              uint64_t typeOnlyOperands = 0,
                              uint16_t semanticMajor    = 1) -> OperatorLowering     &{
            const auto entry = table.emplace(
                operators.intern(std::string(uri)),
                OperatorLowering{
                    kind,
                    opcode,
                    width,
                    staticOperands,
                    typeOnlyOperands,
                    semanticMajor});
            return entry.first->second;
        };
        const auto tensor = [&](Kind kind,
                                std::initializer_list<std::string_view>
                                    names,
                                uint64_t typeOnlyOperands = 0) {
            for (auto name : names)
                add(std::string("tensor:") + std::string(name),
                    kind,
                    name,
                    DType::F32,
                    0,
                    typeOnlyOperands);
        };
        tensor(Kind::Unary, {"neg", "abs", "exp", "log", "sqrt", "rsqrt", "relu", "gelu"});
        tensor(
            Kind::Binary,
            {"add", "subtract", "multiply", "divide", "maximum", "minimum", "gelu_grad"});
        tensor(Kind::Comparison, {"gt", "strict_eq"});
        tensor(Kind::Select, {"where"});
        add("tensor:zeros", Kind::ShapeFill, "zeros", DType::F32, 1);
        tensor(Kind::AxisReduction, {"sum_axis", "max_axis"});
        add("tensor:mean_axis", Kind::AxisReduction, "mean_axis", DType::F32, 0, 0, 2);
        tensor(Kind::PositionReduction, {"argmax_axis", "argmin_axis"});
        tensor(Kind::View, {"transpose", "permute", "broadcast_like", "expand_axis"});
        add("tensor:take", Kind::Take, "take");
        add("nn:softmax_cross_entropy_labels", Kind::CrossEntropyLabels, "ce_labels_rows")
            .faultOperands = 0b11;
        add("nn:softmax_cross_entropy_labels_grad", Kind::CrossEntropyLabels, "ce_labels_grad")
            .faultOperands = 0b11;
        add("tensor:softmax", Kind::Softmax);
        add("tensor:softmax_grad", Kind::SoftmaxGradient, "softmax_grad");
        tensor(Kind::LayerNorm, {"layer_norm", "layer_norm_grad"});
        tensor(Kind::Fill, {"zeros_like", "ones_like"}, 1);
        tensor(Kind::MatmulGradient, {"matmul_grad_lhs", "matmul_grad_rhs"});
        add("nn:sgd", Kind::Sgd);
        add("nn:adam_zero_trees", Kind::AdamZeroTrees, {}, DType::F32, 0, 1);
        add("nn:adam_rates_step", Kind::AdamRatesStep);
        add("nn:adam_update_trees", Kind::AdamUpdateTrees);
        tensor(Kind::StaticQuery, {"shape", "numel"}, 1);
        add(core::uri::EqualsInt64, Kind::StaticIntegerEquality);
        tensor(Kind::CastLike, {"cast_like"}, 2);
        add("tensor:matmul", Kind::Matmul, "matmul");
        // A stated operation computes the base value and verifies the supplied extents.
        add("tensor:matmul_stated", Kind::Matmul, "matmul").statedExtents       = 2;
        add("tensor:add_stated", Kind::Binary, "add").statedExtents             = 2;
        add("tensor:mul_stated", Kind::Binary, "multiply").statedExtents        = 2;
        add("tensor:subtract_stated", Kind::Binary, "subtract").statedExtents   = 2;
        add("tensor:div_stated", Kind::Binary, "divide").statedExtents          = 2;
        add("tensor:sum_stated", Kind::WholeReduction, "sum_all").statedExtents = 1;
        add("tensor:full", Kind::ShapeFill, "full", DType::F32, 1);
        add("tensor:sum_to", Kind::SumTo, "sum_to");
        add("tensor:reshape", Kind::Reshape, "reshape");
        add("tensor:permute_inverse", Kind::InversePermutation);
        add("tensor:sum", Kind::WholeReduction, "sum_all");
        add("tensor:mean", Kind::WholeReduction, "mean_all");
        // The core view declaration takes the source, axis, start, end and step, and a bound the
        // source left out is null: the four words after the source are the view's parameters,
        // read at run time as values and never as the data the view cuts.
        add(camel::core::uri::SliceSub, Kind::CoreSlice, "reindex", DType::F32, 0b11110);
        add(camel::core::uri::ArrayToFloat, Kind::ArrayConversion);
        for (const std::string_view &uri :
             {camel::core::uri::ArrayToInt32,
              camel::core::uri::ArrayToInt64,
              camel::core::uri::ArrayToDouble,
              camel::core::uri::ArrayToBFloat16,
              camel::core::uri::ArrayToFloat16})
            add(uri, Kind::UnsupportedArrayConversion);
        add(camel::core::uri::IntToFloat, Kind::IntegerToDouble, "cast_i64_f64");
        add(camel::core::uri::FloatToDouble, Kind::FloatToDouble);
        add(camel::core::uri::DoubleToFloat, Kind::DoubleToFloat);
        add(camel::core::uri::AddDouble, Kind::ScalarArithmetic, "scalar_add", DType::F64);
        add(camel::core::uri::SubtractDouble, Kind::ScalarArithmetic, "scalar_sub", DType::F64);
        add(camel::core::uri::MultiplyDouble, Kind::ScalarArithmetic, "scalar_mul", DType::F64);
        add(camel::core::uri::DivideDouble, Kind::ScalarArithmetic, "scalar_div", DType::F64);
        add(camel::core::uri::NegateDouble, Kind::ScalarArithmetic, "scalar_neg", DType::F64);
        add("math:sqrt_d", Kind::ScalarArithmetic, "scalar_sqrt", DType::F64);
        add(camel::core::uri::AddFloat, Kind::ScalarArithmetic, "scalar_add");
        add(camel::core::uri::SubtractFloat, Kind::ScalarArithmetic, "scalar_sub");
        add(camel::core::uri::MultiplyFloat, Kind::ScalarArithmetic, "scalar_mul");
        add(camel::core::uri::DivideFloat, Kind::ScalarArithmetic, "scalar_div");
        add(camel::core::uri::NegateFloat, Kind::ScalarArithmetic, "scalar_neg");
        return table;
    }();
    const auto found = lowerings.find(oper);
    if (found != lowerings.end())
        return &found->second;

    auto &operators = core::OperatorTable::instance();
    if (operators.subscriptFormOf(oper) == camel::ops::SubscriptForm::Index) {
        static constexpr OperatorLowering shapeIndex{Kind::StaticShapeIndex, {}};
        return &shapeIndex;
    }
    const auto conversion = operators.conversionTypesOf(operators.uri(oper));
    if (!conversion || conversion->source != conversion->target)
        return nullptr;
    static constexpr OperatorLowering identities[] = {
        {Kind::ScalarIdentity, {}, DType::F32},
        {Kind::ScalarIdentity, {}, DType::F64},
        {Kind::ScalarIdentity, {}, DType::I64},
    };
    for (const auto &identity : identities)
        if (elementTypeOf(identity.scalarWidth) == conversion->source)
            return &identity;
    return nullptr;
}

bool allowsLibraryMatmul(const rt::GCGraph &graph, rt::gc_node_ref_t node) {
    const auto choice = core::attr::valueOf(graph.nodeAttrs(node), tensor::kernelAttrKey());
    if (choice != core::attr::kNoValue &&
        core::attr::value(choice).text == tensor::kCanonicalKernel)
        return false;
    const auto permissions =
        core::tag::effectivePermissions(graph, node, core::sem::NumericPolicy::relaxed());
    return (permissions & core::sem::kReassociate) != 0;
}

namespace {
bool supportsParameterLeaf(ty::Type *type, bool staticShape) {
    if (deviceScalarDType(type))
        return true;
    const auto facts = tensor::tensorFactsOf(type);
    return deviceArrayType(type) && (!staticShape || facts.isStaticShape()) &&
           (facts.dtype == ty::TypeCode::Float32 || facts.dtype == ty::TypeCode::Int64 ||
            facts.dtype == ty::TypeCode::Bool);
}
bool supportsParameter(ty::Type *type, bool staticShape) {
    if (!type || !ty::tree::isInternal(type))
        return supportsParameterLeaf(type, staticShape);
    const size_t count = *ty::tree::arity(type);
    if (count == 0)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (!supportsParameter(ty::tree::childType(type, i), staticShape))
            return false;
    return true;
}
} // namespace

bool supportsStaticParameter(ty::Type *type) { return supportsParameter(type, true); }
bool supportsRuntimeParameter(ty::Type *type) { return supportsParameter(type, false); }

namespace {
bool readsOnlyArrayType(const rt::GCGraph &graph, rt::gc_node_ref_t input) {
    if (input == graph.returnNodeRef() || input == graph.outputNodeRef())
        return false;
    bool used = false;
    for (auto reader : graph.view().successors(input, camel::graph::EdgeKind::Data)) {
        if (graph.node(reader)->kind != rt::GCNodeKind::Oper)
            return false;
        const auto *recipe = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(reader)->oper);
        if (!recipe)
            return false;
        const auto with = graph.withInputsOf(reader);
        if (std::ranges::find(with, input) != with.end())
            return false;
        const auto args = graph.normInputsOf(reader);
        for (size_t i = 0; i < args.size(); ++i) {
            if (args[i] != input)
                continue;
            used = true;
            if (i >= 64 || !(recipe->typeOnlyOperands & (uint64_t{1} << i)))
                return false;
        }
    }
    return used;
}

bool supportsSgdTree(ty::Type *type) {
    return supportsRuntimeParameter(type) && !ty::tree::firstRejectedLeaf(type, [](ty::Type *leaf) {
               return core::machineryTangentTypeOf(leaf) == nullptr ||
                      deviceScalarDType(leaf) == DType::F32 ||
                      deviceScalarDType(leaf) == DType::F64 ||
                      (deviceArrayType(leaf) &&
                       tensor::tensorFactsOf(leaf).dtype == ty::TypeCode::Float32);
           });
}

bool supportsAdamTree(ty::Type *type) {
    return supportsSgdTree(type) && !ty::tree::firstRejectedLeaf(type, [](ty::Type *leaf) {
               return deviceScalarDType(leaf) != DType::F64;
           });
}

bool optimizerTreeRecipe(LoweringKind kind) {
    return kind == LoweringKind::Sgd || kind == LoweringKind::AdamZeroTrees ||
           kind == LoweringKind::AdamUpdateTrees;
}

thread_local size_t extractions = 0;
struct IntegerArrayInput {
    std::optional<slot_t> hostSlot;
    std::shared_ptr<const DeviceValue> resident;
    size_t node   = SIZE_MAX;
    bool embedded = true;
    /// The host slot is a temporary this input owns, not a graph value it borrows. It is shared so
    /// that constructing and copying the input hands the temporary's one reference back once.
    std::shared_ptr<::Array> ownedHost;
};
struct TerminalLoop;
struct TerminalSequence;
struct Value {
    ty::Type *type = nullptr;
    std::optional<ConstArg> constant;
    // Borrowed only during extraction under NoCollectionScope. The core's
    // instantiator consumes the original static value; Program never retains it.
    std::optional<slot_t> staticSlot;
    // A host integer array may supply an attribute or a tensor. Either storage
    // class acquires a device input slot only when used as a tensor.
    std::shared_ptr<IntegerArrayInput> integerArrayInput;
    size_t tensor = SIZE_MAX;
    std::vector<Value> fields;
    // Borrowed function graph and captured values, used only while reading the graph.
    rt::GCGraph *function = nullptr;
    /// The graph owner the function value was made in: the base a by-name call inside it resolves
    /// in. A closure a Bind node makes has no function value yet and keeps this owner.
    std::shared_ptr<const rt::ResourceOwner> functionOwner;
    /// The function value a host slot loaded, when there is one: its graph and environment table
    /// are the base a by-name call inside it resolves in.
    const ::Function *functionValue = nullptr;
    bool loopElement = false; // Exact i64 body port, materialized only by an explicit conversion.
    bool invocationValue = false; // Data supplied as an ordinary argument, not an index constant.
    bool shapeMetadata   = false; // The integer list came from a declared shape query.
    // A loop that delivers only terminal answers carries its final state and round count instead
    // of the sequence. Its sequence components still read as values: a member read of one makes
    // the delivered sequence below, and the terminal operators consume that.
    std::shared_ptr<TerminalLoop> terminalLoop;
    std::shared_ptr<TerminalSequence> terminalSequence;
};
// The final state a terminal-read loop has after its last round, and the static number of rounds.
// A loop value with a collection is a tuple whose last components are the delivered sequences; the
// loop carries this instead of those arrays, and each delivered sequence is made from it when the
// member read names one.
struct TerminalLoop {
    Value finalState;
    Value initialState;
    std::optional<size_t> rounds;
    size_t stateCount      = 0;
    size_t collectionCount = 0;
    /// The last round's value of each collection slot, in slot order. The device loop carries
    /// the final state alone, so a slot has an answer only where its round value is the round's
    /// next state: a loop's sequence of a state is that state, and a loop of several states
    /// hands out their tuple, so the slot ends at the same leaves of the final state. A slot
    /// that collects any other value of the round has no answer here and the loop is refused.
    std::vector<Value> slotLast;
};
struct TerminalSequence {
    Value state;
    Value initialState;
    std::optional<size_t> rounds;
};
/// Whether the default a terminal sequence reader carries is the state the loop started from.
/// The empty reader then delivers that state through the loop's computed result, not through
/// the alias the caller wrote, so the value keeps the program's output and is still the same state.
bool sameTerminalState(const Value &left, const Value &right) {
    if (left.type != nullptr && right.type != nullptr && !left.type->equals(right.type))
        return false;
    if (left.tensor != SIZE_MAX || right.tensor != SIZE_MAX)
        return left.tensor == right.tensor;
    if (left.constant.has_value() != right.constant.has_value() ||
        (left.constant && *left.constant != *right.constant))
        return false;
    if (left.integerArrayInput || right.integerArrayInput)
        return left.integerArrayInput == right.integerArrayInput;
    if (left.fields.size() != right.fields.size())
        return false;
    for (size_t i = 0; i < left.fields.size(); ++i)
        if (!sameTerminalState(left.fields[i], right.fields[i]))
            return false;
    return true;
}
template <class Visit> void forEachValueLeaf(const Value &value, Visit &&visit) {
    if (value.type && ty::tree::isInternal(value.type)) {
        for (const auto &field : value.fields)
            forEachValueLeaf(field, visit);
    } else {
        visit(value);
    }
}

template <class Map> Value mapLoopLeaves(const Value &value, Map &map) {
    if (!value.type || !ty::tree::isInternal(value.type))
        return map(value);
    const auto count = ty::tree::arity(value.type).value();
    if (!count || count != value.fields.size())
        throw UnsupportedComputation("tiles loop needs a complete nonempty state tree");
    Value result{.type = value.type};
    result.fields.reserve(count);
    for (const auto &child : value.fields)
        result.fields.push_back(mapLoopLeaves(child, map));
    return result;
}

bool sameLoopTree(const Value &initial, const Value &next) {
    if (!initial.type || !next.type)
        return false;
    const bool aggregate = ty::tree::isInternal(initial.type);
    if (aggregate != ty::tree::isInternal(next.type))
        return false;
    if (!aggregate)
        return true;
    if (initial.type->code() != next.type->code() || initial.fields.size() != next.fields.size())
        return false;
    for (size_t i = 0; i < initial.fields.size(); ++i) {
        if (initial.type->code() == ty::TypeCode::Struct &&
            static_cast<const ty::StructType *>(initial.type)->fieldName(i) !=
                static_cast<const ty::StructType *>(next.type)->fieldName(i))
            return false;
        if (!sameLoopTree(initial.fields[i], next.fields[i]))
            return false;
    }
    return true;
}

/// The last round's value of one collection slot, read from the loop's final state:
/// `slotValue` is the round's value for the slot and `nextStates` are the round's next states,
/// in state order. A leaf of the slot that is a leaf of some next state is answered with the
/// same leaf of the final state (the sequence of a state ends where the state ends); a leaf the
/// round did not recompute (a constant) is its own last value; any other leaf has no answer in
/// the final state and gives `std::nullopt`.
std::optional<Value> finalSlotValue(
    const Value &finalState, const std::vector<Value> &nextStates, const Value &slotValue) {
    std::vector<const Value *> nextLeaves;
    for (const auto &next : nextStates)
        forEachValueLeaf(next, [&](const Value &leaf) { nextLeaves.push_back(&leaf); });
    std::vector<Value> finalLeaves;
    forEachValueLeaf(finalState, [&](const Value &leaf) { finalLeaves.push_back(leaf); });
    const auto mapLeaf = [&](const Value &leaf) -> std::optional<Value> {
        if (leaf.tensor != SIZE_MAX) {
            for (size_t i = 0; i < nextLeaves.size() && i < finalLeaves.size(); ++i)
                if (nextLeaves[i]->tensor == leaf.tensor && nextLeaves[i]->type != nullptr &&
                    leaf.type != nullptr && nextLeaves[i]->type->equals(leaf.type))
                    return finalLeaves[i];
            return std::nullopt;
        }
        if (leaf.constant || leaf.integerArrayInput)
            return leaf;
        return std::nullopt;
    };
    auto map = [&](auto &&self, const Value &value) -> std::optional<Value> {
        if (!value.type || !ty::tree::isInternal(value.type))
            return mapLeaf(value);
        if (ty::tree::arity(value.type).value_or(0) != value.fields.size())
            return std::nullopt;
        Value mapped{.type = value.type};
        mapped.fields.reserve(value.fields.size());
        for (const auto &field : value.fields) {
            auto at = self(self, field);
            if (!at)
                return std::nullopt;
            mapped.fields.push_back(std::move(*at));
        }
        return mapped;
    };
    return map(map, slotValue);
}

struct Frame {
    rt::GCGraph *graph;
    std::unordered_map<rt::gc_node_ref_t, Value> values;
    std::unordered_set<rt::gc_node_ref_t> visiting;
};

void checkArrayConversion(
    ty::Type *source, const tensor::TensorFacts &target, const std::string &uri,
    bool acceptsMask = false) {
    if (!deviceArrayType(source))
        throw UnsupportedComputation(
            "'" + uri + "' needs a tensor operand here",
            uri,
            UnsupportedComputation::Reason::Shape);
    const auto input = tensor::tensorFactsOf(source);
    const bool maskCast =
        acceptsMask && input.dtype == ty::TypeCode::Bool && target.dtype == ty::TypeCode::Float32;
    if (!maskCast && input.dtype && target.dtype && input.dtype != target.dtype)
        throw UnsupportedComputation(
            "element type conversion in '" + uri + "' is not supported",
            uri,
            UnsupportedComputation::Reason::Shape);
}

bool integerListParameter(const tensor::ops::OpDef *definition, size_t index) {
    return definition && index < definition->params.size() &&
           definition->params[index].kind == tensor::ops::ParamKind::IntArray;
}

/// A node attribute Tiles has no fate for is a choice the compiled kernel would not honour:
/// refuse it by name instead of running a program that means something else (the fate table,
/// camel/core/node_attrs.h, is the one place a key is classified for every consumer).
void checkAttributeFates(const rt::GCGraph &g, rt::gc_node_ref_t id) {
    namespace attr          = core::attr;
    const auto *node        = g.node(id);
    const std::string where = node && node->kind == rt::GCNodeKind::Oper
                                  ? std::format(
                                        "'{}' (node {})",
                                        g.nodeBodyAs<rt::GCOperBody>(id)->uri(),
                                        static_cast<uint64_t>(id))
                                  : std::format("node {}", static_cast<uint64_t>(id));
    for (const attr::Attr &a : attr::entries(g.nodeAttrs(id))) {
        // This fact is installed by Tiles itself and consumed by lowerOperator.
        // It is meaningful on the single internal rate-step operator only.
        if (a.key == attr::key(kAdamRatesGuardAttr) && a.value == attr::unit() && node &&
            node->kind == rt::GCNodeKind::Oper) {
            const auto *recipe = operatorLowering(g.nodeBodyAs<rt::GCOperBody>(id)->oper);
            if (recipe && recipe->kind == LoweringKind::AdamRatesStep)
                continue;
        }
        const std::string name(attr::keyName(a.key));
        const std::string value   = attr::fateValueText(a.value);
        const std::string spelled = value.empty() ? name : std::format("{}={}", name, value);
        const attr::FateRow *row  = attr::fateOf(name, value);
        if (row == nullptr) {
            throw UnsupportedComputation(
                std::format(
                    "attribute '{}' on {} is not classified: Tiles has no fate for it, so "
                    "compiling "
                    "would drop the choice; add it to the fate table (camel/core/node_attrs.h) for "
                    "the interpreter, the dumps, ONNX and Tiles",
                    spelled,
                    where));
        }
        if (row->tiles == attr::Fate::Refused) {
            throw UnsupportedComputation(
                std::format(
                    "attribute '{}' on {} cannot be honoured by Tiles: {}",
                    spelled,
                    where,
                    row->note));
        }
        if (row->tiles == attr::Fate::NotOnANode) {
            throw UnsupportedComputation(
                std::format(
                    "attribute '{}' on {} is a declaration fact, not a node attribute",
                    spelled,
                    where));
        }
    }
}

// The graph's operand types are the ones this call passes when they are the same type, which is
// not the same question as whether they are the same object: type equality is structural
// (camel/core/type/text.cpp), and a composite type is one object only while all of its
// components are interned (camel/core/type/intern.h), so a type can have several objects and
// still be one type. Both readers of a graph's operand types decide here, and the instance and
// the shape a graph fact holds depend on the types, never on which object each of them is.
static bool sameOperandTypes(
    const rt::GCGraph &graph, rt::gc_node_ref_t node, const std::vector<Value> &args) {
    const auto inputs = rt::kernelArgumentsOf(graph, node).norm;
    if (inputs.size() != args.size())
        return false;
    for (size_t i = 0; i < args.size(); ++i) {
        const ty::Type *graphType = graph.node(inputs[i])->dataType();
        if (graphType && graphType->equals(args[i].type))
            continue;
        // host() refines int[] to int[N] for tensor use. The static list of axes still
        // has the graph's value when this very DATA node supplied the attribute.
        const auto &list = args[i].integerArrayInput;
        if (!list || !list->hostSlot || graph.view().constantOf(inputs[i]) != list->hostSlot)
            return false;
        const auto oper = graph.nodeBodyAs<rt::GCOperBody>(node)->oper;
        if (!integerListParameter(tensor::ops::OpRegistry::instance().find(oper), i))
            return false;
    }
    return true;
}

class Compiler {
  public:
    Program program;
    camel::facts::Store &facts;
    /// The closure program of the function value the compiler was opened on: the graphs and
    /// tables the compile reads are the value's own closure, not its source program.
    camel::runtime::ProgramHold runtimeClosure_;
    /// The context whose rules the core answers with: a rule's signature names the nominal types
    /// the declarations of that context wrote, so the type a region's call gets is read from this
    /// context, never from the process's operator table. Null for a compiler that only binds
    /// arguments and asks no rule.
    std::shared_ptr<camel::core::context::Context> context_;
    /// The graph owner the compiler reads through; empty for a compiler that reads no graph.
    rt::ResourceOwner runtimeOwner_;
    Compiler(
        camel::facts::Store &store, const rt::ResourceOwner &graphs, const ::Function *function,
        const std::shared_ptr<camel::core::context::Context> &context)
        : facts(store), context_(context), runtimeOwner_(graphs) {
        if (function != nullptr && function->graph() != nullptr && context != nullptr) {
            const camel::runtime::Program *owner =
                context->programOfRuntimeGraphForFacts(*function->graph(), function->envTable());
            camel::runtime::ProgramHold ownerHold(*context, owner);
            runtimeClosure_ = camel::runtime::ProgramHold(*context, context->reserveProgram());
            runtimeClosure_->holdClosureOf(*function, ownerHold.get());
            runtimeClosure_->setContext(context->handle());
            runtimeOwner_ = rt::frozenResourceOwner(*runtimeClosure_);
        }
    }
    Compiler(
        camel::facts::Store &store, const rt::ResourceOwner &graphs,
        const std::shared_ptr<camel::core::context::Context> &context)
        : Compiler(store, graphs, nullptr, context) {}
    /// A compiler opened on a function value: the closure the value reaches is the base.
    Compiler(
        camel::facts::Store &store, const ::Function *function,
        const std::shared_ptr<camel::core::context::Context> &context)
        : Compiler(store, rt::ResourceOwner{}, function, context) {}

    bool readsGraphs() const { return runtimeOwner_.callee != nullptr; }
    std::unordered_set<rt::GCGraph *> active;
    std::unordered_set<::Function *> loadingFunctions;
    std::unordered_map<core::OperId, size_t> contracts;

    size_t contract(core::OperId id) {
        if (const auto found = contracts.find(id); found != contracts.end())
            return found->second;
        auto &table = core::OperatorTable::instance();
        Program::OperatorContract snapshot{.uri = std::string(table.uri(id))};
        if (const auto *semantics = table.semantics(id)) {
            const auto *recipe = operatorLowering(id);
            if (semantics->key.major != (recipe ? recipe->semanticMajor : 1))
                throw UnsupportedComputation(
                    "unsupported operator semantic version " + semantics->key.toString(),
                    snapshot.uri);
            snapshot.key         = semantics->key;
            snapshot.declaration = semantics;
        }
        const auto index = program.contracts.size();
        program.contracts.push_back(std::move(snapshot));
        contracts.emplace(id, index);
        return index;
    }

    size_t append(Node node) {
        if (program.nodes.size() >= 4096)
            throw std::runtime_error("tiles graph budget exceeded (4096 values)");
        elements(node.shape);
        program.nodes.push_back(std::move(node));
        return program.nodes.size() - 1;
    }

    /// A conversion's rule, shared by the CAST kind and the operator form the front end writes the
    /// same conversion as (`:op/cast`): a nominal struct annotation accepts an anonymous struct
    /// whose fields match by name (design principles 5.2) and the fields are reordered to it, an
    /// annotation of the same order is an identity, and a tensor target asserts the operand's
    /// shape -- converting a value to a type it already has is that value. Anything else would
    /// have to compute on elements this back end has no width for, and the two callers report that
    /// in their own terms (the kind as a fault, the operator as the shape refusal).
    bool converts(Value &out, ty::Type *target) {
        if (target->code() == ty::TypeCode::Struct && out.type->code() == ty::TypeCode::Struct &&
            target->assignableFrom(out.type)) {
            const auto *named   = static_cast<ty::StructType *>(target);
            const auto *unnamed = static_cast<ty::StructType *>(out.type);
            if (unnamed->size() != out.fields.size())
                throw std::runtime_error("struct cast field count mismatch");
            bool ordered = named->size() == unnamed->size();
            for (size_t i = 0; ordered && i < named->size(); ++i)
                ordered = named->fieldName(i) == unnamed->fieldName(i);
            if (!ordered) {
                std::vector<Value> fields;
                fields.reserve(named->size());
                for (size_t i = 0; i < named->size(); ++i) {
                    const auto at = unnamed->findField(named->fieldName(i));
                    if (!at)
                        throw std::runtime_error("struct cast field is missing");
                    fields.push_back(std::move(out.fields[*at]));
                }
                out.fields = std::move(fields);
            }
            out.type = target;
            return true;
        }
        return deviceArrayType(target) && (out.tensor != SIZE_MAX || out.integerArrayInput) &&
               target->assignableFrom(out.type);
    }

    size_t snapshotIntegers(const tensor::Array &array) {
        Node input{.op = "input", .shape = array.shapeVector(), .dtype = DType::I64};
        input.integerData.resize(elements(input.shape));
        if (!input.integerData.empty())
            std::memcpy(input.integerData.data(), array.rawData(), bytes(input));
        return append(std::move(input));
    }

    std::optional<ConstArg> integerList(const Value &value) {
        if (!value.integerArrayInput)
            return value.constant;
        if (!value.integerArrayInput->hostSlot)
            return std::nullopt;
        const auto slot   = *value.integerArrayInput->hostSlot;
        const auto *array = td::fromSlot<tensor::Array *>(slot);
        if (array->rank() != 1)
            return std::nullopt;
        return tensor::ops::constArgOf(slot, value.type);
    }

    std::optional<slot_t>
    staticArgument(const tensor::ops::OpDef *definition, size_t index, const Value &value) {
        if (!value.integerArrayInput)
            return value.staticSlot;
        if (!value.integerArrayInput->hostSlot || !integerListParameter(definition, index))
            return std::nullopt;
        const auto slot   = *value.integerArrayInput->hostSlot;
        const auto *array = td::fromSlot<tensor::Array *>(slot);
        return array->rank() == 1 ? std::optional(slot) : std::nullopt;
    }

    Value host(slot_t slot, ty::Type *type, bool runtimeInput = false, bool typeOnly = false) {
        if (type->code() == ty::TypeCode::Function) {
            auto *fn = td::fromSlot<::Function *>(slot);
            if (!fn || !fn->graph())
                throw std::runtime_error("missing function value");
            if (loadingFunctions.size() >= 64 || !loadingFunctions.insert(fn).second)
                throw std::runtime_error("cyclic or excessively deep captured function values");
            struct CaptureScope {
                std::unordered_set<::Function *> &active;
                ::Function *function;
                ~CaptureScope() { active.erase(function); }
            } captureScope{loadingFunctions, fn};
            Value value{.type = type, .function = fn->graph(), .functionValue = fn};
            if (auto *captures = fn->tuple()) {
                for (size_t i = 0; i < captures->size(); ++i) {
                    auto *fieldType  = fn->tupleType()->typeAt(i);
                    const auto field = captures->get<slot_t>(i);
                    value.fields.push_back(
                        field == NullSlot && ty::isGCTraced(fieldType->code())
                            ? Value{.type = fieldType}
                            : host(field, fieldType, true));
                }
            }
            return value;
        }
        if (const auto *device = asDeviceType(type)) {
            auto *wrapper = td::fromSlot<td::ForeignResourceObject *>(slot);
            auto resident = *wrapper->resourceAs<std::shared_ptr<DeviceValue>>();
            Node node{.op = "input", .shape = resident->shape};
            node.dtype      = resident->dtype;
            node.resident   = std::move(resident);
            const auto element   = elementTypeOf(node.dtype);
            const auto *hostType = device->hostType();
            const auto declared  = tensor::tensorFactsOf(hostType);
            if (declared.dtype && *declared.dtype != element)
                throw std::runtime_error("resident input element type changed");
            ty::Type *exact = deviceArrayType(hostType)
                                  ? tensor::ops::tensorOf(element, tensor::knownShape(node.shape))
                                  : ty::Type::create(element);
            if (node.dtype == DType::I64 && deviceArrayType(hostType))
                return residentIntegers(exact, std::move(node.resident));
            return {.type = exact, .tensor = append(std::move(node))};
        }
        if (type->code() == ty::TypeCode::Tuple || type->code() == ty::TypeCode::Struct) {
            Value value{.type = type};
            const bool tuple   = type->code() == ty::TypeCode::Tuple;
            const size_t count = tuple ? static_cast<ty::TupleType *>(type)->size()
                                       : static_cast<ty::StructType *>(type)->size();
            for (size_t i = 0; i < count; ++i) {
                auto *fieldType = tuple ? static_cast<ty::TupleType *>(type)->typeAt(i)
                                        : static_cast<ty::StructType *>(type)->typeAt(i);
                auto field      = slot == NullSlot ? NullSlot
                                  : tuple          ? td::fromSlot<::Tuple *>(slot)->get<slot_t>(i)
                                                   : td::fromSlot<::Struct *>(slot)->get<slot_t>(i);
                // FILL templates contain null placeholders. Unfilled leaves cannot
                // become tensor operands or outputs; the normal checks reject them.
                value.fields.push_back(
                    field == NullSlot && ty::isGCTraced(fieldType->code())
                        ? Value{.type = fieldType}
                        : host(field, fieldType, runtimeInput, typeOnly));
            }
            return value;
        }
        if (deviceArrayType(type)) {
            const auto *t = td::fromSlot<tensor::Array *>(slot);
            const auto dtype = t ? dtypeOfElementType(t->dtype()) : std::nullopt;
            if (typeOnly && t && dtype) {
                const auto exact =
                    tensor::ops::tensorOf(t->dtype(), tensor::knownShape(t->shapeVector()));
                return {
                    .type = exact,
                    .tensor =
                        append(Node{.op = "input", .shape = t->shapeVector(), .dtype = *dtype})};
            }
            if (t) {
                if (auto resident = borrowResidentBlock(*t)) {
                    auto *exact =
                        tensor::ops::tensorOf(t->dtype(), tensor::knownShape(resident->shape));
                    if (resident->dtype == DType::I64)
                        return residentIntegers(exact, std::move(resident));
                    return {
                        .type   = exact,
                        .tensor = append(
                            Node{
                                .op       = "input",
                                .shape    = resident->shape,
                                .dtype    = resident->dtype,
                                .resident = std::move(resident)})};
                }
            }
            if (t && t->dtype() == ty::TypeCode::Int32) {
                auto array = tensor::ops::constArgOf(slot, type);
                if (array)
                    return {.type = type, .constant = std::move(array), .staticSlot = slot};
            }
            if (!dtype)
                throw UnsupportedComputation(
                    "tiles requires a tensor of an element type the device knows",
                    {},
                    UnsupportedComputation::Reason::Shape);
            auto *exact = tensor::ops::tensorOf(t->dtype(), tensor::knownShape(t->shapeVector()));
            if (*dtype == DType::I64)
                return {
                    .type              = exact,
                    .integerArrayInput = std::make_shared<IntegerArrayInput>(
                        IntegerArrayInput{.hostSlot = slot, .embedded = !runtimeInput})};
            // The host copy holds each element's value, widened exactly: bf16 and f16 widen to f32
            // without losing a bit, which is why a narrow constant can sit beside f32 ones here.
            // The bytes the device reads are `bytes(node)` of `node.dtype`; they are built from
            // this copy by rounding once, at the one place that turns a node into storage, so the
            // widening here is not a second rounding.
            Node node{.op = "input", .shape = t->shapeVector(), .dtype = *dtype};
            const size_t n = elements(node.shape);
            if (*dtype == DType::Bool) {
                node.boolData.resize(n);
                if (n)
                    std::memcpy(node.boolData.data(), t->rawData(), bytes(node));
                return {.type = exact, .tensor = append(std::move(node))};
            }
            if (n) {
                node.data.resize(n);
                if (*dtype == DType::F32) {
                    std::memcpy(node.data.data(), t->dataAs<float>(), bytes(node));
                } else {
                    for (size_t i = 0; i < n; ++i)
                        node.data[i] = static_cast<float>(t->getAsDouble(i));
                }
            }
            return {.type = exact, .tensor = append(std::move(node))};
        }
        if (runtimeInput && type->code() == ty::TypeCode::Float64) {
            Node node{.op = "input", .shape = {}};
            node.dtype      = DType::F64;
            node.scalarBits = std::bit_cast<uint64_t>(td::fromSlot<double>(slot));
            return {.type = type, .tensor = append(std::move(node))};
        }
        if (runtimeInput && type->code() == ty::TypeCode::Float32) {
            // A captured f32 scalar is the rank-0 f32 value the tensor path already carries, so it
            // needs no scalar kind of its own: one float in the input's payload (7.3).
            Node node{.op = "input", .shape = {}};
            node.data = {td::fromSlot<float>(slot)};
            return {.type = type, .tensor = append(std::move(node))};
        }
        auto constant = tensor::ops::constArgOf(slot, type);
        if (!constant)
            throw UnsupportedComputation("unsupported captured/static value: " + type->toString());
        if (runtimeInput && type->code() == ty::TypeCode::Int64) {
            Node node{
                .op          = "input",
                .integerData = {std::get<int64_t>(*constant)},
                .dtype       = DType::I64};
            return {
                .type       = type,
                .constant   = std::move(constant),
                .staticSlot = slot,
                .tensor     = append(std::move(node))};
        }
        return {.type = type, .constant = std::move(constant), .staticSlot = slot};
    }

    int64_t integer(const Value &v) {
        if (!v.constant || !std::holds_alternative<int64_t>(*v.constant))
            throw std::runtime_error(
                "an integer attribute must be known when specializing the graph");
        return std::get<int64_t>(*v.constant);
    }

    // A synthesized shape/permutation is a host-only specialization attribute.
    // The core instantiator reads its temporary slot under extraction's no-GC scope;
    // neither the slot nor the array escapes into the owned Program.
    Value integerArray(const std::vector<int64_t> &values) {
        auto *array = ::Array::createAt(
            std::source_location::current(),
            tensor::ops::resultAllocator(),
            ty::ArrayType::create(ty::Type::Int64()),
            values.size());
        for (size_t i = 0; i < values.size(); ++i)
            array->set<td::Int64>(i, values[i]);
        const auto slot = td::toSlot<::Array *>(array);
        return {
            .type = tensor::ops::tensorOf(
                ty::TypeCode::Int64,
                tensor::knownShape({static_cast<int64_t>(values.size())})),
            .integerArrayInput = std::make_shared<IntegerArrayInput>(IntegerArrayInput{
                .hostSlot = slot,
                .ownedHost =
                    std::shared_ptr<::Array>(array, [](::Array *held) { held->releaseCount(); })})};
    }
    static Value residentIntegers(ty::Type *type, std::shared_ptr<const DeviceValue> resident) {
        return {
            .type              = type,
            .integerArrayInput = std::make_shared<IntegerArrayInput>(
                IntegerArrayInput{.resident = std::move(resident), .embedded = false})};
    }
    size_t tensorValue(const Value &v) {
        if (v.tensor != SIZE_MAX) {
            if (program.nodes[v.tensor].dtype == DType::F64)
                return append(Node{.op = "cast_f32", .shape = {}, .inputs = {v.tensor}});
            return v.tensor;
        }
        if (v.integerArrayInput) {
            auto &input = *v.integerArrayInput;
            if (input.node == SIZE_MAX) {
                if (input.resident) {
                    input.node = append(
                        Node{
                            .op       = "input",
                            .shape    = input.resident->shape,
                            .dtype    = DType::I64,
                            .resident = input.resident});
                } else {
                    input.node = snapshotIntegers(*td::fromSlot<tensor::Array *>(*input.hostSlot));
                }
            }
            return input.node;
        }
        if (!v.constant)
            throw std::runtime_error("expected a tensor or numeric constant");
        if (v.type && v.type->code() == ty::TypeCode::Float32)
            return append(constantNode(v));
        double x;
        if (auto p = std::get_if<double>(&*v.constant))
            x = *p;
        else if (auto p = std::get_if<int64_t>(&*v.constant))
            x = static_cast<double>(*p);
        else
            throw std::runtime_error("expected a tensor or numeric constant");
        return append(Node{.op = "input", .shape = {}, .data = {static_cast<float>(x)}});
    }

    size_t comparisonValue(const Value &value, DType width, const std::string &uri) {
        const auto facts      = tensor::tensorFactsOf(value.type);
        const auto f32Literal = [&](float scalar) {
            return append(
                Node{.op = "literal_f32", .attributes = {std::bit_cast<uint32_t>(scalar)}});
        };
        const bool isScalarConstant = value.tensor == SIZE_MAX && !value.invocationValue &&
                                      !deviceArrayType(value.type) && value.constant.has_value();
        if (facts.dtype == elementTypeOf(width)) {
            if (width == DType::I64 && value.tensor == SIZE_MAX && !value.integerArrayInput &&
                value.constant && std::holds_alternative<int64_t>(*value.constant))
                return append(constantNode(value));
            if (width == DType::F32 && isScalarConstant) {
                if (value.staticSlot)
                    return f32Literal(td::fromSlot<float>(*value.staticSlot));
                if (const auto *number = std::get_if<double>(&*value.constant))
                    return f32Literal(static_cast<float>(*number));
            }
            return tensorValue(value);
        }
        if (width == DType::F32 && isScalarConstant) {
            if (const auto *number = std::get_if<double>(&*value.constant)) {
                const auto f32 = static_cast<float>(*number);
                if (static_cast<double>(f32) == *number)
                    return f32Literal(f32);
            } else if (const auto *integer = std::get_if<int64_t>(&*value.constant)) {
                const auto f32 = static_cast<float>(*integer);
                if (f32 < 0x1p63f && static_cast<int64_t>(f32) == *integer)
                    return f32Literal(f32);
            }
        }
        throw UnsupportedComputation(
            "comparison needs operands of one supported element type or a representable constant",
            uri,
            UnsupportedComputation::Reason::Shape);
    }

    Value call(
        rt::GCGraph *g, const std::vector<Value> &with, const std::vector<Value> &norm,
        const std::vector<Value> &captures = {},
        const rt::ResourceOwner &home      = rt::ResourceOwner{}) {
        // The graphs `g` calls are named in the program it is of.
        struct HomeScope {
            rt::ResourceOwner &current;
            rt::ResourceOwner saved;
            ~HomeScope() { current = std::move(saved); }
        } homeScope{runtimeOwner_, runtimeOwner_};
        if (home.callee)
            runtimeOwner_ = home;
        if (!g || active.contains(g) || active.size() >= 64)
            throw UnsupportedComputation(
                "recursive or excessively deep calls are not supported by tiles yet");
        if (with.size() != g->withPorts().size() || norm.size() != g->normPorts().size() ||
            captures.size() != g->closureNodes().size())
            throw std::runtime_error("unbound function context or argument count mismatch");
        auto *ft = g->funcType();
        for (size_t i = 0; i < ft->withTypesCount(); ++i)
            if (ft->withIsVarAt(i))
                throw std::runtime_error("mutable context is not supported by tiles");
        for (size_t i = 0; i < ft->normTypesCount(); ++i)
            if (ft->normIsVarAt(i))
                throw std::runtime_error("mutable arguments are not supported by tiles");
        active.insert(g);
        Frame f{.graph = g};
        for (size_t i = 0; i < with.size(); ++i)
            f.values.emplace(g->withPorts()[i], with[i]);
        for (size_t i = 0; i < norm.size(); ++i)
            f.values.emplace(g->normPorts()[i], norm[i]);
        for (size_t i = 0; i < captures.size(); ++i)
            f.values.emplace(g->closureNodes()[i], captures[i]);
        // Visit control dependencies too: an unused println in a sync body must not disappear.
        if (g->exitNodeRef() != rt::kInvalidNodeRef)
            eval(f, g->exitNodeRef());
        auto value = eval(f, camel::runtime::resolveRuntimeTailValueRef(g));
        active.erase(g);
        return value;
    }
    /// A call through a function value: the graph and the table its by-name callees resolve in
    /// are the closure the value reaches, opened for the length of this call.
    Value call(
        rt::GCGraph *g, const std::vector<Value> &with, const std::vector<Value> &norm,
        const std::vector<Value> &captures, const ::Function *home) {
        if (home == nullptr) {
            return call(g, with, norm, captures, rt::ResourceOwner{});
        }
        if (context_ == nullptr) {
            throw std::runtime_error("tiles: a function value call needs its closure context");
        }
        const auto &context = context_;
        camel::runtime::GraphDraftGroup closure(
            context,
            home,
            home->graph() != nullptr
                ? context->programOfRuntimeGraphForFacts(*home->graph(), home->envTable())
                : nullptr);
        return call(g, with, norm, captures, rt::frozenResourceOwner(*closure.program()));
    }

    Value placeholder(ty::Type *type) {
        Node node{.op = "input"};
        const auto dtype = dtypeOfElementType(type->code());
        if (dtype && !isFloating(*dtype) && *dtype != DType::I64)
            throw UnsupportedComputation("loop values require a scalar of a known element type");
        if (type->code() == ty::TypeCode::Float64)
            node.dtype = DType::F64;
        else {
            const tensor::TensorFacts facts = tensor::tensorFactsOf(type);
            const auto element = facts.dtype ? dtypeOfElementType(*facts.dtype) : std::nullopt;
            if (!element || !facts.isStaticShape())
                throw UnsupportedComputation(
                    "loop values require f64 scalars or static tensors of a known element type");
            node.shape = tensor::extentsOf(*facts.shape);
            node.dtype = *element;
        }
        return {.type = type, .tensor = append(std::move(node))};
    }
    Value parameterPlaceholder(ty::Type *type) {
        if (type && ty::tree::isInternal(type)) {
            Value aggregate{.type = type};
            const auto count = *ty::tree::arity(type);
            aggregate.fields.reserve(count);
            for (size_t i = 0; i < count; ++i)
                aggregate.fields.push_back(parameterPlaceholder(ty::tree::childType(type, i)));
            return aggregate;
        }
        if (!supportsParameterLeaf(type, true))
            throw UnsupportedComputation(
                "type-only compilation requires a supported scalar or a static tensor shape",
                {},
                UnsupportedComputation::Reason::Shape);
        auto value            = placeholder(type);
        value.invocationValue = true;
        return value;
    }

    size_t materialize(const Value &value, const char *what) {
        if (value.tensor != SIZE_MAX)
            return value.tensor;
        if (value.integerArrayInput)
            return tensorValue(value);
        if (value.constant && std::holds_alternative<double>(*value.constant))
            return append(constantNode(value));
        throw UnsupportedComputation(
            std::string(what) + " must be a tensor or scalar value (" +
            (value.type != nullptr ? value.type->toString() : std::string("unknown")) + ")");
    }
    /// A constant answer stands for a value of the element type it was written with (7.3): an f32
    /// scalar is the rank-0 f32 input the tensor path carries, an f64 one the scalar domain's
    /// `constant64`, whose attributes hold the exact bit pattern.
    Node constantNode(const Value &value) const {
        if (value.type && value.type->code() == ty::TypeCode::Int64)
            return Node{
                .op          = "input",
                .integerData = {std::get<int64_t>(*value.constant)},
                .dtype       = DType::I64};
        const double number = std::get<double>(*value.constant);
        if (value.type && value.type->code() == ty::TypeCode::Float32) {
            const float scalar = value.staticSlot ? td::fromSlot<float>(*value.staticSlot)
                                                  : static_cast<float>(number);
            return Node{.op = "input", .shape = {}, .data = {scalar}};
        }
        return Node{
            .op         = "constant64",
            .shape      = {},
            .attributes = {std::bit_cast<int64_t>(number)},
            .dtype      = DType::F64};
    }
    struct CountedWhileGraph {
        size_t counter;
        rt::gc_node_ref_t limit, increment;
    };
    static std::optional<CountedWhileGraph>
    countedWhileOf(const rt::GCGraph &graph, const rt::LoopView &view) {
        if (view.kind() != core::LoopKind::While || view.stateCount() < 2)
            return std::nullopt;
        const auto &table     = core::OperatorTable::instance();
        const auto operandsOf = [&](rt::gc_node_ref_t ref, std::string_view uri) {
            const auto *node = graph.node(ref);
            if (!node || node->kind != rt::GCNodeKind::Oper ||
                graph.nodeBodyAs<rt::GCOperBody>(ref)->oper != table.lookup(uri) ||
                !graph.withInputsOf(ref).empty())
                return std::span<const rt::gc_node_ref_t>{};
            return graph.normInputsOf(ref);
        };
        const auto compare = operandsOf(view.condResult(), core::uri::LessThanInt64);
        if (compare.size() != 2 || graph.node(compare[1])->dataType() != ty::Type::Int64())
            return std::nullopt;
        const auto captures = view.externalInputs(false);
        if (std::ranges::find(captures, compare[1]) == captures.end())
            return std::nullopt;
        const auto next = transforms::fillPayloadOf(graph, view.nextState());
        if (!next || next->fillKind != rt::GCFillKind::Tuple ||
            next->size() != view.stateCount() + view.collectionCount())
            return std::nullopt;
        if (std::ranges::any_of(view.regionNodes(), [&](rt::gc_node_ref_t inner) {
                return placementOf(graph.view(), inner).fact == "host" ||
                       !graph.view().predecessors(inner, camel::graph::EdgeKind::Wait).empty();
            }))
            return std::nullopt;
        size_t counter = SIZE_MAX;
        for (size_t i = 0; i < view.stateCount(); ++i) {
            auto *type = view.stateType(i);
            if (view.condStateParam(i) == compare[0] && type == ty::Type::Int64()) {
                counter = i;
                continue;
            }
            const auto facts = tensor::tensorFactsOf(type);
            if (!deviceArrayType(type) || facts.dtype != ty::TypeCode::Float32 ||
                !facts.isStaticShape())
                return std::nullopt;
            const auto shape = tensor::extentsOf(*facts.shape);
            if (shape.empty() || !elements(shape))
                return std::nullopt;
        }
        if (counter == SIZE_MAX)
            return std::nullopt;
        for (size_t i = 0; i < next->size(); ++i) {
            if (next->slotOf(i) != static_cast<rt::gc_slot_idx_t>(counter))
                continue;
            const auto increment = operandsOf(next->values[i], core::uri::AddInt64);
            if (increment.size() != 2 || increment[0] != view.bodyStateParam(counter) ||
                graph.node(increment[1])->dataType() != ty::Type::Int64() ||
                graph.view().constantOf(increment[1]) != td::toSlot(int64_t{1}))
                return std::nullopt;
            checkAttributeFates(graph, view.condResult());
            checkAttributeFates(graph, next->values[i]);
            return CountedWhileGraph{counter, compare[1], next->values[i]};
        }
        return std::nullopt;
    }
    Value loop(Frame &frame, rt::gc_node_ref_t id) {
        const rt::LoopView view(*frame.graph, id);
        // The body's effects are the `core.regionEffects` fact at the loop that owns the region: a
        // region is not an anchor of its own, and this must not compute a copy of the answer.
        const rt::fact::RegionEffects regions = rt::fact::regionEffectsOf(facts, *frame.graph, id);
        // A loop that captures its rounds into a collection array can be carried by its final
        // state alone when every read of that array is a terminal reader. Ask the core's reader
        // question (it walks the sequence uses, including last_or's function graph) rather than
        // matching operator or function names here; the loop compiler only carries the states.
        const bool hasCollections = view.collectionCount() != 0;
        std::uint8_t asked        = 0;
        bool terminalCollection   = false;
        if (hasCollections && view.valueType() != nullptr &&
            view.valueType()->code() == ty::TypeCode::Tuple) {
            rt::terminal_readers_detail::SequenceFactReader reader(frame.graph, nullptr, &facts);
            const auto calleeOf = [&](const rt::GCGraph &at,
                                      rt::gc_node_ref_t node) -> const rt::GCGraph * {
                return runtimeOwner_.callee
                           ? dynamic_cast<const rt::GCGraph *>(runtimeOwner_.callee(at, node))
                           : nullptr;
            };
            terminalCollection = rt::terminal_readers_detail::loopDeliveredSequenceIsTerminalWith(
                *frame.graph,
                calleeOf,
                reader,
                id);
            if (terminalCollection)
                (void)rt::terminal_readers_detail::loopDeliveredSequenceIsReadWith(
                    *frame.graph,
                    calleeOf,
                    reader,
                    id,
                    rt::terminal_readers_detail::kEverySequenceQuestion,
                    true,
                    &asked);
        }
        const auto counted = countedWhileOf(*frame.graph, view);
        // A loop with an `if` filter runs its body only on the rounds the filter keeps and hands
        // out nothing for the others: its sequence is those rounds, while the recurrence here
        // runs every round of its domain and hands out one value a round. A filtered loop stays
        // on the host, where its count, emptiness and last follow the rounds it kept.
        const rt::ControlRegions controlRegions(*frame.graph);
        if (controlRegions.loopFilterOf(id) != 0)
            throw UnsupportedComputation(
                "tiles requires a pure static For loop without an if filter");
        if ((view.kind() != core::LoopKind::For && !counted) || view.stateCount() == 0 ||
            (hasCollections && !terminalCollection) || !regions.body.pure() ||
            (counted && !regions.cond.pure()))
            throw UnsupportedComputation("tiles requires a pure static For loop");
        // The body is a region of the graph that has the node.
        auto *body = frame.graph;
        auto region    = std::make_shared<LoopRegion>();
        if (!counted) {
            const camel::facts::Anchor anchors[]{
                {frame.graph, static_cast<camel::facts::NodeId>(id)},
                {body, static_cast<camel::facts::NodeId>(*view.bodyElementParam())}};
            const auto domain = facts.obtain<rt::fact::LoopDomain>(
                camel::facts::loopDomainKind(),
                std::span<const camel::facts::Anchor>(anchors));
            const bool bodyElementIsInt =
                body->node(*view.bodyElementParam())->dataType()->code() == ty::TypeCode::Int64;
            auto values = integerList(eval(frame, *view.iterable()));
            if (!values || !std::holds_alternative<std::vector<int64_t>>(*values)) {
                if (!domain || !domain->extent || *domain->extent < 0 || !bodyElementIsInt)
                    throw UnsupportedComputation("tiles loop requires a static int[] domain");
                throw UnsupportedComputation("tiles loop requires exact static int[] values");
            }
            // A loop inside a callee (fold over a supplied array) has no LoopDomain fact because
            // its iterable is a port there; the caller's exact array still gives its rounds.
            if (!bodyElementIsInt || (domain && domain->extent && *domain->extent < 0))
                throw UnsupportedComputation("tiles loop requires a static int[] domain");
            region->domain = std::get<std::vector<int64_t>>(std::move(*values));
            if (domain && domain->extent &&
                region->domain.size() != static_cast<size_t>(*domain->extent))
                throw std::runtime_error("core loop domain disagrees with static array");
        }
        Compiler nested(facts, runtimeOwner_, context_);
        nested.active = active;
        std::vector<Value> initials, states, captures;
        std::vector<size_t> inputs;
        const auto bind = [&](const Value &tree, std::vector<size_t> &ports) {
            auto bindLeaf = [&](const Value &value) {
                const bool integerConstant = counted && value.type == ty::Type::Int64() &&
                                             value.tensor == SIZE_MAX && value.constant &&
                                             std::holds_alternative<int64_t>(*value.constant);
                inputs.push_back(
                    integerConstant ? append(constantNode(value))
                                    : materialize(value, "loop state or capture"));
                auto parameter = nested.placeholder(value.type);
                ports.push_back(parameter.tensor);
                return parameter;
            };
            return mapLoopLeaves(tree, bindLeaf);
        };
        for (size_t i = 0; i < view.stateCount(); ++i) {
            auto initial = eval(frame, view.initialState(i));
            states.push_back(bind(initial, region->stateInputs));
            initials.push_back(std::move(initial));
        }
        // Only values read from outside the regions are captured; a constant is lowered in place
        // by eval() (a DATA node, or a node whose value is known at build time), so a constant
        // (a tensor literal, a tuple FILL template, the round counter's initial value) is not a
        // capture (a constant is not a capture).
        const std::vector<rt::gc_node_ref_t> outerRefs = view.externalInputs(false);
        // A function value a loop body calls is compiled through, not carried by the device
        // loop: the values it captured become the loop's inputs. Its function value itself stays
        // in the activation frame so the nested compiler resolves the call.
        const auto rebind = [&](auto &&self, const Value &captured) -> Value {
            if (captured.type && captured.type->code() == ty::TypeCode::Function) {
                Value rebound = captured;
                rebound.fields.clear();
                for (const auto &field : captured.fields)
                    rebound.fields.push_back(self(self, field));
                return rebound;
            }
            if (captured.type && ty::tree::isInternal(captured.type)) {
                Value rebound{.type = captured.type};
                for (const auto &field : captured.fields)
                    rebound.fields.push_back(self(self, field));
                return rebound;
            }
            return bind(captured, region->captureInputs);
        };
        for (auto ref : outerRefs) {
            const auto outer = eval(frame, ref);
            if (counted && counted->limit == ref)
                region->countedWhile =
                    LoopRegion::CountedWhile{counted->counter, region->captureInputs.size()};
            captures.push_back(rebind(rebind, outer));
        }
        // The device recurrence reads only the state tree, so the delivered sequence is its final
        // state. Answer last/last_or/count/empty from the static round count and that state; a
        // `last` needs a round to take and is answered only when the count is known and at least
        // one, while last_or's default and the count can answer a loop that made no round.
        std::optional<size_t> rounds;
        if (terminalCollection) {
            if (!counted) {
                rounds = region->domain.size();
            } else {
                const auto &start = initials[counted->counter];
                const auto limit  = eval(frame, counted->limit);
                if (start.constant && limit.constant &&
                    std::holds_alternative<int64_t>(*start.constant) &&
                    std::holds_alternative<int64_t>(*limit.constant)) {
                    const auto first = std::get<int64_t>(*start.constant);
                    const auto bound = std::get<int64_t>(*limit.constant);
                    rounds           = bound > first ? static_cast<size_t>(bound - first) : 0;
                }
            }
            if (!rounds || ((asked & rt::terminal_readers_detail::sequenceQuestion(
                                         core::SequenceUse::Last)) != 0 &&
                            *rounds == 0))
                throw UnsupportedComputation("tiles requires a pure static For loop");
        }
        // One activation is lowered once. The device loop carries the recurrence;
        // Compiler::call is never repeated according to the domain's trip count.
        Frame activation{.graph = body};
        if (const auto element = view.bodyElementParam())
            activation.values.emplace(
                *element,
                Value{.type = body->node(*element)->dataType(), .loopElement = true});
        if (counted)
            activation.values.emplace(counted->increment, states[counted->counter]);
        for (size_t i = 0; i < states.size(); ++i)
            activation.values.emplace(view.bodyStateParam(i), states[i]);
        for (size_t c = 0; c < captures.size(); ++c)
            activation.values.emplace(outerRefs[c], captures[c]);
        // Visit the statements of the body too: an unused println in a sync body must not
        // disappear.
        nested.eval(activation, view.bodyResult());
        const auto result = nested.eval(activation, view.nextState());
        std::vector<Value> nextStates;
        if (terminalCollection) {
            // The body result is the state tree followed by the collection values the loop no
            // longer carries. Only the state fields become next states.
            const size_t expected = states.size() + view.collectionCount();
            if (!ty::tree::isInternal(result.type) || result.fields.size() != expected)
                throw UnsupportedComputation("loop next-state tuple arity mismatch");
            nextStates.assign(
                result.fields.begin(),
                result.fields.begin() + static_cast<std::ptrdiff_t>(states.size()));
        } else if (states.size() == 1) {
            nextStates.push_back(result);
        } else {
            if (result.fields.size() != states.size())
                throw UnsupportedComputation("loop next-state tuple arity mismatch");
            nextStates = result.fields;
        }
        for (size_t i = 0; i < states.size(); ++i) {
            const auto &next = nextStates[i];
            if (!sameLoopTree(states[i], next))
                throw UnsupportedComputation("tiles loop next state must preserve the state tree");
            forEachValueLeaf(next, [&](const Value &value) {
                region->nextStates.push_back(nested.materialize(value, "loop next state"));
            });
        }
        region->body         = std::move(nested.program);
        region->body.outputs = region->nextStates;
        const size_t firstArray = counted && counted->counter == 0 ? 1 : 0;
        const auto &source      = program.nodes[inputs[firstArray]];
        Node node{
            .op     = "loop",
            .shape  = source.shape,
            .inputs = std::move(inputs),
            .dtype  = source.dtype};
        for (auto input : node.inputs) {
            if (node.results.size() == region->stateInputs.size())
                break;
            const auto &value = program.nodes[input];
            const bool counter = counted && counted->counter == node.results.size();
            if (!counter && (value.shape != node.shape || value.dtype != node.dtype))
                throw UnsupportedComputation(
                    "tiles loop states require identical lane domains and dtypes");
            node.results.push_back({value.shape, value.dtype});
        }
        node.loop = std::move(region);
        if (counted) {
            const auto &control = node.loop->countedWhile.value();
            const auto counter  = node.loop->stateInputs.at(control.counterState);
            const auto limit    = node.loop->captureInputs.at(control.limitCapture);
            for (size_t n = 0; n < node.loop->body.nodes.size(); ++n) {
                const auto &value = node.loop->body.nodes[n];
                if ((value.dtype == DType::I64 && n != counter && n != limit) ||
                    std::ranges::find(value.inputs, counter) != value.inputs.end() ||
                    std::ranges::find(value.inputs, limit) != value.inputs.end())
                    throw UnsupportedComputation(
                        "tiles counted while requires tensor updates independent of the counter "
                        "and bound");
            }
        }
        // A legal graph outside the subset the initial lanes handle remains a CPU region.
        // Structural/contract validation below still reports actual malformed IR.
        for (const auto &value : node.loop->body.nodes) {
            const auto &op       = value.op;
            const bool supported = op == "input" || op == "constant64" || op == "loop_index_f64" ||
                                   op == "cast_f32" || op == "cast_f64" || op == "scalar_add" ||
                                   op == "scalar_sub" || op == "scalar_mul" || op == "scalar_div" ||
                                   op == "scalar_neg" || elementwise(op);
            if (!supported || value.loop || (counted && op == "scalar_div") ||
                (!value.shape.empty() && value.shape != node.shape) ||
                (elementwise(op) && !kernel::canonicalPointwise(node.loop->body, value)) ||
                (op == "input" && !value.data.empty() && !value.shape.empty()))
                throw UnsupportedComputation(
                    "tiles loop body is not a supported lane-local recurrence");
            // Scalar expressions still execute when a tensor has no elements. Without a
            // lane to report their fault, keep this recurrence on the CPU instead.
            if (op == "scalar_div" && !node.loop->domain.empty() && elements(node.shape) == 0)
                throw UnsupportedComputation("tiles loop needs a lane to preserve scalar faults");
        }
        kernel::validateLoopRegion(program, node);
        const auto producer = append(std::move(node));
        Value output{.type = terminalCollection ? view.collectionElemType(0) : view.valueType()};
        size_t slot  = 0;
        auto project = [&](const Value &value) {
            const auto type = program.nodes[producer].results[slot];
            return Value{
                .type   = value.type,
                .tensor = append(
                    Node{
                        .op         = "result",
                        .shape      = type.shape,
                        .inputs     = {producer},
                        .attributes = {static_cast<int64_t>(slot++)},
                        .dtype      = type.dtype})};
        };
        Value finalState;
        if (initials.size() == 1) {
            finalState = mapLoopLeaves(initials.front(), project);
        } else {
            // A loop's states are a tuple: the declared ones, then the vars its body writes.
            // The hole of the loop value is their row, not the element type of a collection.
            std::vector<ty::Type *> stateTypes;
            stateTypes.reserve(initials.size());
            for (size_t i = 0; i < initials.size(); ++i)
                stateTypes.push_back(view.stateType(i));
            finalState.type = ty::TupleType::create(std::move(stateTypes));
            for (const auto &initial : initials)
                finalState.fields.push_back(mapLoopLeaves(initial, project));
        }
        if (terminalCollection) {
            Value initialState;
            if (initials.size() == 1) {
                initialState = initials.front();
            } else {
                initialState.type   = finalState.type;
                initialState.fields = initials;
            }
            // The sequence a slot hands out is the state the round leaves: the last round's
            // value of the slot is read from the final state, and a slot that collects a value
            // of the round that is no state's next value stays on the host under its name.
            std::vector<Value> slotLast;
            slotLast.reserve(view.collectionCount());
            for (size_t c = 0; c < view.collectionCount(); ++c) {
                auto last =
                    finalSlotValue(finalState, nextStates, result.fields.at(states.size() + c));
                if (!last)
                    throw UnsupportedComputation(
                        "tiles terminal loop collects a value that is not its next state");
                slotLast.push_back(std::move(*last));
            }
            auto delivered             = std::make_shared<TerminalLoop>();
            delivered->finalState      = std::move(finalState);
            delivered->initialState    = std::move(initialState);
            delivered->rounds          = rounds;
            delivered->stateCount      = view.stateCount();
            delivered->collectionCount = view.collectionCount();
            delivered->slotLast        = std::move(slotLast);
            Value loopValue{.type = view.valueType()};
            loopValue.terminalLoop = std::move(delivered);
            return loopValue;
        }
        return finalState;
    }

    Value eval(Frame &f, rt::gc_node_ref_t id) {
        if (auto it = f.values.find(id); it != f.values.end())
            return it->second;
        if (!f.graph->containsNodeRef(id) || !f.visiting.insert(id).second)
            throw std::runtime_error("invalid or cyclic graph dependency");
        auto *g          = f.graph;
        const auto *node = g->node(id);
        try {
            checkAttributeFates(*g, id);
            // Sync waits keep their predecessors live, including an unused effect in a sync body.
            for (auto dep : g->view().predecessors(id, camel::graph::EdgeKind::Wait))
                eval(f, dep);
            Value out;
            const auto ins = g->normInputsOf(id);
            switch (node->kind) {
            case rt::GCNodeKind::Loop:
                out = loop(f, id);
                break;
            case rt::GCNodeKind::Data:
                if (node->dataIndex >= 0)
                    throw std::runtime_error("nonconstant DATA node");
                out =
                    host(g->staticArea()->get<slot_t>(size_t(-node->dataIndex)), node->dataType());
                break;
            case rt::GCNodeKind::Gate:
                if (!ins.empty())
                    out = eval(f, ins.front());
                break;
            case rt::GCNodeKind::Pick: {
                if (!g->withInputsOf(id).empty())
                    throw UnsupportedComputation("tiles match lowering is not implemented");
                const auto condition = eval(f, ins.front());
                if (!condition.constant || !std::holds_alternative<bool>(*condition.constant))
                    throw UnsupportedComputation(
                        "tiles branch condition must be a boolean known when specializing");
                const auto arms  = g->view().armResultsOf(id);
                const size_t arm = std::get<bool>(*condition.constant) ? 0 : 1;
                if (arms.size() != 2)
                    throw std::runtime_error("tiles boolean branch needs two arms");
                // Do not visit or lower the other arm: it may contain an effect,
                // fault, or unsupported operation that is unreachable in this instance.
                out = eval(f, arms[arm]);
                if (arm == 0 && condition.constant && std::get<bool>(*condition.constant) &&
                    condition.terminalSequence &&
                    sameTerminalState(out, condition.terminalSequence->initialState)) {
                    // last_or on an empty loop wrote the initial state as its default; take the
                    // loop's own computed initial state so the value still has a computed writer.
                    out = condition.terminalSequence->state;
                    if (node->dataType() != nullptr)
                        out.type = node->dataType();
                }
                break;
            }
            case rt::GCNodeKind::Func: {
                std::vector<Value> with, norm;
                for (auto in : g->withInputsOf(id))
                    with.push_back(eval(f, in));
                for (auto in : ins)
                    norm.push_back(eval(f, in));
                const auto *callee =
                    runtimeOwner_.callee
                        ? dynamic_cast<const rt::GCGraph *>(runtimeOwner_.callee(*g, id))
                        : nullptr;
                out = call(const_cast<rt::GCGraph *>(callee), with, norm);
                break;
            }
            case rt::GCNodeKind::Bind: {
                const auto bound = rt::bindOf(*g, id);
                const auto *target =
                    bound && runtimeOwner_.callee
                        ? dynamic_cast<const rt::GCGraph *>(runtimeOwner_.callee(*g, id))
                        : nullptr;
                if (!target || target->id() != bound->target ||
                    node->dataType()->code() != ty::TypeCode::Function ||
                    bound->captures.size() != target->closureNodes().size())
                    throw std::runtime_error("invalid closure binding");
                out = Value{
                    .type          = node->dataType(),
                    .function      = const_cast<rt::GCGraph *>(target),
                    .functionOwner = std::make_shared<rt::ResourceOwner>(runtimeOwner_)};
                out.fields.reserve(bound->captures.size());
                for (auto capture : bound->captures)
                    out.fields.push_back(eval(f, capture));
                break;
            }
            case rt::GCNodeKind::Call: {
                const auto context = g->withInputsOf(id);
                if (context.empty())
                    throw std::runtime_error("function call has no callable value");
                auto fn = eval(f, context.front());
                if (!fn.function)
                    throw UnsupportedComputation(
                        "call target must be known during GPU specialization");
                std::vector<Value> with, norm;
                for (size_t i = 1; i < context.size(); ++i)
                    with.push_back(eval(f, context[i]));
                for (auto input : ins)
                    norm.push_back(eval(f, input));
                out = fn.functionValue != nullptr
                          ? call(fn.function, with, norm, fn.fields, fn.functionValue)
                          : call(
                                fn.function,
                                with,
                                norm,
                                fn.fields,
                                fn.functionOwner ? *fn.functionOwner : rt::ResourceOwner{});
                break;
            }
            case rt::GCNodeKind::Oper: {
                const auto *operBody        = g->nodeBodyAs<rt::GCOperBody>(id);
                const std::string_view uri = operBody->uri();
                const auto oper             = operBody->oper;
                // Which of the four this call performs is the operator's own statement
                // (`camel/graph/oper_shape.h`), not the letters of its URI: the shape is stated
                // once, where the operator is registered, and this back end reads it from there.
                const camel::ops::OperShape shape = camel::runtime::shapeOfOperator(oper);
                std::vector<Value> args;
                const auto kernelArguments = rt::kernelArgumentsOf(*g, id);
                // A copy is the COPY kind's rule read through the operator the front end writes it as
                // (`:op/copy`, prelude.cml): one ordinary operand, and the value it stands for.
                if (shape == camel::ops::OperShape::Clone && kernelArguments.with.empty() &&
                    kernelArguments.norm.size() == 1) {
                    out = eval(f, kernelArguments.norm.front());
                    break;
                }
                // A conversion is the CAST kind's rule read through the operator the front end
                // writes it as (`prelude.cml`, `:op/cast`), and its target type is the call's own
                // result type. Converting a value to a type it already has is that value, field
                // order included; anything else is an element computation this back end has no
                // width for, refused as the shape it is rather than run somewhere else.
                // A conversion and an entering alike take the value to the call's own type: the
                // entering is the compiler's step for the same move and cannot fault, so the two
                // are named here side by side rather than as one shape. A refinement keeps the
                // generic path, as it does in the lowering -- its type is the type it was given.
                if (camel::ops::takesItsOperandAsItsType(shape) && kernelArguments.with.empty() &&
                    kernelArguments.norm.size() == 1) {
                    Value converted = eval(f, kernelArguments.norm.front());
                    if (!converts(converted, node->dataType()))
                        throw UnsupportedComputation(
                            "'" + std::string(uri) +
                                "' converts an element type this back end has no width for",
                            std::string(uri),
                            UnsupportedComputation::Reason::Shape);
                    out = converted;
                    break;
                }
                // A construction is the FILL kind's rule read through the operator the front end
                // writes it as (`:op/fill`, prelude.cml): the first ordinary operand is the
                // template the value is made from, and the i-th operand after it fills component
                // i of that template (builder_helpers.h, constructionValuesOf). No element is
                // computed, so this is a value the region already holds.
                if (shape == camel::ops::OperShape::Construction) {
                    if (node->dataType()->code() != ty::TypeCode::Tuple &&
                        node->dataType()->code() != ty::TypeCode::Struct &&
                        node->dataType()->code() != ty::TypeCode::Function)
                        throw UnsupportedComputation(
                            "'" + std::string(uri) +
                                "' constructs an aggregate this back end does not have",
                            std::string(uri),
                            UnsupportedComputation::Reason::Shape);
                    const auto built = rt::fillPayloadOf(*g, id);
                    if (!built)
                        throw std::runtime_error("aggregate fill without a template");
                    Value constructed = eval(f, built->tmpl);
                    for (size_t i = 0; i < built->values.size(); ++i) {
                        const size_t slot = static_cast<size_t>(built->slots[i]);
                        if (slot >= constructed.fields.size())
                            throw std::runtime_error("aggregate fill arity mismatch");
                        constructed.fields[slot] = eval(f, built->values[i]);
                    }
                    constructed.type = node->dataType();
                    out              = constructed;
                    break;
                }
                if (!kernelArguments.with.empty()) {
                    // A member read's place or name is the operator's compile-time parameter
                    // (`:op/access` / `:op/access_key`, prelude.cml), so it arrives as the call's
                    // `with` argument and a constant the specialization reads here. The read is
                    // the aggregate's member, which is what the ACCS case above takes as well.
                    if (shape == camel::ops::OperShape::Access &&
                        kernelArguments.with.size() == 1 && kernelArguments.norm.size() == 1) {
                        Value aggregate    = eval(f, kernelArguments.norm.front());
                        const Value member = eval(f, kernelArguments.with.front());
                        if (!member.constant)
                            throw std::runtime_error(
                                "a member read's member has to be known when specializing");
                        size_t index = 0;
                        if (uri == camel::core::kAccessKeyOperatorUri) {
                            const auto *key = std::get_if<std::string>(&*member.constant);
                            if (key == nullptr)
                                throw std::runtime_error(
                                    "a member read by name must read a name");
                            if (aggregate.type == nullptr ||
                                aggregate.type->code() != ty::TypeCode::Struct)
                                throw std::runtime_error("expected struct aggregate");
                            const auto field =
                                static_cast<ty::StructType *>(aggregate.type)->findField(*key);
                            if (!field)
                                throw std::runtime_error("missing struct field");
                            index = *field;
                        } else {
                            const auto *at = std::get_if<int64_t>(&*member.constant);
                            if (at == nullptr || *at < 0)
                                throw std::runtime_error(
                                    "a member read by place must be given a place that is not "
                                    "negative");
                            index = static_cast<size_t>(*at);
                        }
                        if (aggregate.terminalLoop) {
                            const auto &terminal = *aggregate.terminalLoop;
                            if (index < terminal.stateCount) {
                                Value state = terminal.stateCount == 1
                                                  ? terminal.finalState
                                                  : terminal.finalState.fields.at(index);
                                state.type  = node->dataType();
                                out         = std::move(state);
                                break;
                            }
                            if (index < terminal.stateCount + terminal.collectionCount) {
                                const size_t slot      = index - terminal.stateCount;
                                auto sequence          = std::make_shared<TerminalSequence>();
                                sequence->state        = terminal.slotLast.at(slot);
                                sequence->initialState = terminal.initialState;
                                sequence->rounds       = terminal.rounds;
                                Value delivered{.type = node->dataType()};
                                delivered.terminalSequence = std::move(sequence);
                                out                        = std::move(delivered);
                                break;
                            }
                        }
                        out = aggregate.fields.at(index);
                        break;
                    }
                    throw UnsupportedComputation(
                        "operator context arguments are not supported yet");
                }
                if (kernelArguments.norm.size() == 1 &&
                    (shape == camel::ops::OperShape::LastElement ||
                     shape == camel::ops::OperShape::LengthOnly ||
                     shape == camel::ops::OperShape::Emptiness)) {
                    const Value sequence = eval(f, kernelArguments.norm.front());
                    if (sequence.terminalSequence) {
                        const auto &terminal = *sequence.terminalSequence;
                        if (!terminal.rounds)
                            throw UnsupportedComputation(
                                "a terminal sequence needs a static round count");
                        if (shape == camel::ops::OperShape::LastElement) {
                            if (!terminal.rounds || *terminal.rounds == 0)
                                throw UnsupportedComputation(
                                    "a terminal last needs a round to take");
                            Value state = terminal.state;
                            state.type  = node->dataType();
                            out         = std::move(state);
                        } else if (shape == camel::ops::OperShape::LengthOnly) {
                            Value length{
                                .type     = node->dataType(),
                                .constant = static_cast<int64_t>(*terminal.rounds)};
                            length.tensor = append(constantNode(length));
                            out           = std::move(length);
                        } else {
                            out = Value{
                                .type     = node->dataType(),
                                .constant = terminal.rounds && *terminal.rounds == 0};
                            // A branch on this emptiness reads from the sequence's own state when
                            // the branch's value is the state the loop started from.
                            out.terminalSequence = sequence.terminalSequence;
                        }
                        break;
                    }
                }
                for (auto in : kernelArguments.norm)
                    args.push_back(eval(f, in));
                out = lowerOperator(*g, id, args);
                break;
            }
            default:
                throw UnsupportedComputation(
                    "unsupported graph node kind " + std::to_string(int(node->kind)));
            }
            f.visiting.erase(id);
            f.values.emplace(id, out);
            return out;
        } catch (const UnsupportedComputation &e) {
            throw UnsupportedComputation(
                g->name() + " node " + std::to_string(id) + ": " + e.what(),
                e.oper(),
                e.reason());
        } catch (const core::error::RuntimeFault &) {
            throw;
        } catch (const std::exception &e) {
            throw std::runtime_error(g->name() + " node " + std::to_string(id) + ": " + e.what());
        }
    }

    /// A pure operator the device has no program for, whose operands are all known when
    /// specializing, computes a plan value: a length, an emptiness, a last element, a boolean or
    /// integer arithmetic on plan integers. The host computes it here, as it answers the shape
    /// queries a plan reads, and no device program sees the node: a computation that only decides
    /// shape, plan or control stays on the host (docs/design/release/targets/gpu/placement.cn.md
    /// 4).
    std::optional<Value> planValue(
        core::OperId oper, const rt::GCGraph &graph, rt::gc_node_ref_t id,
        const std::vector<Value> &args) {
        if (operatorLowering(oper) != nullptr || !touchesNothing(oper))
            return std::nullopt;
        // Every operand is a compile-time constant: an embedded scalar, a list the plan carries,
        // or an aggregate of those. A value the invocation supplies, a device tensor, a function
        // or a loop's delivered state is not one the plan knows.
        for (const auto &arg : args) {
            if (arg.invocationValue || arg.tensor != SIZE_MAX || arg.function != nullptr ||
                arg.functionValue != nullptr || arg.terminalLoop || arg.terminalSequence)
                return std::nullopt;
        }
        const auto numbers = [&](const Value &value) -> std::optional<std::vector<int64_t>> {
            const auto items = integerList(value);
            if (!items)
                return std::nullopt;
            if (const auto *values = std::get_if<std::vector<int64_t>>(&*items))
                return *values;
            return std::nullopt;
        };
        const auto number = [](const Value &value) -> std::optional<int64_t> {
            if (!value.constant)
                return std::nullopt;
            if (const auto *integer = std::get_if<int64_t>(&*value.constant))
                return *integer;
            return std::nullopt;
        };
        const auto truth = [](const Value &value) -> std::optional<bool> {
            if (!value.constant)
                return std::nullopt;
            if (const auto *flag = std::get_if<bool>(&*value.constant))
                return *flag;
            return std::nullopt;
        };
        const auto scalar = [&](int64_t value) {
            return Value{
                .type       = graph.node(id)->dataType(),
                .constant   = value,
                .staticSlot = td::toSlot(value)};
        };
        const auto boolean = [&](bool value) {
            return Value{
                .type       = graph.node(id)->dataType(),
                .constant   = value,
                .staticSlot = td::toSlot(value)};
        };
        switch (camel::runtime::shapeOfOperator(oper)) {
        case camel::ops::OperShape::LengthOnly:
            if (args.size() == 1) {
                if (const auto values = numbers(args[0]))
                    return scalar(static_cast<int64_t>(values->size()));
            }
            return std::nullopt;
        case camel::ops::OperShape::Emptiness:
            if (args.size() == 1) {
                if (const auto values = numbers(args[0]))
                    return boolean(values->empty());
            }
            return std::nullopt;
        case camel::ops::OperShape::LastElement:
            if (args.size() == 1) {
                if (const auto values = numbers(args[0]); values && !values->empty())
                    return scalar(values->back());
            }
            return std::nullopt;
        default:
            break;
        }
        const std::string_view uri = core::OperatorTable::instance().uri(oper);
        const bool singles         = uri == core::uri::NegateInt64 || uri == core::uri::NegateInt32;
        if (singles) {
            if (const auto value = args.size() == 1 ? number(args[0]) : std::nullopt)
                return scalar(-*value);
            return std::nullopt;
        }
        const bool comparisons = uri == core::uri::LessThanInt64 ||
                                 uri == core::uri::GreaterThanOrEqualInt64 ||
                                 uri == core::uri::GreaterThanInt32;
        if (comparisons) {
            if (args.size() != 2)
                return std::nullopt;
            const auto left  = number(args[0]);
            const auto right = number(args[1]);
            if (!left || !right)
                return std::nullopt;
            if (uri == core::uri::LessThanInt64)
                return boolean(*left < *right);
            if (uri == core::uri::GreaterThanOrEqualInt64)
                return boolean(*left >= *right);
            return boolean(*left > *right);
        }
        const bool arithmetic = uri == core::uri::AddInt64 || uri == core::uri::SubInt64 ||
                                uri == core::uri::MultiplyInt64 || uri == core::uri::AddInt32 ||
                                uri == core::uri::SubInt32 || uri == core::uri::MultiplyInt32;
        if (arithmetic) {
            if (args.size() != 2)
                return std::nullopt;
            const auto left  = number(args[0]);
            const auto right = number(args[1]);
            if (!left || !right)
                return std::nullopt;
            if (uri == core::uri::AddInt64 || uri == core::uri::AddInt32)
                return scalar(*left + *right);
            if (uri == core::uri::SubInt64 || uri == core::uri::SubInt32)
                return scalar(*left - *right);
            return scalar(*left * *right);
        }
        const bool logic = uri == core::uri::Not || uri == core::uri::And || uri == core::uri::Or;
        if (logic) {
            const auto left = args.size() == 1   ? truth(args[0])
                              : args.size() == 2 ? truth(args[0])
                                                 : std::nullopt;
            if (!left)
                return std::nullopt;
            if (uri == core::uri::Not)
                return boolean(!*left);
            const auto right = truth(args[1]);
            if (!right)
                return std::nullopt;
            return boolean(uri == core::uri::And ? *left && *right : *left || *right);
        }
        return std::nullopt;
    }

    Value
    lowerOperator(const rt::GCGraph &graph, rt::gc_node_ref_t id, const std::vector<Value> &args) {
        const auto oper = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
        if (operatorLowering(oper) == nullptr) {
            if (auto folded = planValue(oper, graph, id, args))
                return std::move(*folded);
        }
        for (size_t i = 0; i < args.size(); ++i) {
            if (!planAttribute(oper, i) ||
                (!args[i].invocationValue &&
                 (args[i].constant ||
                  (args[i].integerArrayInput && args[i].integerArrayInput->hostSlot))))
                continue;
            throw UnsupportedComputation(
                std::format(
                    "operand {} determines the device shape or indexing from run-time data",
                    i + 1),
                std::string(core::OperatorTable::instance().uri(oper)),
                UnsupportedComputation::Reason::RuntimeShape);
        }
        const auto first      = program.nodes.size();
        const auto semantic   = contract(oper);
        auto indexed          = graphInstance(graph, id, args);
        ty::Type *knownResult = nullptr;
        const auto *recipe    = operatorLowering(oper);
        if (recipe && recipe->statedExtents) {
            if (args.size() != 2 * recipe->statedExtents)
                throw UnsupportedComputation(
                    "invalid stated operand count",
                    std::string(core::OperatorTable::instance().uri(oper)));
            for (size_t i = 0; i < recipe->statedExtents; ++i) {
                const auto stated  = integerList(args[i + recipe->statedExtents]);
                const auto *actual = stated ? std::get_if<Shape>(&*stated) : nullptr;
                const auto facts   = tensor::tensorFactsOf(args[i].type);
                const std::optional<Shape> expected =
                    !deviceArrayType(args[i].type) ? std::optional(Shape{})
                    : facts.isStaticShape()        ? std::optional(tensor::extentsOf(*facts.shape))
                                                   : std::nullopt;
                // A failed proof leaves the original ordered graph to raise its source fault.
                if (!expected || !actual || *expected != *actual)
                    throw UnsupportedComputation(
                        "the stated extents do not match the data operand",
                        std::string(core::OperatorTable::instance().uri(oper)),
                        UnsupportedComputation::Reason::RuntimeShape);
            }
        }
        if (recipe &&
            (optimizerTreeRecipe(recipe->kind) || recipe->kind == LoweringKind::AdamRatesStep ||
             recipe->kind == LoweringKind::ShapeFill)) {
            knownResult = graph.node(id)->dataType();
        } else if (sameOperandTypes(graph, id, args)) {
            const auto shape = camel::facts::shapeOf(graph, static_cast<camel::facts::NodeId>(id));
            if (shape &&
                (shape->dtype == ty::TypeCode::Float32 || shape->dtype == ty::TypeCode::Int64) &&
                shape->dims && std::ranges::all_of(*shape->dims, [](const auto &extent) {
                    return extent.has_value();
                }))
                knownResult = graph.node(id)->dataType();
        }
        auto out = operation(oper, args, indexed, knownResult);
        // Only the nodes synthesized for this operator inherit its lexical grant. Matmul
        // additionally uses the relaxed default to choose an accumulation order. This also
        // applies to the matmul synthesized by a gradient, whose choice travels from its primal.
        const auto permissions = camel::core::tag::effectivePermissions(
            graph,
            id,
            core::sem::NumericPolicy::explicitOnly());
        // The node's faulty term, read at the graph node once: `core.operatorEffects` is the same
        // reading `core.arrangeable`'s fault term takes (`runtime::nodeMayFault`), so a conversion
        // is answered by the pair of types the graph node converts between.
        const bool mayFault =
            readsGraphs() && rt::fact::operatorEffectsOf(facts, graph, id).mayFault;
        for (size_t i = first; i < program.nodes.size(); ++i) {
            auto &node       = program.nodes[i];
            node.permissions = recipe && recipe->kind == LoweringKind::Softmax
                                   ? core::sem::PermissionMask(node.permissions | permissions)
                                   : permissions;
            node.origin      = graph.nodeOrigin(id);
            node.mayFault    = mayFault;
            if (node.semantic == SIZE_MAX)
                node.semantic = semantic;
            if (node.op == "adam_rates_step" &&
                core::attr::valueOf(graph.nodeAttrs(id), core::attr::key(kAdamRatesGuardAttr)) ==
                    core::attr::unit())
                node.attributes = {1};
            if (node.op == "matmul") {
                node.allowLibraryMatmul = allowsLibraryMatmul(graph, id);
                if (!node.allowLibraryMatmul)
                    node.permissions = core::sem::kNoPermissions;
            }
        }
        // Record an extent-only demand on the physical result, never on an aliased argument
        // or an intermediate introduced by a composite lowering.
        if (out.tensor != SIZE_MAX && out.tensor >= first && graph.returnNodeRef() != id &&
            graph.view().users(id, camel::graph::PortGroup::Context).empty() &&
            graph.view().predecessors(id, camel::graph::EdgeKind::Sync).empty() &&
            graph.view().predecessors(id, camel::graph::EdgeKind::Order).empty() &&
            graph.view().successors(id, camel::graph::EdgeKind::Sync).empty() &&
            graph.view().successors(id, camel::graph::EdgeKind::Order).empty()) {
            const auto users = graph.view().users(id, camel::graph::PortGroup::Normal);
            program.nodes[out.tensor].extentQueriesOnly =
                !users.empty() && std::ranges::all_of(users, [&](auto user) {
                    if (graph.node(user)->kind != rt::GCNodeKind::Oper)
                        return false;
                    const auto *query =
                        operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(user)->oper);
                    return query && query->kind == LoweringKind::StaticQuery;
                });
        }
        // The operator's instance describes its result, never a synthetic argument.
        if (out.tensor != SIZE_MAX && out.tensor >= first && !program.nodes[out.tensor].indexing)
            program.nodes[out.tensor].indexing = std::move(indexed);
        return out;
    }

    std::optional<core::sem::IndexedInstance> graphInstance(
        const rt::GCGraph &graph, rt::gc_node_ref_t node, const std::vector<Value> &args) {
        const bool sameTypes = sameOperandTypes(graph, node, args);
        if (sameTypes) {
            // The same node, asked of the store that keeps this kind (`camel/facts/core_values.h`):
            // an instance is what the node's operator declares at that node, instantiated from the
            // operand types and the static arguments -- one body, so the answer is the one the
            // runtime kind gave (test::facts_compare, the `core.kinds` instance row).
            const auto fact =
                camel::facts::instanceAt(graph, static_cast<camel::facts::NodeId>(node));
            if (fact && fact->instance &&
                std::all_of(
                    fact->instance->domain.params.begin(),
                    fact->instance->domain.params.end(),
                    [](const auto &param) { return param.value.has_value(); })) {
                ++program.graphFactInstances;
                return fact->instance; // Owned copy; no graph/store pointer survives extraction.
            }
        }
        // A shared graph's unknowns must not be filled in with one invocation's
        // shapes. Specialize separately and keep the result in the owned plan.
        return instance(graph.nodeBodyAs<rt::GCOperBody>(node)->oper, args);
    }

    std::optional<core::sem::IndexedInstance>
    instance(core::OperId id, const std::vector<Value> &args) {
        const auto *def = tensor::ops::OpRegistry::instance().find(id);
        std::vector<ty::Type *> types;
        std::vector<ty::StaticArg> statics;
        for (size_t i = 0; i < args.size(); ++i) {
            const auto &arg = args[i];
            types.push_back(arg.type);
            statics.emplace_back(staticArgument(def, i, arg));
        }
        // Use the declaration in the core operator table, including its current
        // law validation, rather than bypassing it through Tensor's private IndexFn.
        auto result = core::sem::instantiate(id, {.norm = types, .statics = statics});
        if (result)
            ++program.specializedInstances;
        return result;
    }

    /// The result type of an operator the core answers itself, from its resolver: the type rule
    /// the front end ran and a rewrite re-runs the same way (draft_types.cpp, operResultType).
    /// Null when the rule is missing or the arguments do not fix a type.
    ty::Type *coreResult(core::OperId id, const std::vector<Value> &args) {
        const auto resolver =
            context_ != nullptr
                ? context_->resolverOf(std::string(core::OperatorTable::instance().uri(id)))
                : nullptr;
        if (!resolver)
            return nullptr;
        std::vector<ty::Type *> types;
        std::vector<ty::StaticArg> statics;
        for (const auto &arg : args) {
            types.push_back(arg.type);
            statics.emplace_back(arg.staticSlot);
        }
        try {
            const auto resolved = resolver->resolveWith({}, types, statics);
            if (!resolved || !*resolved)
                return nullptr;
            return (*resolved)->exitType();
        } catch (const std::exception &) {
            return nullptr; // the region stays on the CPU, where the call's own check runs
        }
    }

    /// Why the core's rule for these arguments says the call can never be right -- a bound outside
    /// the axis of an extent the value states, a slice axis the rank does not have -- with the
    /// empty string when it has no such reason to give (globals.cpp, the checked slice rules).
    /// The region cannot be mapped in either case; this is what tells the program which of the two
    /// it is looking at.
    std::string coreRejection(core::OperId id, const std::vector<Value> &args) {
        const auto resolver =
            context_ != nullptr
                ? context_->resolverOf(std::string(core::OperatorTable::instance().uri(id)))
                : nullptr;
        if (!resolver)
            return {};
        std::vector<ty::Type *> types;
        std::vector<ty::StaticArg> statics;
        for (const auto &arg : args) {
            types.push_back(arg.type);
            statics.emplace_back(arg.staticSlot);
        }
        try {
            const auto reason = resolver->explainRejection({}, types, statics);
            return reason ? *reason : std::string();
        } catch (const std::exception &) {
            return {};
        }
    }

    /// Use declared tensor operators and their index instances for composed recipes.
    Value composeTensorOperator(std::string_view uri, std::vector<Value> args) {
        const auto op       = core::OperatorTable::instance().intern(uri);
        const auto first    = program.nodes.size();
        const auto indexed  = instance(op, args);
        auto value          = operation(op, args, indexed);
        const auto semantic = contract(op);
        for (size_t i = first; i < program.nodes.size(); ++i)
            if (program.nodes[i].semantic == SIZE_MAX)
                program.nodes[i].semantic = semantic;
        if (value.tensor != SIZE_MAX && value.tensor >= first &&
            !program.nodes[value.tensor].indexing)
            program.nodes[value.tensor].indexing = indexed;
        return value;
    }

    std::vector<Value>
    bindSoftmaxDefinition(const rt::DefinitionGraph &definition, const std::vector<Value> &args) {
        std::vector<Value> bound;
        for (const auto &param : definition.definition.params) {
            // With operands are joined into the ordinary operand list by kernelArgumentsOf.
            if (param.kind != core::sem::DefinitionParam::Kind::Norm)
                throw UnsupportedComputation("unexpected softmax definition parameter");
            if (param.operand < args.size()) {
                bound.push_back(args[param.operand]);
                continue;
            }
            const auto *value = param.fallback ? std::get_if<int64_t>(&*param.fallback) : nullptr;
            if (!value)
                throw UnsupportedComputation("missing integer default in the softmax definition");
            bound.push_back(
                Value{
                    .type       = ty::Type::Int64(),
                    .constant   = *value,
                    .staticSlot = td::toSlot(*value)});
        }
        return bound;
    }

    size_t layerNormEpsilon(const Value *argument) {
        if (!argument) {
            const Value fallback{
                .type     = ty::Type::Float64(),
                .constant = tensor::kernels::kLayerNormEpsilon};
            return materialize(fallback, "layer_norm epsilon");
        }
        if (argument->type->code() == ty::TypeCode::Float64)
            return materialize(*argument, "layer_norm epsilon");
        if (argument->type->code() == ty::TypeCode::Float32)
            return materialize(
                composeTensorOperator(core::uri::FloatToDouble, {*argument}),
                "layer_norm epsilon");
        if (argument->type->code() == ty::TypeCode::Int64)
            return materialize(
                composeTensorOperator(core::uri::IntToFloat, {*argument}),
                "layer_norm epsilon");
        if (argument->type->code() == ty::TypeCode::Int32 && argument->constant) {
            const Value widened{
                .type     = ty::Type::Float64(),
                .constant = double(integer(*argument))};
            return materialize(widened, "layer_norm epsilon");
        }
        throw UnsupportedComputation(
            "device layer_norm epsilon requires a supported number scalar");
    }

    Value lowerLayerNorm(
        const std::vector<Value> &args, ty::Type *resultType, bool gradient,
        const std::string &uri) {
        const size_t arity = gradient ? 4 : 3;
        const auto refuse  = [&](std::string reason) -> UnsupportedComputation {
            return UnsupportedComputation(
                std::move(reason),
                uri,
                UnsupportedComputation::Reason::Shape);
        };
        if (!resultType || args.size() < arity || args.size() > arity + 1)
            throw refuse("layer_norm arity or result type");
        std::array<Shape, 3> shapes;
        for (size_t i = 0; i < shapes.size(); ++i) {
            const auto facts = tensor::tensorFactsOf(args[i].type);
            if (!deviceArrayType(args[i].type) || facts.dtype != ty::TypeCode::Float32 ||
                !facts.isStaticShape())
                throw refuse("device layer_norm requires shaped f32 tensor operands");
            shapes[i] = tensor::extentsOf(*facts.shape);
        }
        const auto &[x, gamma, other] = shapes;
        const auto width              = elements(gamma);
        const auto count              = elements(x);
        const auto which              = gradient ? integer(args[3]) : 0;
        if (gradient) {
            if (which < 0 || which > 2)
                throw refuse("layer_norm_grad: unknown gradient selector");
            if (x != other)
                throw refuse("layer_norm gradient: dy shape differs from the input");
            if (width > count)
                throw refuse("layer_norm gradient: gamma has more elements than the input");
            if (count && (!width || count % width))
                throw refuse("device layer_norm gradient requires complete nonempty rows");
        } else {
            try {
                tensor::kernels::checkLayerNormShape(x, gamma, other);
            } catch (const tensor::ShapeError &e) {
                throw refuse(e.what());
            }
        }
        const auto &output = gradient && which != 0 ? gamma : x;
        const auto result  = tensor::tensorFactsOf(resultType);
        if (result.dtype != ty::TypeCode::Float32 || !result.isStaticShape() ||
            tensor::extentsOf(*result.shape) != output)
            throw refuse("layer_norm result shape or type disagrees with its operands");

        if (gradient && which == 2)
            return {
                .type   = resultType,
                .tensor = append(
                    Node{
                        .op     = "layer_norm_grad_beta",
                        .shape  = output,
                        .inputs = {tensorValue(args[2])}})};

        const auto eps = layerNormEpsilon(args.size() > arity ? &args.back() : nullptr);
        if (gradient && which == 1) {
            const size_t rows = width ? count / width : 0;
            if (width > static_cast<size_t>(INT64_MAX) || rows > static_cast<size_t>(INT64_MAX))
                throw refuse("layer_norm row geometry exceeds the supported extents");
            const auto input = tensorValue(args[0]);
            const auto stats = append(
                Node{
                    .op         = "layer_norm_stats",
                    .shape      = {static_cast<int64_t>(rows), 2},
                    .inputs     = {input, eps},
                    .attributes = {static_cast<int64_t>(width)},
                    .dtype      = DType::F64});
            return {
                .type   = resultType,
                .tensor = append(
                    Node{
                        .op     = "layer_norm_grad_gamma",
                        .shape  = output,
                        .inputs = {input, tensorValue(args[2]), stats}})};
        }
        return {
            .type   = resultType,
            .tensor = append(
                Node{
                    .op    = gradient ? "layer_norm_grad_input" : "layer_norm",
                    .shape = output,
                    .inputs =
                        {tensorValue(args[0]), tensorValue(args[1]), tensorValue(args[2]), eps}})};
    }

    struct SgdRates {
        const Value &given;
        std::optional<Value> tensor, scalar;
    };

    const Value &sgdRate(SgdRates &rates, DType width) {
        if (deviceScalarDType(rates.given.type) == width)
            return rates.given;
        const bool narrow = width == DType::F32;
        auto &converted   = narrow ? rates.tensor : rates.scalar;
        if (!converted)
            converted = composeTensorOperator(
                narrow ? core::uri::DoubleToFloat : core::uri::FloatToDouble,
                {rates.given});
        return *converted;
    }

    Value sgdTree(ty::Type *type, const Value &params, const Value &grads, SgdRates &rates) {
        if (ty::tree::isInternal(type)) {
            Value updated{.type = type};
            const size_t count = *ty::tree::arity(type);
            updated.fields.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                const auto tangent = core::gradientElementIndex(type, i);
                const auto &param  = params.fields.at(i);
                if (tangent) {
                    updated.fields.push_back(sgdTree(
                        ty::tree::childType(type, i),
                        param,
                        grads.fields.at(*tangent),
                        rates));
                } else {
                    updated.fields.push_back(param);
                }
            }
            return updated;
        }
        if (deviceArrayType(type)) {
            const auto p = tensorValue(params);
            const auto g = tensorValue(grads);
            if (program.nodes[p].shape != program.nodes[g].shape)
                throw UnsupportedComputation(
                    "sgd: gradient shape differs from its parameter",
                    "nn:sgd",
                    UnsupportedComputation::Reason::Shape);
        }
        if (core::machineryTangentTypeOf(type) == nullptr)
            return params;
        if (deviceArrayType(type)) {
            // The tensor leaf rounds the rate to f32 before either operation.
            const auto delta =
                composeTensorOperator("tensor:multiply", {sgdRate(rates, DType::F32), grads});
            return composeTensorOperator("tensor:subtract", {params, delta});
        }
        // The scalar leaf uses double for both operations and rounds once to the declared type.
        const bool narrow  = type->code() == ty::TypeCode::Float32;
        const auto primal =
            narrow ? composeTensorOperator(core::uri::FloatToDouble, {params}) : params;
        const auto tangent =
            narrow ? composeTensorOperator(core::uri::FloatToDouble, {grads}) : grads;
        const auto delta =
            composeTensorOperator(core::uri::MultiplyDouble, {sgdRate(rates, DType::F64), tangent});
        auto updated = composeTensorOperator(core::uri::SubtractDouble, {primal, delta});
        return narrow ? composeTensorOperator(core::uri::DoubleToFloat, {updated}) : updated;
    }

    Value zeroAdamTree(ty::Type *type, const Value &parameter) {
        if (ty::tree::isInternal(type)) {
            Value zero{.type = type};
            const size_t count = *ty::tree::arity(type);
            zero.fields.reserve(count);
            for (size_t i = 0; i < count; ++i)
                zero.fields.push_back(
                    zeroAdamTree(ty::tree::childType(type, i), parameter.fields.at(i)));
            return zero;
        }
        const auto facts = tensor::tensorFactsOf(parameter.type);
        if (!facts.dtype || !facts.isStaticShape())
            throw UnsupportedComputation(
                "adam_state requires a concrete shape for each moment leaf",
                "nn:adam_state",
                UnsupportedComputation::Reason::Shape);
        const Shape shape = tensor::extentsOf(*facts.shape);
        const DType dtype = *dtypeOfElementType(*facts.dtype);
        Node zero{.op = "input", .dtype = dtype};
        if (dtype == DType::Bool) {
            zero.shape = shape;
            zero.boolData.resize(elements(shape), 0);
        } else if (dtype == DType::I64) {
            zero.integerData = {0};
        } else {
            zero.data = {0.0f};
        }
        auto input = append(std::move(zero));
        if (!shape.empty() && dtype != DType::Bool) {
            input = append(
                Node{
                    .op      = "reindex",
                    .shape   = shape,
                    .inputs  = {input},
                    .strides = std::vector<size_t>(shape.size(), 0),
                    .dtype   = dtype});
        }
        return {.type = parameter.type, .tensor = input};
    }

    // The three output trees share the primal's field ordering. The tangent can use a
    // different type and is addressed through the same field mapping as the native update.
    using AdamValues = std::array<Value, 3>;
    AdamValues adamTree(
        ty::Type *type, ty::Type *tangentType, const std::array<const Value *, 4> &operands,
        std::span<const size_t> rates) {
        const auto &[params, grads, mean, variance] = operands;
        if (ty::tree::isInternal(type)) {
            AdamValues result{
                Value{.type = type},
                Value{.type = tangentType},
                Value{.type = tangentType}};
            const size_t count = *ty::tree::arity(type);
            result[0].fields.reserve(count);
            const size_t tangentCount = *ty::tree::arity(tangentType);
            for (size_t i = 1; i < result.size(); ++i)
                result[i].fields.resize(tangentCount);
            for (size_t i = 0; i < count; ++i) {
                const auto &param  = params->fields.at(i);
                const auto tangent = core::gradientElementIndex(type, i);
                if (!tangent) {
                    result[0].fields.push_back(param);
                    continue;
                }
                auto child = adamTree(
                    ty::tree::childType(type, i),
                    ty::tree::childType(tangentType, *tangent),
                    {&param,
                     &grads->fields.at(*tangent),
                     &mean->fields.at(*tangent),
                     &variance->fields.at(*tangent)},
                    rates);
                result[0].fields.push_back(std::move(child[0]));
                for (size_t out = 1; out < result.size(); ++out)
                    result[out].fields[*tangent] = std::move(child[out]);
            }
            return result;
        }
        const bool passive = core::machineryTangentTypeOf(type) == nullptr;
        std::vector<size_t> inputs;
        if (deviceArrayType(type) || !passive) {
            for (const auto *operand : operands)
                inputs.push_back(
                    deviceArrayType(type) ? tensorValue(*operand)
                                          : materialize(*operand, "Adam scalar"));
            const auto &shape = program.nodes[inputs.front()].shape;
            for (auto input : inputs)
                if (program.nodes[input].shape != shape)
                    throw UnsupportedComputation(
                        "adam: gradient shape differs from its parameter",
                        "nn:adam",
                        UnsupportedComputation::Reason::Shape);
        }
        if (passive)
            return {*params, *mean, *variance};
        const Shape shape = program.nodes[inputs.front()].shape;
        inputs.insert(inputs.end(), rates.begin(), rates.end());
        const auto producer = append(
            Node{
                .op      = "adam_leaf",
                .shape   = shape,
                .inputs  = std::move(inputs),
                .results = std::vector<ResultType>(3, ResultType{shape, DType::F32})});
        AdamValues result;
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = {
                .type   = i == 0 ? params->type : mean->type,
                .tensor = append(
                    Node{
                        .op         = "result",
                        .shape      = shape,
                        .inputs     = {producer},
                        .attributes = {static_cast<int64_t>(i)}})};
        return result;
    }

    Value operation(
        core::OperId id, const std::vector<Value> &args,
        const std::optional<core::sem::IndexedInstance> &indexed, ty::Type *knownResult = nullptr) {
        using Kind           = LoweringKind;
        const auto uri       = [&] { return std::string(core::OperatorTable::instance().uri(id)); };
        const auto *lowering = operatorLowering(id);
        if (!lowering)
            throw UnsupportedComputation(
                "unsupported or effectful operator '" + uri() + "'",
                uri());
        const auto kind   = lowering->kind;
        const auto opcode = lowering->opcode;
        if (kind == Kind::AdamRatesStep) {
            if (args.size() != 6 || !knownResult || knownResult->code() != ty::TypeCode::Tuple ||
                static_cast<ty::TupleType *>(knownResult)->size() != 3)
                throw UnsupportedComputation(
                    "Adam rate step requires a one-element clock and scalar rates",
                    uri());
            Node node{
                .op      = "adam_rates_step",
                .dtype   = DType::I64,
                .results = {{{}, DType::F64}, {{}, DType::F64}, {{1}, DType::I64}}};
            node.inputs.push_back(tensorValue(args.front()));
            for (size_t i = 1; i < args.size(); ++i)
                node.inputs.push_back(materialize(args[i], "Adam rate or guard"));
            const auto producer = append(std::move(node));
            auto *type          = static_cast<ty::TupleType *>(knownResult);
            Value result{.type = knownResult};
            for (size_t i = 0; i != 3; ++i) {
                result.fields.push_back(
                    {.type   = type->typeAt(i),
                     .tensor = append(
                         Node{
                             .op         = "result",
                             .shape      = i == 2 ? Shape{1} : Shape{},
                             .inputs     = {producer},
                             .attributes = {static_cast<int64_t>(i)},
                             .dtype      = i == 2 ? DType::I64 : DType::F64})});
            }
            return result;
        }
        if (kind == Kind::AdamZeroTrees || kind == Kind::AdamUpdateTrees) {
            const bool init = kind == Kind::AdamZeroTrees;
            if (!supportsAdamTree(knownResult) || knownResult->code() != ty::TypeCode::Tuple ||
                (init ? args.size() != 1 : args.size() != 4 && args.size() != 9))
                throw UnsupportedComputation(
                    "adam requires device parameters with f32 tensor or scalar trainable leaves",
                    init ? "nn:adam_state" : "nn:adam",
                    UnsupportedComputation::Reason::Shape);
            auto *result = static_cast<ty::TupleType *>(knownResult);
            if (init) {
                auto zero = zeroAdamTree(result->typeAt(0), args[0]);
                return {.type = knownResult, .fields = {zero, zero}};
            }
            const auto &moments  = args[2].fields;
            const auto arguments = args.size() == 4 ? std::span<const Value>(args[3].fields)
                                                    : std::span<const Value>(args).subspan(3);
            if (moments.size() != 2 || arguments.size() != 6)
                throw UnsupportedComputation(
                    "adam requires two moments and six f64 rates",
                    "nn:adam");
            std::array<size_t, 6> rates;
            for (size_t i = 0; i < rates.size(); ++i) {
                if (deviceScalarDType(arguments[i].type) != DType::F64)
                    throw UnsupportedComputation("adam requires f64 rates", "nn:adam");
                rates[i] = materialize(arguments[i], "Adam rate");
            }
            auto updated = adamTree(
                result->typeAt(0),
                result->typeAt(1),
                {&args[0], &args[1], &moments[0], &moments[1]},
                rates);
            return {
                .type   = knownResult,
                .fields = {std::move(updated[0]), std::move(updated[1]), std::move(updated[2])}};
        }
        if (kind == Kind::Sgd) {
            if (args.size() != 3 || !supportsSgdTree(knownResult))
                throw UnsupportedComputation(
                    "sgd requires device parameters with f32 tensors or f32/f64 scalar trainable "
                    "leaves",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            const auto width = deviceScalarDType(args[2].type);
            if (width != DType::F64 && width != DType::F32)
                throw UnsupportedComputation(
                    "sgd requires a floating-point learning rate",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            SgdRates rates{.given = args[2]};
            return sgdTree(knownResult, args[0], args[1], rates);
        }
        if (kind == Kind::ScalarIdentity) {
            if (args.size() != 1 || deviceScalarDType(args[0].type) != lowering->scalarWidth)
                throw UnsupportedComputation(
                    "scalar identity requires its declared operand type",
                    uri());
            return args[0];
        }
        if (kind == Kind::StaticIntegerEquality && args.size() == 2) {
            if (std::ranges::any_of(args, [](const Value &value) {
                    return value.invocationValue || value.type != ty::Type::Int64() ||
                           !value.constant || !std::holds_alternative<int64_t>(*value.constant);
                }))
                throw UnsupportedComputation(
                    "integer equality requires two static operands",
                    uri());
            const bool equal = integer(args[0]) == integer(args[1]);
            return {.type = ty::Type::Bool(), .constant = equal, .staticSlot = td::toSlot(equal)};
        }
        if (kind == Kind::StaticQuery && args.size() == 1) {
            const auto facts = tensor::tensorFactsOf(args[0].type);
            if (!facts.isStaticShape())
                throw UnsupportedComputation(
                    "shape query requires statically known extents",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            const auto shape = tensor::extentsOf(*facts.shape);
            // Invocation specialization already knows the concrete tensor domain.
            // Keep shape queries as integer attributes, not device tensor results.
            if (opcode == "shape") {
                auto value          = integerArray(shape);
                value.shapeMetadata = true;
                return value;
            }
            const auto count = static_cast<int64_t>(elements(shape));
            return {.type = ty::Type::Int64(), .constant = count, .staticSlot = td::toSlot(count)};
        }
        if (kind == Kind::StaticShapeIndex && args.size() == 2 &&
            (args[0].shapeMetadata ||
             (args[0].integerArrayInput && args[0].integerArrayInput->embedded)) &&
            args[1].type == ty::Type::Int64() && !args[1].invocationValue && args[1].constant &&
            std::holds_alternative<int64_t>(*args[1].constant)) {
            const auto shape       = integerList(args[0]);
            const auto *dimensions = shape ? std::get_if<std::vector<int64_t>>(&*shape) : nullptr;
            if (!dimensions)
                throw std::logic_error("static index source did not produce an integer list");
            const auto at = integer(args[1]);
            if (at < 0 || static_cast<uint64_t>(at) >= dimensions->size())
                core::error::throwRuntimeFault(
                    core::error::RuntimeDiag::IndexOutOfRange,
                    at,
                    "an array",
                    dimensions->size());
            const auto extent = dimensions->at(static_cast<size_t>(at));
            return {
                .type       = ty::Type::Int64(),
                .constant   = extent,
                .staticSlot = td::toSlot(extent)};
        }
        if (kind == Kind::IntegerToDouble && args.size() == 1) {
            if (args[0].loopElement)
                return {
                    .type   = ty::Type::Float64(),
                    .tensor = append(Node{.op = "loop_index_f64", .dtype = DType::F64})};
            if (args[0].tensor != SIZE_MAX) {
                const auto &input = program.nodes[args[0].tensor];
                if (input.dtype != DType::I64 || !input.shape.empty() ||
                    args[0].type->code() != ty::TypeCode::Int64)
                    throw UnsupportedComputation(
                        "integer widening requires an i64 scalar",
                        uri(),
                        UnsupportedComputation::Reason::Shape);
                return {
                    .type   = ty::Type::Float64(),
                    .tensor = append(
                        Node{
                            .op     = std::string(opcode),
                            .inputs = {args[0].tensor},
                            .dtype  = DType::F64})};
            }
            if (args[0].constant && std::holds_alternative<int64_t>(*args[0].constant))
                return {
                    .type   = ty::Type::Float64(),
                    .tensor = append(
                        Node{
                            .op         = "constant64",
                            .attributes = {std::bit_cast<int64_t>(
                                static_cast<double>(std::get<int64_t>(*args[0].constant)))},
                            .dtype      = DType::F64})};
        }
        // The two float widths convert both ways. A whole-tensor `sum` or `mean` answers in its
        // elements' type (design principles 7.3), so a region that reads it as a float widens,
        // and the narrowing is the conversion the tensor path already carries as `cast_f32`.
        if (kind == Kind::FloatToDouble && args.size() == 1) {
            const Value &arg = args[0];
            if (!arg.type || arg.type->code() != ty::TypeCode::Float32)
                throw std::runtime_error("float widening requires an f32 operand");
            if (arg.tensor != SIZE_MAX) {
                if (program.nodes[arg.tensor].dtype != DType::F32)
                    throw std::runtime_error("scalar operand storage mismatch");
                return {
                    .type   = ty::Type::Float64(),
                    .tensor = append(Node{
                        .op = "cast_f64", .shape = {}, .inputs = {arg.tensor}, .dtype = DType::F64})};
            }
            if (arg.constant && std::holds_alternative<double>(*arg.constant)) {
                // The value read at the element width is the value the conversion returns: the
                // rounding of the f32 read happens here, once, as it does at runtime.
                const double value = static_cast<double>(static_cast<float>(std::get<double>(*arg.constant)));
                return {
                    .type   = ty::Type::Float64(),
                    .tensor = append(
                        Node{
                            .op         = "constant64",
                            .shape      = {},
                            .attributes = {std::bit_cast<int64_t>(value)},
                            .dtype      = DType::F64})};
            }
            throw std::runtime_error("scalar operand is unavailable");
        }
        if (kind == Kind::DoubleToFloat && args.size() == 1) {
            const Value &arg = args[0];
            if (!arg.type || arg.type->code() != ty::TypeCode::Float64)
                throw std::runtime_error("float narrowing requires an f64 operand");
            if (arg.tensor != SIZE_MAX) {
                if (program.nodes[arg.tensor].dtype != DType::F64)
                    throw std::runtime_error("scalar operand storage mismatch");
                return {
                    .type   = ty::Type::Float32(),
                    .tensor = append(Node{
                        .op = "cast_f32", .shape = {}, .inputs = {arg.tensor}, .dtype = DType::F32})};
            }
            if (arg.constant && std::holds_alternative<double>(*arg.constant))
                return {
                    .type     = ty::Type::Float32(),
                    .constant = static_cast<double>(static_cast<float>(std::get<double>(*arg.constant)))};
            throw std::runtime_error("scalar operand is unavailable");
        }
        if (kind == Kind::ScalarArithmetic) {
            // One scalar operation per width: the element type a whole-tensor reduction answers is
            // as much a scalar as the f64 one, so `div_f` divides a gradient by a count at the
            // element width and its operands are that width.
            const DType width  = lowering->scalarWidth;
            const size_t arity = opcode == "scalar_neg" || opcode == "scalar_sqrt" ? 1 : 2;
            if (args.size() != arity)
                throw std::runtime_error("scalar operation arity");
            const auto code = elementTypeOf(width);
            Node node{.op = std::string(opcode), .shape = {}, .dtype = width};
            for (const auto &arg : args) {
                if (!arg.type || arg.type->code() != code)
                    throw std::runtime_error("scalar operation operand type");
                if (arg.tensor != SIZE_MAX) {
                    if (program.nodes[arg.tensor].dtype != width)
                        throw std::runtime_error("scalar operand storage mismatch");
                    node.inputs.push_back(arg.tensor);
                } else if (arg.constant && std::holds_alternative<double>(*arg.constant)) {
                    const size_t constant = append(
                        Node{
                            .op         = "constant64",
                            .shape      = {},
                            .attributes = {std::bit_cast<int64_t>(std::get<double>(*arg.constant))},
                            .dtype      = DType::F64});
                    // The device carries one constant width: an f32 operand is that constant
                    // narrowed into the width the operation is written at.
                    node.inputs.push_back(
                        width == DType::F32 ? append(
                                                  Node{
                                                      .op     = "cast_f32",
                                                      .shape  = {},
                                                      .inputs = {constant},
                                                      .dtype  = DType::F32})
                                            : constant);
                } else
                    throw std::runtime_error("scalar operand is unavailable");
            }
            return {
                .type   = width == DType::F32 ? ty::Type::Float32() : ty::Type::Float64(),
                .tensor = append(std::move(node))};
        }
        // The core's own slice node -- `:op/slice_sub`, the one node `t[a:b:s]` and
        // `slice(t, axis, a, b, s)` both build (design principles 5.4) -- is a view of one axis
        // of its input, mapped as the layout operators below are. It is no module's definition:
        // what it is comes from the core's table, where the tensor module publishes its index
        // declaration. The identity write of a concrete core view fixes the
        // result extents, including when the original graph declared an open rank.
        if (kind == Kind::CoreSlice) {
            const auto declared = core::OperatorTable::instance().find(id);
            if (!declared || !declared->pure)
                throw UnsupportedComputation("'slice' is not declared pure", uri());
            const auto extents = indexed ? indexed->extents() : std::nullopt;
            const auto source  = tensor::tensorFactsOf(args.at(0).type);
            if (!extents ||
                (source.dtype != ty::TypeCode::Float32 && source.dtype != ty::TypeCode::Int64)) {
                // A call the core's rule refuses is a defect of the program, and its reason is
                // what the program must hear; only a call that is right, whose shape this
                // backend cannot see, is the shape refusal below.
                const std::string why = coreRejection(id, args);
                if (!why.empty())
                    throw UnsupportedComputation(why, uri(), UnsupportedComputation::Reason::Shape);
                throw UnsupportedComputation(
                    "operator '" + uri() + "' needs a statically known f32 or i64 tensor result",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            }
            Node n{
                .op    = std::string(opcode),
                .shape = *extents,
                .dtype = *dtypeOfElementType(*source.dtype)};
            n.inputs   = {tensorValue(args.at(0))};
            n.indexing = indexed;
            try {
                (void)kernel::coreViewAddress(program, n, kernel::IndexExpr(0));
            } catch (const std::exception &e) {
                // The core's own refusal -- a negative coordinate, a map this backend cannot
                // emit an address for -- is not a defect of the program: the region stays on the
                // CPU, where the slice kernel takes the positions the declaration states. A
                // backward slice (a negative step) is one such map.
                throw UnsupportedComputation(
                    "slice is not a representable view: " + std::string(e.what()),
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            }
            auto *type = tensor::ops::tensorOf(*source.dtype, tensor::knownShape(*extents));
            return {.type = type, .tensor = append(std::move(n))};
        }
        // A type name applied to an array is the core's conversion (`std:op/atof` and its kin), no
        // module's definition. Converting to the element type the input already has does nothing;
        // any other element type would have to convert, which this backend cannot represent, so
        // the region stays on the CPU, where the kernel converts.
        if (kind == Kind::UnsupportedArrayConversion)
            throw UnsupportedComputation(
                "operator '" + uri() + "' needs a statically known f32 tensor result",
                uri(),
                UnsupportedComputation::Reason::Shape);
        if (kind == Kind::ArrayConversion) {
            ty::Type *inferred = knownResult != nullptr ? knownResult : coreResult(id, args);
            const tensor::TensorFacts result =
                inferred != nullptr ? tensor::tensorFactsOf(inferred) : tensor::TensorFacts{};
            if (inferred == nullptr || result.dtype != ty::TypeCode::Float32 ||
                !result.isStaticShape())
                throw UnsupportedComputation(
                    "operator '" + uri() + "' needs a statically known f32 tensor result",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            checkArrayConversion(args.at(0).type, result, uri());
            const size_t input = tensorValue(args.at(0));
            const Node &source = program.nodes[input];
            if (source.shape != tensor::extentsOf(*result.shape))
                throw std::runtime_error("array conversion shape mismatch");
            if (source.dtype == DType::F32)
                return {.type = inferred, .tensor = input};
            throw UnsupportedComputation(
                "element type conversion in '" + uri() + "' is not supported",
                uri(),
                UnsupportedComputation::Reason::Shape);
        }
        const auto *def = tensor::ops::OpRegistry::instance().find(id);
        if (!def || !def->traits.pure)
            throw UnsupportedComputation(
                "unsupported or effectful operator '" + uri() + "'",
                uri());
        if (kind == Kind::InversePermutation && args.size() == 2) {
            const auto input = tensorValue(args[0]);
            const auto rank  = program.nodes[input].shape.size();
            const auto list  = integerList(args[1]);
            if (!list || !std::holds_alternative<std::vector<int64_t>>(*list))
                throw UnsupportedComputation(
                    "permute_inverse requires a static permutation",
                    uri());
            const auto &permutation = std::get<std::vector<int64_t>>(*list);
            if (permutation.size() != rank)
                throw std::runtime_error("permute_inverse: permutation rank mismatch");
            std::vector<int64_t> inverse(rank, -1);
            for (size_t i = 0; i < rank; ++i) {
                const auto axis = permutation[i] < 0 ? permutation[i] + static_cast<int64_t>(rank)
                                                     : permutation[i];
                if (axis < 0 || static_cast<size_t>(axis) >= rank || inverse[axis] != -1)
                    throw std::runtime_error("permute_inverse: invalid permutation");
                inverse[axis] = static_cast<int64_t>(i);
            }
            static const auto permute = core::OperatorTable::instance().intern("tensor:permute");
            std::vector<Value> normalized{args[0], integerArray(inverse)};
            auto result = operation(permute, normalized, instance(permute, normalized));
            // Keep the original derivative contract and the physical view's contract.
            program.nodes[result.tensor].semantic = contract(permute);
            return result;
        }
        std::vector<ty::Type *> types;
        std::vector<std::optional<ConstArg>> constants;
        for (size_t i = 0; i < args.size(); ++i) {
            const auto &v = args[i];
            types.push_back(v.type);
            const bool embeddedTakeIndices = kind == Kind::Take && i == 1 && v.integerArrayInput &&
                                             v.integerArrayInput->embedded;
            if (integerListParameter(def, i) || embeddedTakeIndices)
                constants.push_back(integerList(v));
            else
                constants.push_back(v.constant);
        }
        // Static graph types have already run the module's resolver. Read their
        // core shape fact; only invocation specialization needs to infer again.
        auto inference = tensor::ops::InferContext(types, constants);
        if (kind == Kind::ShapeFill && def->elementFromCall)
            inference.withCallElement(tensor::tensorFactsOf(knownResult).dtype);
        auto inferred = knownResult && kind != Kind::Take && kind != Kind::ShapeFill
                            ? std::optional<ty::Type *>(knownResult)
                            : def->infer(inference);
        if (kind == Kind::WholeReduction && lowering->statedExtents)
            return composeTensorOperator("tensor:sum", {args.at(0)});
        if (inferred && kind == Kind::WholeReduction && opcode == "sum_all" &&
            (*inferred)->code() == ty::TypeCode::Int64 &&
            tensor::tensorFactsOf(args.at(0).type).dtype == ty::TypeCode::Bool) {
            return {
                .type   = *inferred,
                .tensor = append(
                    Node{
                        .op     = "sum_bool_all",
                        .inputs = {tensorValue(args[0])},
                        .dtype  = DType::I64})};
        }
        // A whole-tensor reduction answers in its elements' own type (design principles 7.3), so
        // the device accumulates in f64 and rounds into the annotation once: the reduction kernel
        // casts its f64 accumulator to the node's dtype, and `mean_all` divides by the count
        // there, which is the definition's own sum-then-divide. Only the two float widths this
        // device has are represented here. Bool counting uses its separate exact i64 path.
        if (inferred && kind == Kind::WholeReduction &&
            ((*inferred)->code() == ty::TypeCode::Float32 ||
             (*inferred)->code() == ty::TypeCode::Float64)) {
            const bool wide = (*inferred)->code() == ty::TypeCode::Float64;
            size_t input = tensorValue(args.at(0));
            return {
                .type   = *inferred,
                .tensor = append(
                    Node{
                        .op     = std::string(opcode),
                        .shape  = {},
                        .inputs = {input},
                        .dtype  = wide ? DType::F64 : DType::F32})};
        }
        const tensor::TensorFacts result =
            inferred ? tensor::tensorFactsOf(*inferred) : tensor::TensorFacts{};
        if (kind == Kind::LayerNorm)
            return lowerLayerNorm(
                args,
                inferred.value_or(nullptr),
                opcode == "layer_norm_grad",
                uri());
        if (kind == Kind::Softmax || kind == Kind::SoftmaxGradient) {
            const bool gradient = kind == Kind::SoftmaxGradient;
            const size_t arity  = gradient ? 2 : 1;
            const auto input    = tensor::tensorFactsOf(args.at(0).type);
            if (!inferred || args.size() < arity || args.size() > arity + 1 ||
                input.dtype != ty::TypeCode::Float32 || !input.isStaticShape() ||
                result.dtype != input.dtype || result.shape != input.shape)
                throw UnsupportedComputation(
                    "device softmax requires a shaped f32 tensor",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            const auto shape                      = tensor::extentsOf(*input.shape);
            const auto rank                       = static_cast<int64_t>(shape.size());
            const rt::DefinitionGraph *definition = nullptr;
            std::vector<Value> bound;
            // The gradient form carries the axis as an optional last argument and the other form as
            // the definition's second parameter, whose default is -1 ("the last axis"). A gradient
            // call that names no axis means the last one too, as the host kernel reads it
            // (reduction_ops.cpp#axisOrLast): the position is counted off the operand's rank here,
            // and the -1 the definition writes is resolved below rather than standing as a
            // sentinel a reader cannot tell from an axis that is out of range.
            int64_t axis = rank - 1;
            if (gradient) {
                if (args.size() > arity)
                    axis = integer(args.back());
            } else {
                std::string problem;
                definition =
                    context_ ? context_->definitions().definitionOf(id, &problem) : nullptr;
                if (!definition)
                    throw UnsupportedComputation(
                        "could not specialize the tensor softmax definition" +
                            (problem.empty() ? std::string{} : ": " + problem),
                        uri());
                bound = bindSoftmaxDefinition(*definition, args);
                if (bound.size() != 2)
                    throw UnsupportedComputation("unexpected softmax definition signature", uri());
                axis = integer(bound[1]);
            }
            if (axis < -rank || axis >= rank)
                throw UnsupportedComputation(
                    "softmax axis is out of bounds",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            if (gradient) {
                const auto dy = tensor::tensorFactsOf(args[1].type);
                if (dy.shape != input.shape || dy.dtype != input.dtype)
                    throw UnsupportedComputation(
                        "softmax gradient requires equally shaped f32 operands",
                        uri(),
                        UnsupportedComputation::Reason::Shape);
                return {
                    .type   = *inferred,
                    .tensor = append(
                        Node{
                            .op         = std::string(opcode),
                            .shape      = shape,
                            .inputs     = {tensorValue(args[0]), tensorValue(args[1])},
                            .attributes = {axis < 0 ? axis + rank : axis}})};
            }

            // Specialize the canonical Tensor definition for this invocation. Its empty-input
            // arm is an alias; the other arm uses the declared max, exp, sum and divide laws.
            return call(
                definition->graph,
                {},
                bound,
                {},
                definition->program != nullptr ? rt::frozenResourceOwner(*definition->program)
                                               : rt::ResourceOwner{});
        }
        if (kind == Kind::CrossEntropyLabels) {
            const bool grad   = opcode == "ce_labels_grad";
            const auto logits = tensor::tensorFactsOf(args.at(0).type);
            const auto labels = tensor::tensorFactsOf(args.at(1).type);
            if (!inferred || args.size() != (grad ? 3u : 2u) ||
                logits.dtype != ty::TypeCode::Float32 || !logits.isStaticShape() ||
                logits.shape->size() != 2 || labels.dtype != ty::TypeCode::Int64 ||
                !labels.isStaticShape() || labels.shape->size() != 1 ||
                (grad && (args[2].type->code() != ty::TypeCode::Float64 ||
                          result.dtype != logits.dtype || result.shape != logits.shape)) ||
                (!grad && (*inferred)->code() != ty::TypeCode::Float64))
                throw UnsupportedComputation(
                    "class-label loss requires shaped f32 logits, an i64 label vector and f64 dy "
                    "for its gradient",
                    uri(),
                    UnsupportedComputation::Reason::Shape);

            const auto shape = tensor::extentsOf(*logits.shape);
            Node stage{
                .op     = std::string(opcode),
                .shape  = grad ? shape : Shape{shape.front()},
                .inputs = {tensorValue(args[0]), tensorValue(args[1])},
                .dtype  = grad ? DType::F32 : DType::F64};
            if (grad) {
                stage.inputs.push_back(materialize(args[2], "class-label loss gradient scale"));
                return {.type = *inferred, .tensor = append(std::move(stage))};
            }
            const auto rows = append(std::move(stage));
            return {
                .type = *inferred,
                .tensor =
                    append(Node{.op = "ce_labels_mean", .inputs = {rows}, .dtype = DType::F64})};
        }
        // A position is a tensor of indices, so an i64 result is as statically known as an f32 one.
        // The node carries the element type it was inferred with; nothing is read at f32 width.
        const bool positionalResult = kind == Kind::PositionReduction;
        const bool carriesInteger   = kind == Kind::View || kind == Kind::Reshape ||
                                      kind == Kind::CastLike || kind == Kind::Take ||
                                      kind == Kind::Fill;
        const bool supportedType = kind == Kind::Comparison ? result.dtype == ty::TypeCode::Bool
                                   : result.dtype == ty::TypeCode::Int64
                                       ? positionalResult || carriesInteger
                                       : !positionalResult && result.dtype == ty::TypeCode::Float32;
        if (!supportedType || !result.isStaticShape())
            throw UnsupportedComputation(
                "operator '" + uri() + "' needs a statically known f32 tensor result",
                uri(),
                UnsupportedComputation::Reason::Shape);
        Node n{
            .op    = std::string(opcode),
            .shape = tensor::extentsOf(*result.shape),
            .dtype = *dtypeOfElementType(*result.dtype)};
        if (kind == Kind::Comparison) {
            if (args.size() != 2 || !indexed)
                throw UnsupportedComputation(
                    "comparison requires a concrete core index instance",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            const auto lhs = tensor::tensorFactsOf(args[0].type).dtype;
            const auto rhs = tensor::tensorFactsOf(args[1].type).dtype;
            const auto width =
                opcode == "strict_eq" && lhs == ty::TypeCode::Int64 && rhs == ty::TypeCode::Int64
                    ? DType::I64
                    : DType::F32;
            if (width == DType::F32 && lhs != ty::TypeCode::Float32 && rhs != ty::TypeCode::Float32)
                throw UnsupportedComputation(
                    "comparison without f32 operands needs an i64 strict equality",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            n.inputs = {
                comparisonValue(args[0], width, uri()),
                comparisonValue(args[1], width, uri())};
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        if (kind == Kind::Select) {
            if (args.size() != 3 || !indexed ||
                tensor::tensorFactsOf(args[0].type).dtype != ty::TypeCode::Bool)
                throw UnsupportedComputation(
                    "where requires a boolean mask and a concrete broadcast map",
                    uri());
            n.inputs = {
                tensorValue(args[0]),
                comparisonValue(args[1], DType::F32, uri()),
                comparisonValue(args[2], DType::F32, uri())};
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        if (kind == Kind::Take) {
            if (args.size() != 2 || !indexed)
                throw UnsupportedComputation(
                    "take requires a concrete core index instance",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            n.inputs = {tensorValue(args[0]), tensorValue(args[1])};
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        if (kind == Kind::SumTo) {
            n.inputs = {tensorValue(args.at(0))};
            if (program.nodes[n.inputs[0]].shape == n.shape)
                return {.type = *inferred, .tensor = n.inputs[0]};
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        // `cast_like` reads its shape from the source and its element width from `like`.
        if (kind == Kind::CastLike) {
            checkArrayConversion(args.at(0).type, result, uri(), true);
            n.inputs           = {tensorValue(args.at(0))};
            const Node &source = program.nodes[n.inputs[0]];
            if (source.shape != n.shape)
                throw std::runtime_error(n.op + " shape mismatch");
            if (source.dtype == n.dtype)
                return {.type = *inferred, .tensor = n.inputs[0]};
            if (source.dtype == DType::Bool && n.dtype == DType::F32) {
                n.op = "cast_bool_f32";
                return {.type = *inferred, .tensor = append(std::move(n))};
            }
            throw UnsupportedComputation(
                "element type conversion in '" + n.op + "' is not supported",
                uri(),
                UnsupportedComputation::Reason::Shape);
        }
        if (kind == Kind::View) {
            n.inputs   = {tensorValue(args.at(0))};
            n.op       = "reindex";
            n.indexing = indexed;
            if (!n.indexing)
                throw UnsupportedComputation(
                    "view operator lacks a concrete core index instance",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            (void)kernel::coreViewAddress(program, n, kernel::IndexExpr(0));
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        if (kind == Kind::Fill || kind == Kind::ShapeFill) {
            // These source operators do not yet declare index instances. Their
            // scalar-fill physical primitive reads the one embedded constant.
            size_t input;
            if (n.op == "full")
                input = materialize(args.at(1), "tensor fill value");
            else if (n.dtype == DType::I64)
                input = append(
                    Node{
                        .op          = "input",
                        .integerData = {n.op == "ones_like" ? 1 : 0},
                        .dtype       = DType::I64});
            else
                input = append(Node{.op = "input", .data = {n.op == "ones_like" ? 1.0f : 0.0f}});
            n.op     = "reindex";
            n.inputs = {input};
            n.strides.assign(n.shape.size(), 0);
            return {.type = *inferred, .tensor = append(std::move(n))};
        }
        if (kind == Kind::MatmulGradient) {
            const auto a = program.nodes[tensorValue(args.at(1))].shape;
            const auto b = program.nodes[tensorValue(args.at(2))].shape;
            if (a.size() < 2 || b.size() < 2)
                throw UnsupportedComputation(
                    "tiles matmul gradient requires rank >= 2",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            const bool left = n.op == "matmul_grad_lhs";
            Value lhs = args[1], rhs = args[2], dy = args[0];
            if (!left && b.size() == 2) {
                // Match the Tensor CPU gradient's canonical GEMM: a shared RHS
                // accumulates over batch and row in one ascending FMA chain.
                // Per-batch GEMMs followed by sum_to would round differently.
                const auto rows =
                    static_cast<int64_t>(elements(a) / std::max<int64_t>(a.back(), 1));
                lhs =
                    composeTensorOperator("tensor:reshape", {lhs, integerArray({rows, a.back()})});
                dy = composeTensorOperator("tensor:reshape", {dy, integerArray({rows, b.back()})});
            }
            auto transposed = composeTensorOperator("tensor:transpose", {left ? rhs : lhs});
            auto product    = composeTensorOperator(
                "tensor:matmul",
                left ? std::vector<Value>{dy, transposed} : std::vector<Value>{transposed, dy});
            // `sum_to` takes the target extents, not the operand they belong to, and
            // the tiles compiler already holds those extents: the shape of the operand the fused
            // product is the cotangent of. Writing them as the list keeps the reduction a
            // leading-axis one and reads no value for its shape.
            return composeTensorOperator("tensor:sum_to", {product, integerArray(left ? a : b)});
        }
        if (kind == Kind::Unary) {
            n.inputs = {tensorValue(args.at(0))};
        } else if (kind == Kind::Binary || kind == Kind::Matmul) {
            n.inputs = {tensorValue(args.at(0)), tensorValue(args.at(1))};
            if (n.op == "gelu_grad" && (program.nodes[n.inputs[0]].shape != n.shape ||
                                        program.nodes[n.inputs[1]].shape != n.shape))
                throw UnsupportedComputation(
                    "gelu gradient requires equally shaped f32 tensors",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
            if (kind == Kind::Matmul && (program.nodes[n.inputs[0]].shape.size() < 2 ||
                                         program.nodes[n.inputs[1]].shape.size() < 2))
                throw UnsupportedComputation(
                    "tiles matmul requires tensors with rank >= 2",
                    uri(),
                    UnsupportedComputation::Reason::Shape);
        } else if (kind == Kind::AxisReduction || kind == Kind::PositionReduction) {
            n.inputs          = {tensorValue(args.at(0))};
            int64_t axis      = integer(args.at(1));
            const auto &shape = program.nodes[n.inputs[0]].shape;
            if (axis < 0)
                axis += static_cast<int64_t>(shape.size());
            if (axis < 0 || size_t(axis) >= shape.size())
                throw std::runtime_error("reduction axis out of bounds");
            if (n.op == "max_axis" && shape[axis] == 0)
                throw std::runtime_error("max over an empty axis");
            n.attributes = {axis};
        } else if (kind == Kind::Reshape) {
            n.inputs = {tensorValue(args.at(0))};
            if (elements(program.nodes[n.inputs[0]].shape) != elements(n.shape))
                throw std::runtime_error("reshape changes the number of elements");
        } else {
            throw UnsupportedComputation("no CUDA lowering for '" + uri() + "'", uri());
        }
        return {.type = *inferred, .tensor = append(std::move(n))};
    }
};
} // namespace

bool planAttribute(core::OperId oper, size_t index) {
    const auto *recipe = operatorLowering(oper);
    if (!recipe || !recipe->supported())
        return false;
    if (index < 64 && (recipe->staticOperands & (uint64_t{1} << index)) != 0)
        return true;
    const auto *definition = tensor::ops::OpRegistry::instance().find(oper);
    if (!definition || index >= definition->params.size())
        return false;
    using Kind      = tensor::ops::ParamKind;
    const auto kind = definition->params[index].kind;
    return kind == Kind::Int || kind == Kind::IntArray || kind == Kind::Bool;
}

std::optional<rt::gc_node_ref_t>
integerListPlanInput(const rt::GCGraph &graph, rt::gc_node_ref_t node) {
    if (graph.node(node)->kind != rt::GCNodeKind::Oper)
        return std::nullopt;
    const auto oper      = graph.nodeBodyAs<rt::GCOperBody>(node)->oper;
    const auto *consumer = operatorLowering(oper);
    if (!consumer || !consumer->supported())
        return std::nullopt;
    const auto inputs      = rt::kernelArgumentsOf(graph, node).norm;
    const auto *definition = tensor::ops::OpRegistry::instance().find(oper);
    if (!inputs.empty() && integerListParameter(definition, 0))
        return inputs.front();
    if (inputs.size() != 2 || !integerListParameter(definition, 1) || inputs[0] == inputs[1])
        return std::nullopt;
    return inputs[1];
}

std::optional<rt::gc_node_ref_t>
shapeQueryForPlanAttribute(const rt::GCGraph &graph, rt::gc_node_ref_t node) {
    const auto recipe = [&](rt::gc_node_ref_t id) -> const OperatorLowering * {
        const auto *entry = graph.node(id);
        return entry && entry->kind == rt::GCNodeKind::Oper
                   ? operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(id)->oper)
                   : nullptr;
    };
    const auto attribute = integerListPlanInput(graph, node);
    if (!attribute)
        return std::nullopt;
    const auto query     = *attribute;
    const auto *producer = recipe(query);
    if (!producer || producer->kind != LoweringKind::StaticQuery || producer->opcode != "shape" ||
        query == graph.outputNodeRef() || query == graph.exitNodeRef() ||
        query == graph.returnNodeRef())
        return std::nullopt;
    const auto users     = graph.view().successors(query, camel::graph::EdgeKind::Data);
    const auto arguments = rt::kernelArgumentsOf(graph, query);
    if (users.size() != 1 || users.front() != node || !arguments.with.empty() ||
        arguments.norm.size() != 1 ||
        !supportsParameterLeaf(graph.node(arguments.norm.front())->dataType(), false))
        return std::nullopt;
    return query;
}

bool supportsAdamParameter(ty::Type *type) { return supportsAdamTree(type); }

std::optional<rt::gc_node_ref_t>
staticIndexSource(const rt::GCGraph &graph, rt::gc_node_ref_t node, bool requireInRange) {
    const auto recipe = [&](rt::gc_node_ref_t id) -> const OperatorLowering * {
        if (graph.node(id)->kind != rt::GCNodeKind::Oper)
            return nullptr;
        return operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(id)->oper);
    };
    const auto *read = recipe(node);
    if (!read || read->kind != LoweringKind::StaticShapeIndex ||
        graph.node(node)->dataType() != ty::Type::Int64())
        return std::nullopt;
    const auto index = rt::kernelArgumentsOf(graph, node);
    if (!index.with.empty() || index.norm.size() != 2 ||
        graph.node(index.norm[1])->dataType() != ty::Type::Int64())
        return std::nullopt;
    const auto position = graph.view().constantOf(index.norm[1]);
    if (!position)
        return std::nullopt;
    const auto query = index.norm.front();
    const auto at    = td::fromSlot<td::Int64>(*position);
    // The type folder can replace a shape query with a literal before region analysis. Prove
    // a compile-time read from the stored value itself, without inferring how it was produced.
    if (const auto literal = graph.view().constantOf(query)) {
        const auto *type = graph.node(query)->dataType();
        if (!type || type->code() != ty::TypeCode::Array)
            return std::nullopt;
        const auto *array = td::fromSlot<Array *>(*literal);
        if (!array || array->rank() != 1 || array->dtype() != ty::TypeCode::Int64 ||
            (array->block() && array->block()->device().device_type != core::array::kDLCPU))
            return std::nullopt;
        if (requireInRange && (at < 0 || static_cast<uint64_t>(at) >= array->numel()))
            return std::nullopt;
        return query;
    }
    const auto *shape = recipe(query);
    if (!shape || shape->kind != LoweringKind::StaticQuery || shape->opcode != "shape")
        return std::nullopt;
    if (requireInRange) {
        const auto source = rt::kernelArgumentsOf(graph, query);
        if (!source.with.empty() || source.norm.size() != 1)
            return std::nullopt;
        const auto facts = tensor::tensorFactsOf(graph.node(source.norm.front())->dataType());
        if (!facts.shape || at < 0 || static_cast<uint64_t>(at) >= facts.shape->size())
            return std::nullopt;
    }
    return query;
}

std::optional<size_t> runtimeShapeOperand(
    const rt::GCGraph &graph, rt::gc_node_ref_t id,
    std::span<const rt::gc_node_ref_t> metadataInputs) {
    if (graph.node(id)->kind != rt::GCNodeKind::Oper)
        return std::nullopt;
    const auto oper     = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
    const auto inputs   = rt::kernelArgumentsOf(graph, id).norm;
    const auto metadata = integerListPlanInput(graph, id);
    const auto *recipe  = operatorLowering(oper);
    // A stated extent is a checked value. When its equality with the data operand
    // cannot be established for every call, the ordinary graph performs the check
    // at its original point, including on calls that select an untaken arm.
    if (recipe && recipe->statedExtents) {
        if (inputs.size() != 2 * recipe->statedExtents)
            return 0;
        for (size_t i = 0; i < recipe->statedExtents; ++i) {
            const size_t position = i + recipe->statedExtents;
            const auto shape      = inputs[position];
            if (const auto slot = graph.view().constantOf(shape)) {
                const auto literal  = tensor::ops::constArgOf(*slot, graph.node(shape)->dataType());
                const auto extents  = literal ? std::get_if<Shape>(&*literal) : nullptr;
                const auto dataType = graph.node(inputs[i])->dataType();
                const auto data     = tensor::tensorFactsOf(dataType);
                if (extents &&
                    ((!deviceArrayType(dataType) && extents->empty()) ||
                     (data.isStaticShape() && *extents == tensor::extentsOf(*data.shape))))
                    continue;
                return position;
            }
            if (graph.node(shape)->kind != rt::GCNodeKind::Oper)
                return position;
            const auto *producer = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(shape)->oper);
            const auto source    = graph.normInputsOf(shape);
            if (!producer || producer->kind != LoweringKind::StaticQuery ||
                producer->opcode != "shape" || source.size() != 1)
                return position;
            if (source.front() == inputs[i])
                continue;
            const auto lhs = tensor::tensorFactsOf(graph.node(source.front())->dataType());
            const auto rhs = tensor::tensorFactsOf(graph.node(inputs[i])->dataType());
            if (!lhs.isStaticShape() || !rhs.isStaticShape() || lhs.shape != rhs.shape)
                return position;
        }
    }
    for (size_t i = 0; i < inputs.size(); ++i) {
        const bool stated = recipe && recipe->statedExtents && i >= recipe->statedExtents;
        if (!planAttribute(oper, i) || graph.view().constantOf(inputs[i]) ||
            shapeQueryForPlanAttribute(graph, id) == inputs[i] ||
            ((metadata == inputs[i] || stated) &&
             std::ranges::find(metadataInputs, inputs[i]) != metadataInputs.end()))
            continue;
        return i;
    }
    return std::nullopt;
}

// A terminal reader of a loop whose delivered sequence is read only by terminal readers. Such a
// reader asks the core's question rather than reading the sequence; the region pass must leave it
// on the host, because the loop it reads carries only states and has no device sequence to read.
bool terminalReaderOfTerminalLoop(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, rt::gc_node_ref_t id,
    camel::facts::Store &facts) {
    const auto shape = rt::shapeOfOperation(graph, id);
    if (shape != camel::ops::OperShape::LastElement && shape != camel::ops::OperShape::LengthOnly &&
        shape != camel::ops::OperShape::Emptiness)
        return false;
    const auto norm = graph.normInputsOf(id);
    if (norm.size() != 1)
        return false;
    const auto sequence = norm.front();
    const auto *source  = graph.node(sequence);
    if (source == nullptr)
        return false;
    rt::gc_node_ref_t loop = sequence;
    if (source->kind != rt::GCNodeKind::Loop) {
        if (source->kind != rt::GCNodeKind::Oper)
            return false;
        const auto read = rt::memberReadOf(graph, sequence);
        if (!read || read->kind != rt::MemberKind::TupleIndex)
            return false;
        const auto *loopNode = graph.node(read->value);
        if (loopNode == nullptr || loopNode->kind != rt::GCNodeKind::Loop)
            return false;
        const rt::LoopView view(graph, read->value);
        const auto *valueType = view.valueType();
        if (valueType == nullptr || valueType->code() != ty::TypeCode::Tuple)
            return false;
        const auto *tuple  = static_cast<const ty::TupleType *>(valueType);
        const size_t parts = tuple->size();
        const size_t collections =
            std::min<size_t>(graph.loopCollectionCountOf(read->value), parts);
        if (read->place < parts - collections)
            return false;
        loop = read->value;
    }
    rt::terminal_readers_detail::SequenceFactReader reader(&graph, nullptr, &facts);
    const auto calleeOf = [&](const rt::GCGraph &at,
                              rt::gc_node_ref_t node) -> const rt::GCGraph * {
        return graphs.callee ? dynamic_cast<const rt::GCGraph *>(graphs.callee(at, node)) : nullptr;
    };
    return rt::terminal_readers_detail::loopDeliveredSequenceIsTerminalWith(
        graph,
        calleeOf,
        reader,
        loop);
}

std::string operatorEligibility(
    const rt::ResourceOwner &graphs, const std::shared_ptr<camel::core::context::Context> &context,
    const rt::GCGraph &graph, rt::gc_node_ref_t id, camel::facts::Store &facts,
    bool invocationShapes, std::span<const rt::gc_node_ref_t> metadataInputs) {
    using Kind           = LoweringKind;
    const auto *lowering = operatorLowering(graph.nodeBodyAs<rt::GCOperBody>(id)->oper);
    if (!lowering || !lowering->supported())
        return "unsupported_operator";
    if (lowering->kind == Kind::StaticQuery)
        return "static_query";
    if (lowering->kind == Kind::StaticShapeIndex) {
        const auto source = staticIndexSource(graph, id);
        if (!source)
            return "unsupported_operator";
        if (graph.view().constantOf(*source) &&
            staticIndexSource(graph, id, /*requireInRange=*/true))
            return {};
        return "static_query";
    }
    if (runtimeShapeOperand(graph, id, metadataInputs))
        return std::string(runtimeShapeDependency);

    const auto narrow = [](const tensor::TensorFacts &value) {
        return value.dtype == ty::TypeCode::Float16 || value.dtype == ty::TypeCode::BFloat16;
    };
    auto *outputType  = graph.node(id)->dataType();
    const auto output = tensor::tensorFactsOf(outputType);
    if (narrow(output))
        return "device_element_kernel_missing";

    // Reuse the direct compiler's shape and index validation, with payloads deferred.
    // Embedded scalar and list attributes have their actual values in either path.
    core::mm::NoCollectionScope noCollection;
    Compiler compiler(facts, graphs, context);
    std::vector<Value> args;
    try {
        checkAttributeFates(graph, id);
        const auto inputs = rt::kernelArgumentsOf(graph, id).norm;
        if (optimizerTreeRecipe(lowering->kind) || lowering->kind == Kind::AdamRatesStep) {
            const bool sgd     = lowering->kind == Kind::Sgd;
            const bool rates   = lowering->kind == Kind::AdamRatesStep;
            const size_t arity = rates                                   ? 6
                                 : sgd                                   ? 3
                                 : lowering->kind == Kind::AdamZeroTrees ? 1
                                                                         : 4;
            const bool flatAdamRates =
                lowering->kind == Kind::AdamUpdateTrees && inputs.size() == 9;
            if ((inputs.size() != arity && !flatAdamRates) ||
                (!rates && !(sgd ? supportsSgdTree(outputType) : supportsAdamTree(outputType))))
                return "unsupported_index_contract";
            if (sgd) {
                const auto rate = deviceScalarDType(graph.node(inputs[2])->dataType());
                if (rate != DType::F32 && rate != DType::F64)
                    return "unsupported_index_contract";
            }
            bool allStatic = true;
            for (auto input : inputs) {
                auto *type = graph.node(input)->dataType();
                if (!supportsRuntimeParameter(type))
                    return "unsupported_index_contract";
                allStatic &= supportsStaticParameter(type);
            }
            if (!allStatic)
                return invocationShapes ? std::string{} : "unresolved_type";
            for (auto input : inputs)
                args.push_back(compiler.parameterPlaceholder(graph.node(input)->dataType()));
            const auto result = compiler.lowerOperator(graph, id, args);
            forEachValueLeaf(result, [&](const Value &leaf) {
                compiler.program.outputs.push_back(leaf.tensor);
            });
            validate(compiler.program, InputBindings::Deferred);
            return {};
        }
        const auto oper        = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
        const auto *definition = tensor::ops::OpRegistry::instance().find(oper);
        if ((lowering->kind == Kind::CastLike || lowering->kind == Kind::ArrayConversion) &&
            !inputs.empty()) {
            checkArrayConversion(
                graph.node(inputs.front())->dataType(),
                output,
                std::string(core::OperatorTable::instance().uri(oper)),
                lowering->kind == Kind::CastLike);
        }
        if (!output.isStaticShape() &&
            (!invocationShapes || !supportsParameterLeaf(outputType, false)))
            return "unresolved_type";
        const auto shapeOfInput =
            invocationShapes ? shapeQueryForPlanAttribute(graph, id) : std::nullopt;
        const auto metadata = invocationShapes ? integerListPlanInput(graph, id) : std::nullopt;
        bool deferred       = false;
        // A stated spelling's two trailing extents are type-only operands (`typeOnlyOperands`): the
        // base operator's kernel reads its two data operands, and the extents never leave the
        // types, so they are not inspected as values here either.
        const size_t dataInputs = (lowering->kind == Kind::Binary || lowering->kind == Kind::Matmul)
                                      ? std::min<size_t>(2, inputs.size())
                                      : inputs.size();
        for (size_t i = 0; i < dataInputs; ++i) {
            const auto ref = inputs[i];
            if (shapeOfInput == ref || (metadata == ref && std::ranges::find(metadataInputs, ref) !=
                                                               metadataInputs.end())) {
                deferred = true;
                continue;
            }
            const auto *node = graph.node(ref);
            auto *type       = node->dataType();
            const auto input = tensor::tensorFactsOf(type);
            if (!type)
                return "unresolved_input_type";
            if (narrow(input))
                return "device_element_kernel_missing";
            const bool isTensor = deviceArrayType(type);
            if (isTensor && input.dtype == ty::TypeCode::Float64)
                return "unsupported_index_contract";
            if (node->kind == rt::GCNodeKind::Data && node->dataIndex < 0 &&
                (!isTensor || input.dtype == ty::TypeCode::Int32 ||
                 input.dtype == ty::TypeCode::Int64)) {
                args.push_back(
                    compiler.host(graph.staticArea()->get<slot_t>(size_t(-node->dataIndex)), type));
                continue;
            }
            if (invocationShapes) {
                if (isTensor && input.shape && input.shape->size() < 2 &&
                    (lowering->kind == Kind::Matmul || lowering->kind == Kind::MatmulGradient))
                    return "matrix_rank";
            }
            if (!input.isStaticShape()) {
                if (!invocationShapes || !supportsParameterLeaf(type, false))
                    return "unresolved_input_type";
                deferred = true;
                continue;
            }
            const bool integerEpsilon = lowering->kind == Kind::LayerNorm &&
                                        i == (lowering->opcode == "layer_norm_grad" ? 4u : 3u);
            if (input.dtype == ty::TypeCode::Int64 && isTensor) {
                if (integerListParameter(definition, i))
                    return "unresolved_index_instance";
            } else if (
                input.dtype != ty::TypeCode::Float32 && type->code() != ty::TypeCode::Float64 &&
                !(isTensor && input.dtype == ty::TypeCode::Bool) &&
                !(type->code() == ty::TypeCode::Int64 &&
                  (lowering->kind == Kind::ScalarIdentity ||
                   lowering->kind == Kind::IntegerToDouble || lowering->kind == Kind::Comparison ||
                   integerEpsilon))) {
                return "unresolved_index_instance";
            }
            args.push_back(compiler.placeholder(type));
        }
        if (deferred)
            return {};
        const auto result = compiler.lowerOperator(graph, id, args);
        if (result.tensor == SIZE_MAX)
            return "static_query";
        compiler.program.outputs.push_back(result.tensor);
        validate(compiler.program, InputBindings::Deferred);
    } catch (const UnsupportedComputation &error) {
        return error.reason() == UnsupportedComputation::Reason::Operator && !error.oper().empty()
                   ? "semantic_declaration"
                   : "unsupported_index_contract";
    } catch (const std::runtime_error &) {
        return "unsupported_index_contract";
    } catch (const std::invalid_argument &) {
        return "unsupported_index_contract";
    }
    return {};
}

// Read-only capability probing uses the very same recurrence compiler with deferred
// boundary inputs. It creates no graph, function, CUDA context, or retained GC reference.
std::string loopEligibility(
    const rt::ResourceOwner &graphs, const std::shared_ptr<camel::core::context::Context> &context,
    const rt::GCGraph &graph, rt::gc_node_ref_t id, camel::facts::Store &facts) {
    try {
        Compiler compiler(facts, graphs, context);
        Frame frame{.graph = const_cast<rt::GCGraph *>(&graph)};
        const rt::LoopView view(graph, id);
        if ((view.kind() != core::LoopKind::For && view.kind() != core::LoopKind::While) ||
            view.stateCount() == 0 || view.collectionCount())
            return "unsupported_loop_form";
        for (size_t i = 0; i < view.stateCount(); ++i) {
            const auto ref = view.initialState(i);
            frame.values.emplace(ref, compiler.parameterPlaceholder(graph.node(ref)->dataType()));
        }
        const std::vector<rt::gc_node_ref_t> outerRefs = view.externalInputs(false);
        for (auto ref : outerRefs)
            frame.values.emplace(ref, compiler.parameterPlaceholder(graph.node(ref)->dataType()));
        (void)compiler.loop(frame, id);
        return {};
    } catch (const UnsupportedComputation &) {
        return "unsupported_loop_body_or_domain";
    }
}

static Program compileInputs(
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    camel::core::context::Context &context, bool fromTypes,
    std::span<ty::Type *const> parameterTypes = {}) {
    if (!function || !function->graph())
        throw std::runtime_error("expected a function graph");
    ++extractions;
    Compiler c(facts, function, context.shared_from_this());
    const auto metadata = shapeParameters(function, facts);
    for (auto port : function->graph()->normPorts())
        c.program.parameterTypesOnly.push_back(readsOnlyArrayType(*function->graph(), port));
    std::vector<Value> with, norm;
    if (auto *closure = function->tuple()) {
        const auto *types = function->tupleType();
        if (!types)
            throw std::runtime_error("closure type is missing");
        for (size_t i = 0; i < closure->size(); ++i)
            with.push_back(c.host(closure->get<slot_t>(i), types->typeAt(i), true));
    }
    if (fromTypes) {
        if (!with.empty() || !metadata.empty())
            throw UnsupportedComputation(
                "type-only compilation requires a closure-free region without host shape lists");
        auto *signature = function->graph()->funcType();
        if (!parameterTypes.empty() && parameterTypes.size() != signature->normTypesCount())
            throw std::logic_error("region template argument count mismatch");
        for (size_t i = 0; i < signature->normTypesCount(); ++i)
            norm.push_back(c.parameterPlaceholder(
                parameterTypes.empty() ? signature->normTypeAt(i) : parameterTypes[i]));
    } else {
        const auto markInvocation = [&](const auto &self, Value &value) -> void {
            value.invocationValue = true;
            for (auto &field : value.fields)
                self(self, field);
        };
        for (size_t i = 0; i < arguments.size(); ++i) {
            const auto &a = arguments[i];
            if (std::ranges::find(metadata, i) != metadata.end()) {
                const auto *array =
                    deviceArrayType(a.type) ? td::fromSlot<Array *>(a.value) : nullptr;
                if (!array || array->dtype() != ty::TypeCode::Int64 || array->rank() != 1 ||
                    !array->isCompact() ||
                    (array->block() && array->block()->device().device_type != core::array::kDLCPU))
                    throw UnsupportedComputation("shape metadata requires a host i64 vector");
                norm.push_back(c.host(a.value, a.type));
                continue;
            }
            auto value = c.host(a.value, a.type, true, c.program.parameterTypesOnly[i]);
            markInvocation(markInvocation, value);
            norm.push_back(std::move(value));
        }
    }
    auto out = c.call(function->graph(), {}, norm, with);
    c.program.outputs.clear();
    auto collect = [&](auto &&self, const Value &value) -> void {
        // A closure may leave an inner call during specialization. Only the
        // device program's final result must fit the numeric output ABI.
        if (value.function)
            throw UnsupportedComputation("a closure cannot be a Tiles device result");
        if (value.tensor != SIZE_MAX) {
            c.program.outputs.push_back(value.tensor);
        } else if (value.integerArrayInput) {
            c.program.outputs.push_back(c.tensorValue(value));
        } else if (
            value.constant && (std::holds_alternative<double>(*value.constant) ||
                               (value.type && value.type->code() == ty::TypeCode::Int64 &&
                                std::holds_alternative<int64_t>(*value.constant)))) {
            c.program.outputs.push_back(c.append(c.constantNode(value)));
        } else if (
            value.type &&
            (value.type->code() == ty::TypeCode::Tuple ||
             value.type->code() == ty::TypeCode::Struct) &&
            !value.fields.empty()) {
            for (const auto &field : value.fields)
                self(self, field);
        } else {
            throw std::runtime_error(
                "tiles result must contain tensors or scalars in nonempty aggregates");
        }
    };
    collect(collect, out);
    for (auto position : metadata) {
        const auto &list = norm.at(position).integerArrayInput;
        if (!list || list->node != SIZE_MAX)
            throw std::logic_error("a host shape list escaped into a device payload");
    }
    for (const auto &parameter : norm) {
        const auto start = c.program.parameterInputs.size();
        forEachValueLeaf(parameter, [&](const Value &value) {
            const size_t node =
                value.integerArrayInput ? value.integerArrayInput->node : value.tensor;
            if (node != SIZE_MAX)
                c.program.parameterInputs.push_back(node);
        });
        c.program.parameterInputCounts.push_back(c.program.parameterInputs.size() - start);
    }
    generate(c.program, {}, fromTypes ? InputBindings::Deferred : InputBindings::Required);
    return std::move(c.program);
}
Program compile(
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    camel::core::context::Context &context) {
    return compileInputs(function, arguments, facts, context, false);
}
size_t compilationExtractions() { return extractions; }
Program compileRegionTemplate(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context,
    std::span<ty::Type *const> parameterTypes) {
    return compileInputs(function, {}, facts, context, true, parameterTypes);
}
void bindRegionArguments(
    Program &program, const std::vector<Argument> &arguments, camel::facts::Store &facts) {
    if (arguments.size() != program.parameterInputCounts.size())
        throw std::runtime_error("compiled region argument count changed");
    // Reuse the ordinary input snapshot implementation; no graph node, operator
    // instantiation, inference, scheduling or source generation is visited here. It asks no
    // type rule, so it takes no context: a compiler with no rule to ask says so rather than
    // answering from another context's.
    Compiler bindings(facts, rt::ResourceOwner{}, nullptr);
    std::vector<size_t> sources;
    sources.reserve(program.parameterInputs.size());
    for (size_t i = 0; i < arguments.size(); ++i) {
        const auto &argument = arguments[i];
        const auto end       = sources.size() + program.parameterInputCounts[i];
        const auto value =
            bindings.host(argument.value, argument.type, true, program.parameterTypesOnly.at(i));
        forEachValueLeaf(value, [&](const Value &leaf) {
            if (sources.size() == end)
                throw std::runtime_error("compiled region argument leaf count changed");
            if (leaf.tensor == SIZE_MAX && !leaf.integerArrayInput)
                throw std::runtime_error("compiled region requires tensor or scalar input");
            const size_t source = leaf.integerArrayInput ? bindings.tensorValue(leaf) : leaf.tensor;
            const auto &input   = bindings.program.nodes.at(source);
            const auto &target  = program.nodes.at(program.parameterInputs.at(sources.size()));
            if (input.shape != target.shape || input.dtype != target.dtype)
                throw std::runtime_error("compiled region input shape or dtype changed");
            sources.push_back(source);
        });
        if (sources.size() != end)
            throw std::runtime_error("compiled region argument leaf count changed");
    }
    for (size_t i = 0; i < sources.size(); ++i) {
        auto &input        = bindings.program.nodes.at(sources[i]);
        auto &target = program.nodes.at(program.parameterInputs[i]);
        target.data        = std::move(input.data);
        target.integerData = std::move(input.integerData);
        target.boolData    = std::move(input.boolData);
        target.scalarBits = input.scalarBits;
        target.resident   = std::move(input.resident);
    }
    // Allocation needs depend on host versus resident ownership. The compiled
    // launches and arithmetic are immutable; only this invocation owns inputs.
    planStorage(program);
}
} // namespace camel::tiles
