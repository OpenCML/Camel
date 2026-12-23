// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * ONNX graph construction and value helpers for the exporter (see emitter.h).
 */

#include "emitter.h"

#include "capability.h"

#include "../tensor/dtype.h"
#include "../tensor/interop.h"
#include "../tensor/ops/support.h"
#include "../tensor/tensor.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <unordered_set>

namespace camel::onnx {

using tensor::Array;
using tensor::ops::ConstArg;
using tensor::ops::TensorFacts;
using type::TypeCode;

namespace {

bool isScalarCode(TypeCode code) {
    return code == TypeCode::Int32 || code == TypeCode::Int64 || code == TypeCode::Float32 ||
           code == TypeCode::Float64 || code == TypeCode::Bool;
}

const Array *constantTensor(const Value &value) {
    if (!value.isConstant() || !tensor::isTensorType(value.ty)) {
        return nullptr;
    }
    return rtdata::fromSlot<Array *>(value.slot);
}

/// The ONNX element dtype an operand of Camel dtype `dtype` takes: exactly the Camel type.
/// A tensor is the element type it is written with here too, so `f64[..]` is an ONNX
/// double and `i32[..]` an ONNX int32, never a normalized stand-in.
TypeCode operandTarget(TypeCode dtype) { return dtype; }

/// Encodes `count` elements read through `read(i)` into raw little-endian bytes of `dtype`.
template <typename Read>
std::vector<std::byte> encodeElements(TypeCode dtype, uint64_t count, Read &&read) {
    const size_t elemSize =
        dtype == TypeCode::Float64 ? sizeof(double) : tensor::elementSize(dtype);
    std::vector<std::byte> raw(count * elemSize);
    for (uint64_t i = 0; i < count; ++i) {
        const double v = read(i);
        switch (dtype) {
        case TypeCode::Float32: {
            const float f = static_cast<float>(v);
            std::memcpy(raw.data() + i * sizeof(float), &f, sizeof(float));
        } break;
        case TypeCode::Float64: {
            std::memcpy(raw.data() + i * sizeof(double), &v, sizeof(double));
        } break;
        case TypeCode::Int32: {
            const int32_t n = static_cast<int32_t>(v);
            std::memcpy(raw.data() + i * sizeof(int32_t), &n, sizeof(int32_t));
        } break;
        case TypeCode::Int64: {
            const int64_t n = static_cast<int64_t>(v);
            std::memcpy(raw.data() + i * sizeof(int64_t), &n, sizeof(int64_t));
        } break;
        default:
            raw[i] = std::byte{v != 0.0 ? uint8_t{1} : uint8_t{0}};
            break;
        }
    }
    return raw;
}

std::string sanitize(std::string_view hint) {
    std::string out;
    for (char c : hint) {
        out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '_');
    }
    return out.empty() ? std::string("v") : out;
}

/// Identity of a node for structural CSE, or nullopt for nodes that are never merged (those
/// with tensor or subgraph attributes, whose comparison is not worth it).
std::optional<std::string> structuralKey(
    const std::string &opType, const std::vector<std::string> &inputs,
    const std::vector<Attribute> &attributes) {
    std::string key = opType + "(";
    for (const std::string &in : inputs) {
        key += in + ",";
    }
    key += ")";
    for (const Attribute &attr : attributes) {
        key += "|" + attr.name + "=";
        bool mergeable = true;
        std::visit(
            [&](const auto &v) {
                using V = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<V, float> || std::is_same_v<V, int64_t>) {
                    key += std::format("{}", v);
                } else if constexpr (std::is_same_v<V, std::string>) {
                    key += v;
                } else if constexpr (
                    std::is_same_v<V, std::vector<float>> ||
                    std::is_same_v<V, std::vector<int64_t>> ||
                    std::is_same_v<V, std::vector<std::string>>) {
                    for (const auto &e : v) {
                        key += std::format("{};", e);
                    }
                } else {
                    mergeable = false;
                }
            },
            attr.value);
        if (!mergeable) {
            return std::nullopt;
        }
    }
    return key;
}

} // namespace

