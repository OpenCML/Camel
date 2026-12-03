// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Type checking, reference evaluation and CUDA rendering of scalar expression DAGs.

#include "tiles/internal/scalar_expr.h"
#include "camel/core/rtdata/half.h"
#include "src/stdlib/nn/adam_correction.h"
#include "src/stdlib/tensor/kernels/vmath.h"
#include <bit>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::tiles::kernel {
namespace {
bool narrow(ScalarType type) { return type == ScalarType::F16 || type == ScalarType::BF16; }
void checkType(ScalarType type) {
    switch (type.kind) {
    case ScalarType::F32:
    case ScalarType::F64:
    case ScalarType::F16:
    case ScalarType::BF16:
    case ScalarType::I32:
    case ScalarType::U32:
    case ScalarType::I64:
    case ScalarType::Bool:
        return;
    }
    throw std::invalid_argument("invalid scalar type");
}
size_t arity(ScalarOp op) {
    switch (op) {
    case ScalarOp::Neg:
    case ScalarOp::Abs:
    case ScalarOp::Exp:
    case ScalarOp::Log:
    case ScalarOp::Sqrt:
    case ScalarOp::Gelu:
        return 1;
    case ScalarOp::BitAnd:
    case ScalarOp::BitOr:
    case ScalarOp::BitXor:
    case ScalarOp::LogicalShiftRight:
    case ScalarOp::Add:
    case ScalarOp::Subtract:
    case ScalarOp::Multiply:
    case ScalarOp::Divide:
    case ScalarOp::Maximum:
    case ScalarOp::Minimum:
    case ScalarOp::GeluGrad:
        return 2;
    case ScalarOp::Fma:
        return 3;
    default:
        throw std::invalid_argument("invalid scalar operation; use cast for conversions");
    }
}
template <class T, class U> T extrema(T a, T b, bool maximum) {
    if (std::isnan(a) || std::isnan(b))
        return std::bit_cast<T>(U(sizeof(T) == 4 ? 0x7fc00000ULL : 0x7ff8000000000000ULL));
    if (a == b)
        return std::bit_cast<T>(
            maximum ? std::bit_cast<U>(a) & std::bit_cast<U>(b)
                    : std::bit_cast<U>(a) | std::bit_cast<U>(b));
    return maximum ? (a < b ? b : a) : (b < a ? b : a);
}
template <class T> T compute(ScalarOp op, const std::vector<T> &x) {
    switch (op) {
    case ScalarOp::Neg:
        return -x[0];
    case ScalarOp::Abs:
        return std::fabs(x[0]);
    case ScalarOp::Exp:
        return std::exp(x[0]);
    case ScalarOp::Log:
        return std::log(x[0]);
    case ScalarOp::Sqrt:
        return std::sqrt(x[0]);
    case ScalarOp::Gelu:
        return tensor::kernels::vmath::gelu(static_cast<float>(x[0]));
    case ScalarOp::GeluGrad:
        return tensor::kernels::vmath::geluGrad(static_cast<float>(x[0]), static_cast<float>(x[1]));
    case ScalarOp::Add:
        return x[0] + x[1];
    case ScalarOp::Subtract:
        return x[0] - x[1];
    case ScalarOp::Multiply:
        return x[0] * x[1];
    case ScalarOp::Divide:
        return x[0] / x[1]; // Physical IEEE instruction; graph faults are separate.
    case ScalarOp::Fma:
        return std::fma(x[0], x[1], x[2]);
    case ScalarOp::Maximum:
    case ScalarOp::Minimum:
        if constexpr (sizeof(T) == 4)
            return extrema<T, uint32_t>(x[0], x[1], op == ScalarOp::Maximum);
        else
            return extrema<T, uint64_t>(x[0], x[1], op == ScalarOp::Maximum);
    default:
        throw std::invalid_argument("invalid scalar evaluation operation");
    }
}
} // namespace
ScalarType::ScalarType(Kind value) : kind(value) { checkType(*this); }
ScalarType::ScalarType(DType type) : kind(F32) {
    if (type == DType::F32)
        kind = F32;
    else if (type == DType::F64)
        kind = F64;
    else if (type == DType::F16)
        kind = F16; // A narrow element keeps its own width: a register of it holds sixteen bits.
    else if (type == DType::BF16)
        kind = BF16;
    else if (type == DType::I64)
        kind = I64; // A tensor element type and a register type with the same width and meaning.
    else if (type == DType::Bool)
        kind = Bool;
    else
        throw std::invalid_argument("invalid tensor scalar type");
}
ScalarValue ScalarValue::i32(int32_t value) {
    return {ScalarType::I32, std::bit_cast<uint32_t>(value)};
}
ScalarValue ScalarValue::u32(uint32_t value) { return {ScalarType::U32, value}; }
ScalarValue ScalarValue::i64(int64_t value) {
    return {ScalarType::I64, std::bit_cast<uint64_t>(value)};
}
ScalarValue ScalarValue::boolean(bool value) { return {ScalarType::Bool, value}; }
bool ScalarValue::asBool() const {
    if (type != ScalarType::Bool || bits > 1)
        throw std::invalid_argument("expected scalar bool bits");
    return bits != 0;
}
int64_t ScalarValue::asI64() const {
    if (type != ScalarType::I64)
        throw std::invalid_argument("expected scalar i64 bits");
    return std::bit_cast<int64_t>(bits);
}
int32_t ScalarValue::asI32() const {
    if (type != ScalarType::I32 || bits > UINT32_MAX)
        throw std::invalid_argument("expected scalar i32 bits");
    return std::bit_cast<int32_t>(static_cast<uint32_t>(bits));
}
uint32_t ScalarValue::asU32() const {
    if (type != ScalarType::U32 || bits > UINT32_MAX)
        throw std::invalid_argument("expected scalar u32 bits");
    return static_cast<uint32_t>(bits);
}
ScalarValue ScalarValue::f32(float value) { return {DType::F32, std::bit_cast<uint32_t>(value)}; }
ScalarValue ScalarValue::f64(double value) { return {DType::F64, std::bit_cast<uint64_t>(value)}; }
ScalarValue ScalarValue::f16(float value) {
    return {ScalarType::F16, core::rtdata::float16FromFloat(value)};
}
ScalarValue ScalarValue::bf16(float value) {
    return {ScalarType::BF16, core::rtdata::bfloat16FromFloat(value)};
}
float ScalarValue::asWideF32() const {
    switch (type.kind) {
    case ScalarType::F32:
        if (bits > UINT32_MAX)
            throw std::invalid_argument("invalid 32-bit scalar payload");
        return std::bit_cast<float>(static_cast<uint32_t>(bits));
    case ScalarType::F64:
        return static_cast<float>(std::bit_cast<double>(bits));
    case ScalarType::F16:
        if (bits > UINT16_MAX)
            throw std::invalid_argument("invalid f16 scalar payload");
        return std::bit_cast<float>(core::rtdata::float16ToFloatBits(static_cast<uint16_t>(bits)));
    case ScalarType::BF16:
        if (bits > UINT16_MAX)
            throw std::invalid_argument("invalid bf16 scalar payload");
        return std::bit_cast<float>(core::rtdata::bfloat16ToFloatBits(static_cast<uint16_t>(bits)));
    default:
        throw std::invalid_argument("expected scalar float bits");
    }
}
double ScalarValue::asWideF64() const {
    if (type == ScalarType::F64)
        return std::bit_cast<double>(bits);
    return static_cast<double>(asWideF32());
}
float ScalarValue::asF32() const {
    if (type != DType::F32 || bits > UINT32_MAX)
        throw std::invalid_argument("expected scalar f32 bits");
    return std::bit_cast<float>(static_cast<uint32_t>(bits));
}
double ScalarValue::asF64() const {
    if (type != DType::F64)
        throw std::invalid_argument("expected scalar f64 bits");
    return std::bit_cast<double>(bits);
}
struct ScalarExpr::Node {
    enum class Kind { Literal, Symbol, Operation, Index } kind;
    ScalarType type;
    ScalarValue value{DType::F32, 0};
    std::string name;
    IndexExpr index{0};
    ScalarOp op = ScalarOp::Neg;
    std::vector<ScalarExpr> inputs;
};
ScalarExpr::ScalarExpr(std::shared_ptr<const Node> n) : node(std::move(n)) {}
ScalarExpr ScalarExpr::literal(ScalarValue value) {
    checkType(value.type);
    if (value.type != ScalarType::F64 && value.type != ScalarType::I64 && value.bits > UINT32_MAX)
        throw std::invalid_argument("invalid 32-bit scalar payload");
    if (narrow(value.type) && value.bits > UINT16_MAX)
        throw std::invalid_argument("invalid narrow scalar payload");
    if (value.type == ScalarType::Bool)
        (void)value.asBool();
    return ScalarExpr(
        std::make_shared<Node>(
            Node{.kind = Node::Kind::Literal, .type = value.type, .value = value}));
}
ScalarExpr ScalarExpr::symbol(std::string name, ScalarType type) {
    checkType(type);
    auto initial = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    if (name.empty() || !initial(name[0]))
        throw std::invalid_argument("invalid scalar symbol");
    for (char c : name)
        if (!initial(c) && !(c >= '0' && c <= '9'))
            throw std::invalid_argument("invalid scalar symbol");
    return ScalarExpr(
        std::make_shared<Node>(
            Node{.kind = Node::Kind::Symbol, .type = type, .name = std::move(name)}));
}
ScalarExpr ScalarExpr::fromIndex(IndexExpr index, ScalarType type) {
    checkType(type);
    // An index is 64 bits wide; a narrow register would truncate a position at run time instead
    // of here, and the truncated position is a wrong number rather than a refusal.
    if (type != ScalarType::I64)
        throw std::invalid_argument("an index reads into an i64 register only");
    if (index.symbols().empty())
        throw std::invalid_argument("an index read names no loop");
    return ScalarExpr(
        std::make_shared<Node>(
            Node{.kind = Node::Kind::Index, .type = type, .index = std::move(index)}));
}
const IndexExpr *ScalarExpr::index() const {
    return node->kind == Node::Kind::Index ? &node->index : nullptr;
}
ScalarExpr ScalarExpr::apply(ScalarOp op, std::vector<ScalarExpr> inputs) {
    if (inputs.size() != arity(op))
        throw std::invalid_argument("scalar operation arity mismatch");
    const auto type = inputs[0].type();
    for (const auto &input : inputs)
        if (input.type() != type)
            throw std::invalid_argument("mixed scalar types require explicit casts");
    // I64 currently carries static loop-domain elements only. Extending the
    // existing wrapping 32-bit arithmetic is a separate lowering contract.
    if (type == ScalarType::I64)
        throw std::invalid_argument("unsupported i64 scalar operation");
    if (type == ScalarType::Bool)
        throw std::invalid_argument("unsupported bool scalar operation");
    // A narrow element is computed with in f32 and rounded once when it is stored (design
    // principles 7.3). Computing inside the element type would round after every operation, which is
    // the double rounding the language does not define; a body says so with two casts instead.
    if (narrow(type))
        throw std::invalid_argument("a narrow element is computed in f32, not in its own width");
    if ((op == ScalarOp::Gelu || op == ScalarOp::GeluGrad) && type != ScalarType::F32)
        throw std::invalid_argument("GELU scalar arithmetic requires f32 operands");
    const bool integer = type == ScalarType::I32 || type == ScalarType::U32;
    const bool bitwise = op == ScalarOp::BitAnd || op == ScalarOp::BitOr ||
                         op == ScalarOp::BitXor || op == ScalarOp::LogicalShiftRight;
    if (bitwise && !integer)
        throw std::invalid_argument("bit operation requires integers");
    if (integer && !bitwise && op != ScalarOp::Add && op != ScalarOp::Subtract &&
        op != ScalarOp::Multiply && op != ScalarOp::Minimum && op != ScalarOp::Maximum)
        throw std::invalid_argument("unsupported integer scalar operation");
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = type,
            .op     = op,
            .inputs = std::move(inputs)}));
}
ScalarExpr ScalarExpr::countTrue(ScalarExpr count, ScalarExpr selected) {
    if (count.type() != ScalarType::I64 || selected.type() != ScalarType::Bool)
        throw std::invalid_argument("counting true requires an i64 count and a bool operand");
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = ScalarType::I64,
            .op     = ScalarOp::CountTrue,
            .inputs = {std::move(count), std::move(selected)}}));
}
ScalarExpr ScalarExpr::incrementI64(ScalarExpr value) {
    if (value.type() != ScalarType::I64)
        throw std::invalid_argument("clock increment requires i64");
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = ScalarType::I64,
            .op     = ScalarOp::IncrementI64,
            .inputs = {std::move(value)}}));
}
ScalarExpr ScalarExpr::adamCorrection(ScalarExpr beta, ScalarExpr step) {
    if (beta.type() != ScalarType::F64 || step.type() != ScalarType::I64)
        throw std::invalid_argument("Adam correction requires f64 beta and i64 clock");
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = ScalarType::F64,
            .op     = ScalarOp::AdamCorrection,
            .inputs = {std::move(beta), std::move(step)}}));
}
ScalarExpr ScalarExpr::cast(ScalarType type, ScalarExpr input) {
    checkType(type);
    if (input.type() == type)
        return input;
    // A narrow element and an f32/f64 convert into each other: widening is exact (the element's bits
    // are a whole f32's top or low half) and narrowing is the one rounding the language defines.
    const auto floaty = [](ScalarType each) {
        return each == ScalarType::F32 || each == ScalarType::F64 || narrow(each);
    };
    const bool i64ToF64 = type == ScalarType::F64 && input.type() == ScalarType::I64;
    const bool boolToF32 = type == ScalarType::F32 && input.type() == ScalarType::Bool;
    if (!i64ToF64 && !boolToF32 && (!floaty(type) || !floaty(input.type())))
        throw std::invalid_argument("numeric conversion involving integers is not supported");
    // A narrow element is rounded from the f32 the arithmetic happens in. An f64 reaches one only
    // through a reduction, which accumulates in f64 and rounds once: that single rounding from f64 is
    // not written yet, so the conversion refuses rather than rounding twice through an f32.
    if (narrow(type) && input.type() == ScalarType::F64)
        throw std::invalid_argument("a narrow element from f64 needs its own single rounding");
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = type,
            .op     = ScalarOp::Cast,
            .inputs = {std::move(input)}}));
}
ScalarExpr ScalarExpr::bitcast(ScalarType type, ScalarExpr input) {
    checkType(type);
    if (type == ScalarType::F64 || input.type() == ScalarType::F64 || type == ScalarType::I64 ||
        input.type() == ScalarType::I64 || type == ScalarType::Bool ||
        input.type() == ScalarType::Bool || narrow(type) || narrow(input.type()))
        throw std::invalid_argument("bitcast requires equal 32-bit widths");
    if (type == input.type())
        return input;
    return ScalarExpr(
        std::make_shared<Node>(Node{
            .kind   = Node::Kind::Operation,
            .type   = type,
            .op     = ScalarOp::Bitcast,
            .inputs = {std::move(input)}}));
}
ScalarType ScalarExpr::type() const { return node->type; }
std::optional<std::string_view> ScalarExpr::symbolName() const {
    if (node->kind == Node::Kind::Symbol)
        return std::string_view(node->name);
    return std::nullopt;
}
std::span<const ScalarExpr> ScalarExpr::operandsOf(ScalarOp operation) const {
    if (node->kind == Node::Kind::Operation && node->op == operation)
        return node->inputs;
    return {};
}