ElemType elemTypeOf(TypeCode dtype) {
    if (dtype == TypeCode::Float64) {
        // A scalar-only dtype in Camel (tensors store float32), but a first-class ONNX tensor
        // dtype: the Adam lowering computes the bias-corrected update in float64, exactly like
        // the runtime kernel.
        return ElemType::Double;
    }
    switch (dtype) {
    case TypeCode::Float32:
        return ElemType::Float;
    case TypeCode::Float64:
        return ElemType::Double;
    case TypeCode::Int32:
        return ElemType::Int32;
    case TypeCode::Int64:
        return ElemType::Int64;
    case TypeCode::Bool:
        return ElemType::Bool;
    default:
        throw ExportError("unsupported tensor dtype");
    }
}

Value Value::symbolicScalar(std::string name, type::Type *camelType) {
    Value v;
    v.kind      = Kind::Symbolic;
    v.form      = Form::Scalar;
    v.name      = std::move(name);
    v.camelType = camelType;
    v.dtype     = camelType->code();
    v.shape     = tensor::StaticShape{};
    return v;
}

TensorFacts factsOf(const Value &value) {
    if (value.isAggregate()) {
        return {};
    }
    if (value.isSymbolic()) {
        return {value.dtype, value.shape};
    }
    if (const Array *t = constantTensor(value)) {
        return {t->dtype(), tensor::StaticShape(t->shapeSpan().begin(), t->shapeSpan().end())};
    }
    if (value.ty && isScalarCode(value.ty->code())) {
        return {value.ty->code(), tensor::StaticShape{}};
    }
    return {};
}

type::Type *inferenceTypeOf(const Value &value) {
    if (value.isSymbolic() &&
        (value.form == Value::Form::Scalar || value.form == Value::Form::Aggregate)) {
        return value.camelType;
    }
    if (value.isSymbolic() && value.form == Value::Form::IntArray) {
        // The length of a symbolic int list is a fact the value states (`Value::symbolicIntArray`),
        // and the operators that take a list read it: `tensor:shape` of a rank-2 answer is an
        // `int64[2]`, and `sum_to` learns the rank of its own answer from that length. The open
        // `int[]` said only "a list of int64", so the reduction to a list's shape came back with no
        // rank, and the gradient operand it feeds inherited that -- `dy` at `matmul_grad_rhs`,
        // which the gradient lowerings read a rank of and refuse without one.
        if (value.shape) {
            return tensor::ops::tensorOf(type::TypeCode::Int64, value.shape);
        }
        static type::ArrayType *intArray = type::ArrayType::create(type::Type::Int64());
        return intArray;
    }
    if (value.isSymbolic() || constantTensor(value)) {
        const TensorFacts facts = factsOf(value);
        // An array whose elements are arrays has no tensor element type at all: ONNX holds
        // numbers, and a column of arrays (a collecting loop's tape collects one array per
        // round) is a shape the exporter does not write. Said here, as a refusal that names the
        // shape, rather than left to `tensorOf`: that asks the language whether it has the
        // element, and answers with an `invalid_argument` the pass layer reports as an internal
        // error -- a defect of the compiler rather than what the program says. A shape a lowering
        // does not handle is a diagnostic, not an internal error.
        if (facts.dtype.has_value() && *facts.dtype == type::TypeCode::Array) {
            throw ExportError(
                "an array whose elements are arrays has no tensor element type: ONNX holds "
                "numbers, and the export does not write a column of arrays (a collecting loop's "
                "reverse collects one array per round)");
        }
        return tensor::ops::tensorOf(facts.dtype, facts.shape);
    }
    return value.ty;
}

std::optional<ConstArg> constArgOf(const Value &value) {
    if (!value.isConstant()) {
        return std::nullopt;
    }
    return tensor::ops::constArgOf(value.slot, value.ty);
}

Value optimizerStateValue(Value m, Value v, Value t) {
    type::StructTypeFactory factory;
    factory.add("m", inferenceTypeOf(m));
    factory.add("v", inferenceTypeOf(v));
    factory.add("t", inferenceTypeOf(t));
    std::vector<Value> fields;
    fields.reserve(3);
    fields.push_back(std::move(m));
    fields.push_back(std::move(v));
    fields.push_back(std::move(t));
    return Value::aggregate(factory.build(), std::move(fields));
}

std::array<Value, 3> optimizerStateParts(const Value &state) {
    if (!state.isAggregate() || state.fields.size() != 3) {
        throw ExportError(
            std::format(
                "an optimizer state of type '{}' cannot be exported; pass it as an argument of the "
                "exported function or as the state an nn:adam call returns",
                !state.isAggregate() && state.ty ? state.ty->toString() : "?"));
    }
    return {state.fields[0], state.fields[1], state.fields[2]};
}

Emitter::Emitter(int64_t opset, const CapabilityTable *capabilities, std::string target)
    : capabilities_(capabilities), target_(std::move(target)), opset_(opset) {
    scopes_.emplace_back();
}

Emitter::~Emitter() {
    std::vector<rtdata::Object *> counted;
    counted.reserve(roots_.size());
    for (const core::mm::RootHandle &root : roots_) {
        auto *object = root.get();
        if (object != nullptr && object->isCountedAllocation())
            counted.push_back(object);
    }
    roots_.clear();
    for (auto *object : counted)
        object->releaseCount();
}

void Emitter::addInput(ValueInfo info) {
    elemTypes_[info.name] = info.type;
    graph().inputs.push_back(std::move(info));
}

std::optional<ElemType> Emitter::valueElemType(const std::string &name) const {
    auto it = elemTypes_.find(name);
    return it == elemTypes_.end() ? std::nullopt : std::optional(it->second);
}

std::optional<ElemType> Emitter::outputElemType(
    const std::string &opType, const std::vector<std::string> &inputs,
    const std::vector<Attribute> &attributes) const {
    static const std::unordered_set<std::string> kBoolResults =
        {"Equal", "Greater", "GreaterOrEqual", "Less", "LessOrEqual", "And", "Or", "Not"};
    if (kBoolResults.contains(opType)) {
        return ElemType::Bool;
    }
    if (opType == "Shape" || opType == "ArgMax") {
        return ElemType::Int64;
    }
    if (opType == "Cast") {
        for (const Attribute &a : attributes) {
            if (a.name == "to") {
                return static_cast<ElemType>(std::get<int64_t>(a.value));
            }
        }
        return std::nullopt;
    }
    if (opType == "ConstantOfShape") {
        for (const Attribute &a : attributes) {
            if (a.name == "value") {
                return std::get<TensorValue>(a.value).type;
            }
        }
        return ElemType::Float;
    }
    if (opType == "If") {
        return std::nullopt;
    }
    // Every other emitted operator keeps the element type of its data input.
    const size_t data = opType == "Where" ? 1 : 0;
    return data < inputs.size() ? valueElemType(inputs[data]) : std::nullopt;
}

void Emitter::checkCapability(
    const std::string &opType, const std::vector<std::string> &inputs) const {
    if (!capabilities_) {
        return;
    }
    const size_t data = opType == "Where" ? 1 : 0;
    const auto elem   = data < inputs.size() ? valueElemType(inputs[data]) : std::nullopt;
    if (!elem) {
        return;
    }
    if (auto reason = capabilities_->rejection(opType, *elem, opset_)) {
        throw ExportError(*reason);
    }
}

std::string Emitter::fresh(std::string_view hint) {
    const std::string base = sanitize(hint);
    std::string name       = base;
    while (usedNames_.contains(name)) {
        name = std::format("{}_{}", base, nameCounts_[base]++);
    }
    usedNames_.insert(name);
    return name;
}