ScalarValue
ScalarExpr::evaluate(const std::unordered_map<std::string, ScalarValue> &bindings) const {
    if (std::fegetround() != FE_TONEAREST)
        throw std::runtime_error("scalar reference requires round-to-nearest mode");
    if (node->kind == Node::Kind::Literal)
        return node->value;
    if (node->kind == Node::Kind::Index) {
        // The host has no loop index: the binding map supplies one for tests of the lowering,
        // and an unbound name is the same refusal an unbound symbol gets.
        std::unordered_map<std::string, uint64_t> positions;
        for (const auto &each : node->index.symbols()) {
            const auto found = bindings.find(each);
            if (found == bindings.end())
                throw std::runtime_error("unbound index symbol " + each);
            if (found->second.type != ScalarType::I64 && found->second.type != ScalarType::I32 &&
                found->second.type != ScalarType::U32)
                throw std::runtime_error("index binding type mismatch");
            positions.emplace(each, found->second.bits);
        }
        return ScalarValue::i64(static_cast<int64_t>(node->index.evaluate(positions)));
    }
    if (node->kind == Node::Kind::Symbol) {
        const auto found = bindings.find(node->name);
        if (found == bindings.end())
            throw std::runtime_error("unbound scalar symbol " + node->name);
        if (found->second.type != type())
            throw std::runtime_error("scalar binding type mismatch");
        if (type() != ScalarType::F64 && type() != ScalarType::I64 &&
            found->second.bits > UINT32_MAX)
            throw std::invalid_argument("invalid 32-bit scalar binding");
        if (type() == ScalarType::Bool)
            (void)found->second.asBool();
        return found->second;
    }
    if (node->op == ScalarOp::CountTrue) {
        const auto count    = node->inputs[0].evaluate(bindings).bits;
        const auto selected = node->inputs[1].evaluate(bindings).asBool();
        return {ScalarType::I64, count + static_cast<uint64_t>(selected)};
    }
    if (node->op == ScalarOp::IncrementI64)
        return {ScalarType::I64, node->inputs[0].evaluate(bindings).bits + 1};
    if (node->op == ScalarOp::AdamCorrection)
        return ScalarValue::f64(
            nn::correction::tiles_adam_correction(
                node->inputs[0].evaluate(bindings).asF64(),
                node->inputs[1].evaluate(bindings).bits));
    if (node->op == ScalarOp::Bitcast)
        return {type(), node->inputs[0].evaluate(bindings).bits};
    if (type() == ScalarType::I32 || type() == ScalarType::U32) {
        const auto a = node->inputs[0].evaluate(bindings);
        const auto b = node->inputs[1].evaluate(bindings);
        const auto x = static_cast<uint32_t>(a.bits), y = static_cast<uint32_t>(b.bits);
        uint32_t value;
        switch (node->op) {
        case ScalarOp::Add:
            value = x + y;
            break;
        case ScalarOp::Subtract:
            value = x - y;
            break;
        case ScalarOp::Multiply:
            value = x * y;
            break;
        case ScalarOp::BitAnd:
            value = x & y;
            break;
        case ScalarOp::BitOr:
            value = x | y;
            break;
        case ScalarOp::BitXor:
            value = x ^ y;
            break;
        case ScalarOp::LogicalShiftRight:
            value = x >> (y & 31U);
            break;
        case ScalarOp::Minimum:
        case ScalarOp::Maximum: {
            const bool less = type() == ScalarType::I32 ? a.asI32() < b.asI32() : x < y;
            value           = (node->op == ScalarOp::Minimum ? less : !less) ? x : y;
            break;
        }
        default:
            throw std::invalid_argument("invalid integer evaluation operation");
        }
        return {type(), value};
    }
    if (node->op == ScalarOp::Cast) {
        const auto value = node->inputs[0].evaluate(bindings);
        if (value.type == ScalarType::I64)
            return ScalarValue::f64(static_cast<double>(value.asI64()));
        if (value.type == ScalarType::Bool)
            return ScalarValue::f32(value.asBool() ? 1.0f : 0.0f);
        // One rounding on the way in: a narrow target takes the widened number once, ties to even;
        // a narrow source widens exactly, so nothing is rounded on the way out.
        if (type() == ScalarType::F16)
            return ScalarValue::f16(value.asWideF32());
        if (type() == ScalarType::BF16)
            return ScalarValue::bf16(value.asWideF32());
        return type() == DType::F32 ? ScalarValue::f32(value.asWideF32())
                                    : ScalarValue::f64(value.asWideF64());
    }
    // Every recursive result crosses an explicit IEEE bit representation; a
    // multiply/add pair cannot accidentally become an FMA in the host compiler.
    if (type() == DType::F32) {
        std::vector<float> inputs;
        for (const auto &input : node->inputs)
            inputs.push_back(input.evaluate(bindings).asF32());
        return ScalarValue::f32(compute(node->op, inputs));
    }
    std::vector<double> inputs;
    for (const auto &input : node->inputs)
        inputs.push_back(input.evaluate(bindings).asF64());
    return ScalarValue::f64(compute(node->op, inputs));
}
ScalarExpr ScalarExpr::substitute(const std::string &name, const ScalarExpr &replacement) const {
    if (node->kind == Node::Kind::Symbol && node->name == name) {
        if (type() != replacement.type())
            throw std::invalid_argument("scalar substitution type mismatch");
        return replacement;
    }
    if (node->kind != Node::Kind::Operation)
        return *this;
    auto copy = std::make_shared<Node>(*node);
    for (auto &input : copy->inputs)
        input = input.substitute(name, replacement);
    return ScalarExpr(std::move(copy));
}
std::unordered_map<std::string, ScalarType> ScalarExpr::symbols() const {
    if (node->kind == Node::Kind::Symbol)
        return {{node->name, type()}};
    if (node->kind == Node::Kind::Index) {
        std::unordered_map<std::string, ScalarType> result;
        for (const auto &each : node->index.symbols())
            result.emplace(each, ScalarType::I64);
        return result;
    }
    std::unordered_map<std::string, ScalarType> result;
    for (const auto &input : node->inputs)
        for (const auto &[name, dtype] : input.symbols()) {
            auto [it, inserted] = result.emplace(name, dtype);
            if (!inserted && it->second != dtype)
                throw std::invalid_argument("inconsistent scalar symbol type");
        }
    return result;
}
std::string ScalarExpr::cuda() const {
    // A narrow register has no spelling here on purpose: the device program that would compute one
    // is not written, and printing the f64 arithmetic that happens to have the same name would be a
    // wrong kernel rather than a missing one.
    if (narrow(type()))
        throw std::runtime_error("no CUDA spelling for a narrow element yet");
    const bool f32 = type() == DType::F32;
    if (node->kind == Node::Kind::Literal && type() == ScalarType::I64)
        return "tiles_i64(" + std::to_string(node->value.bits) + "ULL)";
    if (node->kind == Node::Kind::Literal && type() == ScalarType::I32)
        return "tiles_i32(" + std::to_string(node->value.bits) + "U)";
    if (node->kind == Node::Kind::Literal && type() == ScalarType::U32)
        return std::to_string(node->value.bits) + "U";
    if (node->kind == Node::Kind::Literal && type() == ScalarType::Bool)
        return node->value.asBool() ? "true" : "false";
    if (node->kind == Node::Kind::Literal)
        return f32 ? "__uint_as_float(" + std::to_string(node->value.bits) + "U)"
                   : "__longlong_as_double(" + std::to_string(node->value.bits) + "ULL)";
    if (node->kind == Node::Kind::Index)
        // The loop variable itself, made explicit as the i64 read it is: no arithmetic happens, and
        // the cast is what turns an unsigned index into the signed register the slot holds.
        return "((long long)(" + node->index.cuda() + "))";
    if (node->kind == Node::Kind::Symbol)
        return node->name;
    std::vector<std::string> x;
    for (const auto &input : node->inputs)
        x.push_back(input.cuda());
    auto call = [&](const std::string &name) {
        std::string result = name + '(';
        for (size_t i = 0; i < x.size(); ++i) {
            if (i)
                result += ',';
            result += x[i];
        }
        return result + ')';
    };
    if (node->op == ScalarOp::Bitcast) {
        const auto bits = node->inputs[0].type() == ScalarType::F32
                              ? "__float_as_uint(" + x[0] + ")"
                              : "((unsigned)(" + x[0] + "))";
        return type() == ScalarType::F32   ? "__uint_as_float(" + bits + ")"
               : type() == ScalarType::I32 ? "tiles_i32(" + bits + ")"
                                           : bits;
    }
    if (type() == ScalarType::I32 || type() == ScalarType::U32) {
        if (node->op == ScalarOp::Minimum || node->op == ScalarOp::Maximum)
            return "(" + x[0] + (node->op == ScalarOp::Minimum ? "<" : ">") + x[1] + "?" + x[0] +
                   ":" + x[1] + ")";
        std::string op;
        switch (node->op) {
        case ScalarOp::Add:
            op = "+";
            break;
        case ScalarOp::Subtract:
            op = "-";
            break;
        case ScalarOp::Multiply:
            op = "*";
            break;
        case ScalarOp::BitAnd:
            op = "&";
            break;
        case ScalarOp::BitOr:
            op = "|";
            break;
        case ScalarOp::BitXor:
            op = "^";
            break;
        case ScalarOp::LogicalShiftRight:
            op = ">>";
            break;
        default:
            throw std::invalid_argument("invalid integer CUDA operation");
        }
        const auto rhs   = node->op == ScalarOp::LogicalShiftRight
                               ? "(((unsigned)(" + x[1] + "))&31U)"
                               : "((unsigned)(" + x[1] + "))";
        const auto value = "(((unsigned)(" + x[0] + "))" + op + rhs + ")";
        return type() == ScalarType::I32 ? "tiles_i32(" + value + ")" : value;
    }
    const std::string prefix = f32 ? "__f" : "__d";
    switch (node->op) {
    case ScalarOp::Add:
        return call(prefix + "add_rn");
    case ScalarOp::Subtract:
        return call(prefix + "sub_rn");
    case ScalarOp::Multiply:
        return call(prefix + "mul_rn");
    case ScalarOp::Divide:
        return call(prefix + "div_rn");
    case ScalarOp::Sqrt:
        return call(prefix + "sqrt_rn");
    case ScalarOp::Gelu:
        return call("tiles_vmath::gelu");
    case ScalarOp::GeluGrad:
        return call("tiles_vmath::geluGrad");
    case ScalarOp::Neg:
        return "(-(" + x[0] + "))";
    case ScalarOp::Abs:
        return call(f32 ? "fabsf" : "fabs");
    case ScalarOp::Exp:
        return call(f32 ? "expf" : "exp");
    case ScalarOp::Log:
        return call(f32 ? "logf" : "log");
    case ScalarOp::Fma:
        return call(f32 ? "fmaf" : "fma");
    case ScalarOp::Maximum:
        return call(f32 ? "tiles_maximum" : "tiles_maximum64");
    case ScalarOp::Minimum:
        return call(f32 ? "tiles_minimum" : "tiles_minimum64");
    case ScalarOp::Cast:
        if (node->inputs[0].type() == ScalarType::I64)
            return call("__ll2double_rn");
        if (node->inputs[0].type() == ScalarType::Bool)
            return "(" + x[0] + "?1.0f:0.0f)";
        return f32 ? call("__double2float_rn") : "((double)(" + x[0] + "))";
    case ScalarOp::CountTrue:
        return "tiles_i64(static_cast<unsigned long long>(" + x[0] + ")+(" + x[1] + "?1ULL:0ULL))";
    case ScalarOp::IncrementI64:
        return "tiles_i64(static_cast<unsigned long long>(" + x[0] + ")+1ULL)";
    case ScalarOp::AdamCorrection:
        return call("tiles_adam_correction");
    default:
        break; // Integer and bitcast operations were handled above.
    }
    throw std::runtime_error("invalid scalar CUDA operation");
}
namespace {
const char *comparison(ScalarCompare op) {
    switch (op) {
    case ScalarCompare::Equal:
        return "==";
    case ScalarCompare::NotEqual:
        return "!=";
    case ScalarCompare::Less:
        return "<";
    case ScalarCompare::LessEqual:
        return "<=";
    case ScalarCompare::Greater:
        return ">";
    }
    throw std::invalid_argument("invalid scalar comparison");
}
template <class T> bool compareValues(ScalarCompare compare, T x, T y) {
    switch (compare) {
    case ScalarCompare::Equal:
        return x == y;
    case ScalarCompare::NotEqual:
        return x != y;
    case ScalarCompare::Less:
        return x < y;
    case ScalarCompare::LessEqual:
        return x <= y;
    case ScalarCompare::Greater:
        return x > y;
    }
    throw std::invalid_argument("invalid scalar comparison");
}
} // namespace
bool ScalarPredicate::evaluate(const std::unordered_map<std::string, ScalarValue> &bindings) const {
    if (lhs.type() != rhs.type())
        throw std::invalid_argument("scalar comparison type mismatch");
    const auto a = lhs.evaluate(bindings), b = rhs.evaluate(bindings);
    // An intermediate double would collapse distinct integers above 2^53.
    if (a.type == ScalarType::I64)
        return compareValues(compare, a.asI64(), b.asI64());
    if (a.type == ScalarType::Bool)
        return compareValues(compare, a.asBool(), b.asBool());
    auto number = [](ScalarValue value) -> double {
        if (value.type == ScalarType::I32)
            return value.asI32();
        if (value.type == ScalarType::U32)
            return value.asU32();
        // A narrow element compares in the f32 it widens to, like every other narrow operation.
        return value.type == ScalarType::F64 ? value.asF64() : value.asWideF32();
    };
    const double x = number(a), y = number(b);
    return compareValues(compare, x, y);
}
std::string ScalarPredicate::cuda() const {
    if (lhs.type() != rhs.type())
        throw std::invalid_argument("scalar comparison type mismatch");
    return "(" + lhs.cuda() + comparison(compare) + rhs.cuda() + ")";
}
std::optional<ScalarCompare> tensorComparison(std::string_view opcode) {
    if (opcode == "gt")
        return ScalarCompare::Greater;
    if (opcode == "strict_eq")
        return ScalarCompare::Equal;
    return std::nullopt;
}
ScalarExpr elementwiseExpression(std::string_view op, DType type) {
    const auto a = ScalarExpr::symbol("a", type), b = ScalarExpr::symbol("b", type);
    if (op == "cast_f32")
        return ScalarExpr::cast(DType::F32, ScalarExpr::symbol("a", DType::F64));
    if (op == "cast_f64")
        return ScalarExpr::cast(DType::F64, ScalarExpr::symbol("a", DType::F32));
    if (op == "cast_bool_f32")
        return ScalarExpr::cast(DType::F32, ScalarExpr::symbol("a", DType::Bool));
    if (op == "cast_i64_f64")
        return ScalarExpr::cast(DType::F64, ScalarExpr::symbol("a", DType::I64));
    if (op == "reshape" || op == "reindex")
        return a;
    for (const auto &[name, operation] : std::vector<std::pair<std::string_view, ScalarOp>>{
             {"add", ScalarOp::Add},
             {"subtract", ScalarOp::Subtract},
             {"multiply", ScalarOp::Multiply},
             {"divide", ScalarOp::Divide},
             {"gelu_grad", ScalarOp::GeluGrad},
             {"maximum", ScalarOp::Maximum},
             {"minimum", ScalarOp::Minimum}})
        if (op == name)
            return ScalarExpr::apply(operation, {a, b});
    for (const auto &[name, operation] : std::vector<std::pair<std::string_view, ScalarOp>>{
             {"neg", ScalarOp::Neg},
             {"abs", ScalarOp::Abs},
             {"exp", ScalarOp::Exp},
             {"log", ScalarOp::Log},
             {"gelu", ScalarOp::Gelu},
             {"sqrt", ScalarOp::Sqrt}})
        if (op == name)
            return ScalarExpr::apply(operation, {a});
    if (op == "relu")
        return ScalarExpr::apply(
            ScalarOp::Maximum,
            {a,
             ScalarExpr::literal(type == DType::F32 ? ScalarValue::f32(0) : ScalarValue::f64(0))});
    if (op == "rsqrt")
        return ScalarExpr::apply(
            ScalarOp::Divide,
            {ScalarExpr::literal(type == DType::F32 ? ScalarValue::f32(1) : ScalarValue::f64(1)),
             ScalarExpr::apply(ScalarOp::Sqrt, {a})});
    throw std::invalid_argument("unknown scalar lowering " + std::string(op));
}
std::string scalarCudaPreamble(bool gelu) {
    std::string source = R"CUDA(
__device__ __forceinline__ int tiles_i32(unsigned x) {
    return x <= 0x7fffffffU ? (int)x : -1 - (int)(~x);
}
__device__ __forceinline__ long long tiles_i64(unsigned long long x) {
    // Both casts are in range, including the two's-complement INT64_MIN payload.
    return x <= 0x7fffffffffffffffULL ? (long long)x : -1LL - (long long)(~x);
}
__device__ __forceinline__ float tiles_maximum(float a, float b) {
    if (a != a || b != b) return __uint_as_float(0x7fc00000U);
    if (a == b) return __uint_as_float(__float_as_uint(a) & __float_as_uint(b));
    return a < b ? b : a;
}
__device__ __forceinline__ float tiles_minimum(float a, float b) {
    if (a != a || b != b) return __uint_as_float(0x7fc00000U);
    if (a == b) return __uint_as_float(__float_as_uint(a) | __float_as_uint(b));
    return b < a ? b : a;
}
__device__ __forceinline__ double tiles_maximum64(double a, double b) {
    if (a != a || b != b) return __longlong_as_double(0x7ff8000000000000ULL);
    if (a == b) return __longlong_as_double(__double_as_longlong(a) & __double_as_longlong(b));
    return a < b ? b : a;
}
__device__ __forceinline__ double tiles_minimum64(double a, double b) {
    if (a != a || b != b) return __longlong_as_double(0x7ff8000000000000ULL);
    if (a == b) return __longlong_as_double(__double_as_longlong(a) | __double_as_longlong(b));
    return b < a ? b : a;
}
)CUDA";
    if (gelu) {
        // NVRTC compiles installed source without access to a source checkout or host headers.
        // Embed the same arithmetic that Tensor's f32 SIMD loops inline.
        source += R"CUDA(
namespace tiles_vmath {
using int32_t = int;
using uint32_t = unsigned int;
__device__ __forceinline__ float floatFromBits(uint32_t bits) { return __uint_as_float(bits); }
)CUDA"
#define CAMEL_VMATH_FUNCTION __device__ __forceinline__
#define CAMEL_VMATH_STRINGIFY(...) #__VA_ARGS__
#define CAMEL_VMATH_SOURCE(...) CAMEL_VMATH_STRINGIFY(__VA_ARGS__)
#include "src/stdlib/tensor/kernels/vmath_f32.inl"
#undef CAMEL_VMATH_SOURCE
#undef CAMEL_VMATH_STRINGIFY
#undef CAMEL_VMATH_FUNCTION
                  "\n} // namespace tiles_vmath\n";
    }
    return source;
}
} // namespace camel::tiles::kernel