std::string Emitter::node(
    std::string opType, std::vector<std::string> inputs, std::vector<Attribute> attributes,
    std::string_view hint) {
    // The zero-chain fold runs before the reuse table: a dropped `Add` hands back the operand the
    // arithmetic would have produced, and every later use of it reads that value.
    if (opType == "Add" && !zeroStates_.empty()) {
        if (auto folded = foldZeroChain(inputs)) {
            return *folded;
        }
    }
    const std::optional<std::string> key = structuralKey(opType, inputs, attributes);
    if (key) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (auto found = it->nodes.find(*key); found != it->nodes.end()) {
                return found->second;
            }
        }
    }
    checkCapability(opType, inputs);
    std::string output = fresh(hint.empty() ? std::string_view(opType) : hint);
    if (key) {
        scopes_.back().nodes.emplace(*key, output);
    }
    if (auto elem = outputElemType(opType, inputs, attributes)) {
        elemTypes_[output] = *elem;
    }
    // What the zero-chain fold knows about this value: a zero widened to its shape is `+0.0`, and a
    // sum's state follows its operands (stateAfterAdd). A sum that may be `-0.0` is counted, and it
    // is never folded afterwards.
    if (opType == "Expand" && inputs.size() == 2 && zeroScalars_.contains(inputs[0])) {
        noteState(output, KZero);
    } else if (opType == "Add" && inputs.size() == 2) {
        const Kind kind = stateAfterAdd(stateOf(inputs[0]), stateOf(inputs[1]));
        if (kind == KUnknown) {
            ++zeroChain_.addsLeftUnknown;
        }
        noteState(output, kind);
    }
    Node n;
    n.opType     = std::move(opType);
    n.name       = "n_" + output;
    n.inputs     = std::move(inputs);
    n.outputs    = {output};
    n.attributes = std::move(attributes);
    scopes_.back().graph.nodes.push_back(std::move(n));
    return output;
}

std::pair<std::string, std::string> Emitter::node2(
    std::string opType, std::vector<std::string> inputs, std::vector<Attribute> attributes,
    ElemType secondElem, std::string_view hint) {
    checkCapability(opType, inputs);
    const std::string first  = fresh(hint.empty() ? std::string_view(opType) : hint);
    const std::string second = fresh(first + "_1");
    if (auto elem = outputElemType(opType, inputs, attributes)) {
        elemTypes_[first] = *elem;
    }
    elemTypes_[second] = secondElem;
    Node n;
    n.opType     = std::move(opType);
    n.name       = "n_" + first;
    n.inputs     = std::move(inputs);
    n.outputs    = {first, second};
    n.attributes = std::move(attributes);
    scopes_.back().graph.nodes.push_back(std::move(n));
    return {first, second};
}

std::vector<std::string> Emitter::nodeN(
    std::string opType, std::vector<std::string> inputs, std::vector<Attribute> attributes,
    size_t outputCount, std::string_view hint) {
    checkCapability(opType, inputs);
    std::vector<std::string> outputs;
    outputs.reserve(outputCount);
    const std::string base = fresh(hint.empty() ? std::string_view(opType) : hint);
    outputs.push_back(base);
    for (size_t i = 1; i < outputCount; ++i) {
        outputs.push_back(fresh(std::format("{}_{}", base, i)));
    }
    Node n;
    n.opType     = std::move(opType);
    n.name       = "n_" + base;
    n.inputs     = std::move(inputs);
    n.outputs    = outputs;
    n.attributes = std::move(attributes);
    scopes_.back().graph.nodes.push_back(std::move(n));
    return outputs;
}

std::string Emitter::armOutput(const std::string &input, std::string_view hint) {
    const std::string output = fresh(hint);
    Node n;
    n.opType  = "Identity";
    n.name    = "n_" + output;
    n.inputs  = {input};
    n.outputs = {output};
    scopes_.back().graph.nodes.push_back(std::move(n));
    return output;
}

std::string Emitter::appendIdentity(Graph &body, const std::string &input, std::string_view hint) {
    const std::string output = fresh(hint);
    Node n;
    n.opType  = "Identity";
    n.name    = "n_" + output;
    n.inputs  = {input};
    n.outputs = {output};
    body.nodes.push_back(std::move(n));
    return output;
}

std::string Emitter::operand(const Value &value, std::optional<TypeCode> dtype) {
    if (value.isConstant()) {
        return constantOperand(value, dtype);
    }
    if (value.isAggregate()) {
        throw ExportError(
            std::format(
                "a '{}' that depends on the model input is used where a tensor is expected",
                value.camelType->toString()));
    }
    if (!dtype || !value.dtype || operandTarget(*dtype) == *value.dtype) {
        return value.name;
    }
    const TypeCode target = operandTarget(*dtype);
    if (value.isConstant()) {
        // A constant is written in the operand type directly (an initializer of that type), not
        // cast at run time: the graph stays the shape the operator list describes.
        return constantOperand(value, dtype);
    }
    // A cast is valid in the scope that emitted it and in scopes nested inside it.
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (auto found = it->casts.find({value.name, target}); found != it->casts.end()) {
            return found->second;
        }
    }
    std::string cast = node(
        "Cast",
        {value.name},
        {Attribute::makeInt("to", static_cast<int64_t>(elemTypeOf(target)))},
        value.name + "_cast");
    scopes_.back().casts[{value.name, target}] = cast;
    return cast;
}

std::string Emitter::constantOperand(const Value &value, std::optional<TypeCode> dtype) {
    const TensorFacts facts = factsOf(value);
    if (!facts.dtype || !facts.shape) {
        throw ExportError(
            std::format(
                "constant of type '{}' cannot be used as a tensor operand",
                value.ty ? value.ty->toString() : "?"));
    }
    const TypeCode target  = dtype ? operandTarget(*dtype) : *facts.dtype;
    const std::string hint = value.label.empty() ? "const" : value.label;

    if (const Array *t = constantTensor(value)) {
        const std::string key =
            std::format("t:{}:{}", static_cast<const void *>(t), static_cast<uint32_t>(target));
        if (auto it = initializerByKey_.find(key); it != initializerByKey_.end()) {
            return it->second;
        }
        t->requireHostElements("onnx:export");
        TensorValue tv;
        tv.type = elemTypeOf(target);
        tv.dims = tensor::kernelExtents(*facts.shape);
        if (t->dtype() == target) {
            tv.raw.assign(t->rawData(), t->rawData() + t->byteSize());
        } else {
            tv.raw =
                encodeElements(target, t->numel(), [&](uint64_t i) { return t->getAsDouble(i); });
        }
        tv.name = fresh(hint);
        return addInitializer(std::move(tv), key);
    }

    if (value.ty->code() == TypeCode::Array) {
        // Numeric (nested) arrays become tensors of their inferred dtype and shape. The tensor
        // states the dtype and the shape it holds: the array it was may be nested, so its own
        // type is not the tensor's, and a rank-0 tensor is the element type itself.
        Array *t =
            tensor::tensorFromArray(value.slot, value.ty, tensor::ops::resultAllocator());
        const auto dims    = t->shapeSpan();
        type::Type *elem   = type::Type::create(t->dtype());
        type::Type *tensorTy =
            dims.empty() ? elem : type::ArrayType::create(elem, dims);
        retain(t, tensorTy);
        t->releaseCount();
        Value asTensor = Value::constant(rtdata::toSlot(t), tensorTy);
        asTensor.label = value.label;
        return constantOperand(asTensor, dtype);
    }

    // Numeric scalar: a rank-0 tensor.
    const double scalar   = tensor::scalarToDouble(value.ty->code(), value.slot);
    const std::string key = std::format("s:{}:{}", static_cast<uint32_t>(target), scalar);
    if (auto it = initializerByKey_.find(key); it != initializerByKey_.end()) {
        return it->second;
    }
    TensorValue tv;
    tv.type = elemTypeOf(target);
    tv.raw  = encodeElements(target, 1, [&](uint64_t) { return scalar; });
    tv.name = fresh(hint);
    return addInitializer(std::move(tv), key);
}

std::string Emitter::int64s(std::span<const int64_t> values) {
    std::string key = "i:";
    for (int64_t v : values) {
        key += std::to_string(v) + ",";
    }
    if (auto it = initializerByKey_.find(key); it != initializerByKey_.end()) {
        return it->second;
    }
    return addInitializer(
        makeTensor(fresh("ints"), {static_cast<int64_t>(values.size())}, values),
        key);
}

std::string Emitter::addInitializer(TensorValue tensor, const std::string &key) {
    std::string name = tensor.name;
    elemTypes_[name] = tensor.type;
    // A rank-0 initializer of all-zero bytes is `+0.0` of its element type: `-0.0` carries the sign
    // bit, so it is not all zero. It is the data operand of every structural zero, and the fold
    // treats an `Expand` of it as `+0.0` (see foldZeroChain in emitter.h).
    if (tensor.dims.empty() && std::all_of(tensor.raw.begin(), tensor.raw.end(), [](std::byte b) {
            return b == std::byte{0};
        })) {
        zeroScalars_.insert(name);
        noteState(name, KZero);
    }
    graph().initializers.push_back(std::move(tensor));
    initializerByKey_.emplace(key, name);
    return name;
}

Emitter::Kind Emitter::stateOf(const std::string &name) const {
    const auto it = zeroStates_.find(name);
    return it == zeroStates_.end() ? KUnknown : it->second;
}

void Emitter::noteState(const std::string &output, Kind kind) {
    if (kind != KUnknown) {
        zeroStates_[output] = kind;
    }
}

/// The zero-chain fold: drop an `Add` whose result is bitwise one of its operands. The declaration
/// in emitter.h says what the three states mean, why `+0.0 + +0.0` is exact, and why `x + +0.0` is
/// exact only for an `x` that is not `-0.0`.
std::optional<std::string> Emitter::foldZeroChain(const std::vector<std::string> &inputs) {
    if (inputs.size() != 2) {
        return std::nullopt;
    }
    const Kind left  = stateOf(inputs[0]);
    const Kind right = stateOf(inputs[1]);
    // `+0.0 + +0.0` is `+0.0`: the sign bit does not turn over, so either operand is the result.
    if (left == KZero && right == KZero) {
        ++zeroChain_.addsRemoved;
        if (foldedInto_.insert(inputs[0]).second) {
            ++zeroChain_.chainsFolded;
        }
        return inputs[0];
    }
    // `x + +0.0` is `x` exactly when `x` is not `-0.0`; `KNotNegZero` is that proof. The `+0.0`
    // must be the operand that is `KZero`, and it is the one that is dropped.
    if (left == KNotNegZero && right == KZero) {
        ++zeroChain_.addsRemoved;
        if (foldedInto_.insert(inputs[0]).second) {
            ++zeroChain_.chainsFolded;
        }
        return inputs[0];
    }
    if (left == KZero && right == KNotNegZero) {
        ++zeroChain_.addsRemoved;
        if (foldedInto_.insert(inputs[1]).second) {
            ++zeroChain_.chainsFolded;
        }
        return inputs[1];
    }
    return std::nullopt;
}

/// The state of `left + right`: a sum is `-0.0` only when both operands are, so an operand that is
/// provably not `-0.0` makes the result not `-0.0`; the result is `+0.0` only while both are.
Emitter::Kind Emitter::stateAfterAdd(Kind left, Kind right) const {
    if (left == KZero && right == KZero) {
        return KZero;
    }
    if (left != KUnknown || right != KUnknown) {
        return KNotNegZero;
    }
    return KUnknown;
}

void Emitter::finishZeroChainStats() {
    if (zeroScalars_.empty()) {
        return;
    }
    std::unordered_set<std::string> used;
    for (const Scope &scope : scopes_) {
        for (const Node &node : scope.graph.nodes) {
            used.insert(node.inputs.begin(), node.inputs.end());
        }
    }
    for (const std::string &name : zeroScalars_) {
        if (!used.contains(name)) {
            ++zeroChain_.unusedZeroInitializers;
        }
    }
}

void Emitter::retain(rtdata::Object *object, const type::Type *type) {
    if (object) {
        // A counted value the exporter reads past the call that produced it keeps a count of its
        // own; an argument's value is borrowed and gets one for the export, a fresh value keeps
        // the one its producer gave and the producer hands that over. The destructor drops every
        // count taken here; a static or region value is pinned only and keeps no count.
        if (object->isCountedAllocation())
            object->retainCount();
        roots_.emplace_back(core::mm::autoSpace(), object, type, "onnx::export");
    }
}

void Emitter::addMetadata(std::string key, std::string value) {
    metadata_.push_back(MetadataEntry{std::move(key), std::move(value)});
}

void Emitter::pushScope(std::string name) {
    scopes_.emplace_back();
    scopes_.back().graph.name = std::move(name);
}

Graph Emitter::popScope() {
    Graph g = std::move(scopes_.back().graph);
    scopes_.pop_back();
    return g;
}

} // namespace camel::onnx
