// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The parse layer's half of the pass specification (src/kernel/execute/pass_spec.h): reading the
// constants a specification writes and the parameters a declaration declares takes the language's
// own parser and syntax tree.

#include "pass_spec_reader.h"

#include "camel/core/source/manager.h"
#include "camel/parse/ast.h"
#include "camel/parse/parse.h"
#include "camel/utils/escape.h"
#include "camel/utils/token.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <sstream>
#include <stdexcept>

namespace ast = camel::parse::ast;
using namespace camel::execute::detail;

// Constant expressions
// -----------------------------------------------------------------------------

namespace {

struct EvalError {
    std::string message;
};

bool isNumber(const PassParamValue &v) {
    return std::holds_alternative<int64_t>(v) || std::holds_alternative<double>(v);
}
double asDouble(const PassParamValue &v) {
    return std::holds_alternative<int64_t>(v) ? static_cast<double>(std::get<int64_t>(v))
                                              : std::get<double>(v);
}

PassParamValue evalLiteral(const Literal &lit) {
    const std::string &text = lit.data();
    switch (lit.type()) {
    case LiteralType::Boolean:
        return text == "true";
    case LiteralType::String:
        return decodeEscapes(text);
    case LiteralType::Integer: {
        const IntegerLiteral parsed = parseIntegerLiteral(text);
        if (parsed.status != IntegerLiteralStatus::Ok) {
            throw EvalError{std::format("the integer '{}' is out of range or malformed", text)};
        }
        if (parsed.inexact) {
            throw EvalError{std::format("'{}' is not an integer; write it as a float", text)};
        }
        return parsed.value;
    }
    case LiteralType::Real:
        try {
            return parseNumber<double>(text);
        } catch (const std::exception &) {
            throw EvalError{std::format("the number '{}' is malformed or out of range", text)};
        }
    case LiteralType::FString:
        throw EvalError{"formatted strings are not constants"};
    case LiteralType::Imaginary:
        throw EvalError{"a complex number is not a parameter value"};
    case LiteralType::Null:
        // `null` is the value of a nullable parameter, and of nothing else: whether the
        // declaration allows it is `fits`, not this reader.
        return std::monostate{};
    }
    throw EvalError{"unsupported literal"};
}

PassParamValue evalNode(const ast::node_ptr_t &node);

PassParamValue evalUnary(ast::UnaryDataOp op, const PassParamValue &v) {
    switch (op) {
    case ast::UnaryDataOp::Not:
        if (auto *b = std::get_if<bool>(&v))
            return !*b;
        throw EvalError{std::format("'!' needs a bool, not a {}", passValueKind(v))};
    case ast::UnaryDataOp::Neg:
        if (auto *i = std::get_if<int64_t>(&v)) {
            if (*i == INT64_MIN)
                throw EvalError{"integer overflow in negation"};
            return -*i;
        }
        if (auto *d = std::get_if<double>(&v))
            return -*d;
        throw EvalError{std::format("'-' needs a number, not a {}", passValueKind(v))};
    case ast::UnaryDataOp::Inv:
        if (auto *i = std::get_if<int64_t>(&v))
            return ~*i;
        throw EvalError{std::format("'~' needs an int, not a {}", passValueKind(v))};
    }
    throw EvalError{"unsupported operator"};
}

PassParamValue evalBinary(ast::BinaryDataOp op, const PassParamValue &a, const PassParamValue &b) {
    using Op       = ast::BinaryDataOp;
    const auto bad = [&]() -> EvalError {
        return EvalError{std::format(
            "operator '{}' does not apply to {} and {}",
            ast::to_string(op),
            passValueKind(a),
            passValueKind(b))};
    };
    switch (op) {
    case Op::And:
    case Op::LogicalAnd:
    case Op::Or:
    case Op::LogicalOr:
        if (std::holds_alternative<bool>(a) && std::holds_alternative<bool>(b)) {
            const bool x = std::get<bool>(a), y = std::get<bool>(b);
            return (op == Op::And || op == Op::LogicalAnd) ? (x && y) : (x || y);
        }
        throw bad();
    case Op::Eq:
    case Op::Neq:
    case Op::StrictEq:
    case Op::StrictNeq: {
        bool eq;
        if (isNumber(a) && isNumber(b)) {
            eq = (std::holds_alternative<int64_t>(a) && std::holds_alternative<int64_t>(b))
                     ? std::get<int64_t>(a) == std::get<int64_t>(b)
                     : asDouble(a) == asDouble(b);
        } else if (a.index() == b.index()) {
            eq = a == b;
        } else {
            throw bad();
        }
        return (op == Op::Eq || op == Op::StrictEq) ? eq : !eq;
    }
    case Op::Less:
    case Op::LessEq:
    case Op::Greater:
    case Op::GreaterEq: {
        int cmp;
        if (std::holds_alternative<int64_t>(a) && std::holds_alternative<int64_t>(b)) {
            const int64_t x = std::get<int64_t>(a), y = std::get<int64_t>(b);
            cmp = x < y ? -1 : x > y ? 1 : 0;
        } else if (isNumber(a) && isNumber(b)) {
            const double x = asDouble(a), y = asDouble(b);
            cmp = x < y ? -1 : x > y ? 1 : 0;
        } else if (
            std::holds_alternative<std::string>(a) && std::holds_alternative<std::string>(b)) {
            cmp = std::get<std::string>(a).compare(std::get<std::string>(b));
        } else {
            throw bad();
        }
        return op == Op::Less      ? cmp < 0
               : op == Op::LessEq  ? cmp <= 0
               : op == Op::Greater ? cmp > 0
                                   : cmp >= 0;
    }
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Mod:
    case Op::Pow: {
        if (op == Op::Add && std::holds_alternative<std::string>(a) &&
            std::holds_alternative<std::string>(b)) {
            return std::get<std::string>(a) + std::get<std::string>(b);
        }
        if (!isNumber(a) || !isNumber(b))
            throw bad();
        if (std::holds_alternative<int64_t>(a) && std::holds_alternative<int64_t>(b)) {
            const int64_t x = std::get<int64_t>(a), y = std::get<int64_t>(b);
            int64_t r     = 0;
            bool overflow = false;
            switch (op) {
            case Op::Add:
                overflow = __builtin_add_overflow(x, y, &r);
                break;
            case Op::Sub:
                overflow = __builtin_sub_overflow(x, y, &r);
                break;
            case Op::Mul:
                overflow = __builtin_mul_overflow(x, y, &r);
                break;
            case Op::Div:
            case Op::Mod:
                if (y == 0)
                    throw EvalError{"division by zero"};
                if (x == INT64_MIN && y == -1)
                    throw EvalError{"integer overflow"};
                r = op == Op::Div ? x / y : x % y;
                break;
            case Op::Pow: {
                if (y < 0)
                    throw EvalError{"an int raised to a negative power; use a float"};
                r = 1;
                for (int64_t k = 0; k < y && !overflow; ++k)
                    overflow = __builtin_mul_overflow(r, x, &r);
                break;
            }
            default:
                break;
            }
            if (overflow)
                throw EvalError{"integer overflow"};
            return r;
        }
        const double x = asDouble(a), y = asDouble(b);
        switch (op) {
        case Op::Add:
            return x + y;
        case Op::Sub:
            return x - y;
        case Op::Mul:
            return x * y;
        case Op::Div:
            return x / y;
        case Op::Mod:
            return std::fmod(x, y);
        default:
            return std::pow(x, y);
        }
    }
    default:
        throw EvalError{
            std::format("operator '{}' is not allowed in a constant", ast::to_string(op))};
    }
}

PassParamValue evalNode(const ast::node_ptr_t &node) {
    if (node->type() != ast::LoadType::Data) {
        throw EvalError{"not a constant expression"};
    }
    const auto data = std::dynamic_pointer_cast<ast::DataLoad>(node->load());
    switch (data->dataType()) {
    case ast::DataType::Literal:
        return evalLiteral(node->loadAs<ast::LiteralLoad>()->value());
    case ast::DataType::UnaryExpr:
        return evalUnary(node->loadAs<ast::UnaryExprLoad>()->op(), evalNode(node->at(0)));
    case ast::DataType::BinaryExpr:
        return evalBinary(
            node->loadAs<ast::BinaryExprLoad>()->op(),
            evalNode(node->at(0)),
            evalNode(node->at(1)));
    case ast::DataType::Ref:
        throw EvalError{std::format(
            "'{}' is not a constant (only literals and operators on them are allowed)",
            node->loadAs<ast::RefDataLoad>()->ref().toString())};
    case ast::DataType::Array: {
        // `[0,1]`: one element per item, and an element of a constant array is an int. This is
        // how a declared `int[]` parameter is written (`axes=[0,1]`), the same array constant the
        // language writes in source; the declaration's type gives it its element type, so `[]` is
        // the empty array of the declared element type.
        std::vector<int64_t> elements;
        const auto &items = node->atAs<ast::RepeatedLoad>(0);
        for (const auto &item : *items) {
            const PassParamValue element = evalNode(item);
            const auto *number           = std::get_if<int64_t>(&element);
            if (number == nullptr) {
                throw EvalError{std::format(
                    "an array element is {}, and an array constant is one of ints",
                    passValueKind(element))};
            }
            elements.push_back(*number);
        }
        return elements;
    }
    default:
        throw EvalError{"only bool, int, float, string, int[] and null constants are allowed"};
    }
}

std::string kindWithArticle(const PassParamValue &value) {
    if (std::holds_alternative<std::monostate>(value)) {
        return "null";
    }
    const char *kind = passValueKind(value);
    return (kind[0] == 'i' ? "an " : "a ") + std::string(kind);
}

bool isIdentifierChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

} // namespace

// -----------------------------------------------------------------------------
// declarePassParams
// -----------------------------------------------------------------------------

namespace {

const char *scalarTypeName(const std::string &written) {
    if (written == "bool") {
        return "bool";
    }
    if (written == "int" || written == "i32" || written == "i64" || written == "int32" ||
        written == "int64") {
        return "int";
    }
    if (written == "float" || written == "f32" || written == "f64" || written == "float32" ||
        written == "float64") {
        return "float";
    }
    if (written == "string" || written == "str") {
        return "string";
    }
    return nullptr;
}

/// What a declaration writes for one parameter: the type the word is read by, whether `null` is a
/// value of it, and the type as the declaration wrote it (for a message).
struct DeclaredParamType {
    PassParamType type = PassParamType::Bool;
    bool nullable      = false;
    std::string written;
};

/// The type one type node writes, as source writes it: `float[]`, `T?`, and
/// `(n: Node, inputs: float[]) => float` for a function. A message about a parameter shows the type
/// the declaration gave it, and a function's type is more than its name.
std::string typeText(const ast::node_ptr_t &node);

/// The parameters of a function type's list (`(n: Node, inputs: float[]) => float`): `n: Node,
/// inputs: float[]`.
std::string paramListText(const ast::node_ptr_t &list) {
    std::string text;
    for (size_t i = 0; i < list->size(); ++i) {
        const auto &pair = list->at(i);
        const auto named = std::dynamic_pointer_cast<ast::NamedPairLoad>(pair->load());
        if (named == nullptr) {
            continue;
        }
        if (!text.empty()) {
            text += ", ";
        }
        text += named->getRef().toString() + ": " +
                (pair->size() > 0 ? typeText(pair->at(0)) : std::string("type"));
    }
    return text;
}

std::string typeText(const ast::node_ptr_t &node) {
    const auto load = std::dynamic_pointer_cast<ast::TypeLoad>(node->load());
    if (load == nullptr) {
        return "type";
    }
    switch (load->typeType()) {
    case ast::TypeType::Ref:
        return node->loadAs<ast::RefTypeLoad>()->ref().toString();
    case ast::TypeType::Array:
        return (node->size() > 0 ? typeText(node->at(0)) : std::string("type")) + "[]";
    case ast::TypeType::Null: {
        const auto mark      = std::dynamic_pointer_cast<ast::NullableTypeLoad>(load);
        const bool fallible  = mark != nullptr && mark->fallible();
        const std::string in = node->size() > 0 ? typeText(node->at(0)) : std::string("type");
        return in + (fallible ? "!" : "?");
    }
    case ast::TypeType::Func: {
        // `with <...>` is child 0, the ordinary parameters child 1, the exit type child 2.
        const std::string with = node->size() > 0 ? paramListText(node->at(0)) : std::string();
        const std::string norm = node->size() > 1 ? paramListText(node->at(1)) : std::string();
        std::string exit       = "void";
        if (node->size() > 2 && node->at(2)->size() > 0) {
            exit = typeText(node->at(2)->at(0));
        }
        return "(" + (with.empty() ? norm : "with <" + with + "> " + norm) + ") => " + exit;
    }
    default:
        return ast::to_string(load->typeType());
    }
}

/// The type of one `with` parameter, read from the type the declaration wrote. A pass parameter
/// is a bool, an int, a float, a string, an `int[]`, or a function; any of them may carry the `?`
/// that says `null` is a value of it (design principles 9.3: the declared type decides how the
/// value is read). Every other type is refused: the pipeline can only read a value for these.
DeclaredParamType declaredParamType(const ast::node_ptr_t &typeNode, const std::string &parameter) {
    const ast::node_ptr_t *node = &typeNode;
    ast::node_ptr_t inner; // the type under a `T?`, kept alive while it is read
    bool nullable = false;
    std::string written;
    if (const auto load = std::dynamic_pointer_cast<ast::TypeLoad>((*node)->load());
        load != nullptr && load->typeType() == ast::TypeType::Null) {
        const auto nullableType = std::dynamic_pointer_cast<ast::NullableTypeLoad>(load);
        if (nullableType == nullptr || nullableType->fallible()) {
            throw std::runtime_error(
                std::format(
                    "the parameter '{}' has a type that is not a pass parameter type",
                    parameter));
        }
        nullable = true;
        if ((*node)->size() == 0) {
            throw std::runtime_error(
                std::format(
                    "the parameter '{}' has a type that is not a pass parameter type",
                    parameter));
        }
        inner = (*node)->at(0);
        node  = &inner;
    }
    const auto load = std::dynamic_pointer_cast<ast::TypeLoad>((*node)->load());
    if (load == nullptr) {
        throw std::runtime_error(
            std::format(
                "the parameter '{}' has a type that is not a pass parameter type",
                parameter));
    }
    DeclaredParamType declared;
    if (load->typeType() == ast::TypeType::Func) {
        // A function parameter: the word names a function value (`<module>::<function>`), which
        // the pipeline resolves before the pass is built (camel/execute/pass/params.h). The type
        // as written is kept for the messages.
        declared.type     = PassParamType::Function;
        declared.nullable = nullable;
        declared.written  = typeText(*node) + (nullable ? "?" : "");
        return declared;
    }
    if (load->typeType() == ast::TypeType::Ref) {
        const std::string ref = (*node)->loadAs<ast::RefTypeLoad>()->ref().toString();
        const char *scalar    = scalarTypeName(ref);
        if (scalar == nullptr) {
            throw std::runtime_error(
                std::format(
                    "the parameter '{}' has the type '{}'; a pass parameter is bool, int, float, "
                    "string, int[] or a function",
                    parameter,
                    ref));
        }
        declared.type     = scalar[0] == 'b'   ? PassParamType::Bool
                            : scalar[0] == 'i' ? PassParamType::Int
                            : scalar[0] == 'f' ? PassParamType::Float
                                               : PassParamType::String;
        declared.nullable = nullable;
        return declared;
    }
    if (load->typeType() == ast::TypeType::Array) {
        // `int[]`: exactly one dimension, written without an extent (`[?]` fixes one and
        // `int[][]` is an array of arrays; neither is a value the pipeline reads).
        const auto array = std::dynamic_pointer_cast<ast::ArrayTypeLoad>(load);
        const auto &dims = array->dims();
        const bool bareDim =
            dims.size() == 1 && dims[0].pack == ast::DimPack::None && dims[0].extents.empty();
        // `Rule[]`: a rule set, the value the rewrite module's engine takes. Its element is a value
        // type and not a scalar, so the recursion below would refuse it; the pipeline names this
        // one type, and a rule set is the only array a pass parameter may hold besides `int[]`.
        if (bareDim && (*node)->size() > 0) {
            const auto element =
                std::dynamic_pointer_cast<ast::RefTypeLoad>((*node)->at(0)->load());
            if (element != nullptr && element->ref().toString() == "Rule") {
                declared.type     = PassParamType::RuleArray;
                declared.nullable = false;
                declared.written  = "Rule[]";
                return declared;
            }
        }
        const auto element = (*node)->size() > 0 ? declaredParamType((*node)->at(0), parameter)
                                                 : DeclaredParamType{};
        if (!bareDim || element.type != PassParamType::Int || element.nullable) {
            const std::string elementText = element.written.empty() ? "that" : element.written;
            throw std::runtime_error(
                std::format(
                    "the parameter '{}' has the type '{}'; an array parameter is `int[]`",
                    parameter,
                    elementText + "[]" + (nullable ? "?" : "")));
        }
        declared.type     = PassParamType::IntArray;
        declared.nullable = nullable;
        return declared;
    }
    throw std::runtime_error(
        std::format("the parameter '{}' has a type that is not a pass parameter type", parameter));
}

PassParamValue zeroValue(PassParamType type) {
    switch (type) {
    case PassParamType::Bool:
        return false;
    case PassParamType::Int:
        return int64_t{0};
    case PassParamType::Float:
        return 0.0;
    case PassParamType::String:
        return std::string();
    case PassParamType::IntArray:
        return std::vector<int64_t>();
    case PassParamType::RuleArray:
        // A rule set is a value: the value is the call the default wrote (see readPassParams).
        return std::string();
    case PassParamType::Function:
        // A function has no default: the parameter is required (see readPassParams).
        return std::string();
    }
    return false;
}

/// The parameters of a declaration are the NamedPair children of its function type, in order.
void collectParamPairs(const ast::node_ptr_t &node, std::vector<ast::node_ptr_t> &out) {
    if (node->type() == ast::LoadType::NamedPair) {
        out.push_back(node);
        return;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        collectParamPairs(node->at(i), out);
    }
}

std::string
firstParseError(const std::shared_ptr<camel::core::error::Diagnostics> &diags, std::string prefix) {
    const auto errors = diags->errors();
    if (errors.empty()) {
        return prefix;
    }
    std::string why = prefix + ": " + errors.front()->message;
    while (!why.empty() && why.back() == '.') {
        why.pop_back();
    }
    return why;
}

} // namespace

std::vector<PassParam> camel::execute::detail::readPassParams(
    const ast::node_ptr_t &withParams, std::string_view passName) {
    std::vector<PassParam> declared;
    try {
        std::vector<ast::node_ptr_t> pairs;
        collectParamPairs(withParams, pairs);
        bool sawDefault = false;
        std::string defaulted;
        for (const auto &pair : pairs) {
            const auto named = pair->loadAs<ast::NamedPairLoad>();
            if (named->isRest() || named->isVar() || named->isConst() || named->isConstas() ||
                named->isTupleParam()) {
                throw std::runtime_error(
                    std::format(
                        "pass declaration '{}': the parameter '{}' is not an ordinary parameter",
                        passName,
                        named->getRef().toString()));
            }
            const std::string name = named->getRef().toString();
            if (pair->size() == 0 || pair->at(0)->type() != ast::LoadType::Type) {
                throw std::runtime_error(
                    std::format(
                        "pass declaration '{}': the parameter '{}' has no type",
                        passName,
                        name));
            }
            PassParam param;
            param.name = name;
            try {
                const DeclaredParamType declared = declaredParamType(pair->at(0), name);
                param.type                       = declared.type;
                param.nullable                   = declared.nullable;
                param.written                    = declared.written;
            } catch (const std::exception &e) {
                throw std::runtime_error(
                    std::format("pass declaration '{}': {}", passName, e.what()));
            }
            if (param.type == PassParamType::Function) {
                // A function parameter takes a function value, and a value is not a constant: the
                // declaration cannot hold a default for it. Written `T?`, its absent value is
                // `null` (the parameter is not required); otherwise every call writes the name.
                if (pair->size() > 1 && pair->at(1)->size() > 0) {
                    throw std::runtime_error(
                        std::format(
                            "pass declaration '{}': the parameter '{}' is a function, and a "
                            "function "
                            "parameter has no default: every call writes the function's name",
                            passName,
                            name));
                }
                param.defaultValue = std::monostate{};
                param.required     = !param.nullable;
                declared.push_back(std::move(param));
                continue;
            }
            if (param.type == PassParamType::RuleArray) {
                // A rule set is a value, and a value is not a constant: the default names the
                // function that answers it, `rules::optimizer_rules()`, written as the call it is.
                // The pipeline calls it once, while it reads the pipeline, and hands the pass the
                // value (camel/execute/pass/params.h).
                //
                // `[]` is that same value written as a literal: an empty set, "no extra rules".
                // It is read here, in this branch and nowhere else, as the call of the function
                // that answers it (`rules::no_rules()`), so `[]` travels the one path a rule set
                // travels -- no second way of making an empty value exists.
                std::string qualified;
                if (pair->size() > 1 && pair->at(1)->size() > 0) {
                    const auto &expr = pair->at(1)->at(0);
                    // `[]` is read by the form it is written in: an array literal has the elements
                    // it lists, and no others, so the empty one says "no extra rules".
                    const auto *array =
                        expr != nullptr && expr->type() == ast::LoadType::Data
                            ? dynamic_cast<const ast::ArrayDataLoad *>(expr->load().get())
                            : nullptr;
                    if (array != nullptr && array->geneCode() == "[]") {
                        qualified = "rules::no_rules";
                    }
                }
                if (pair->size() > 1 && pair->at(1)->size() > 0 && qualified.empty()) {
                    const auto &expr = pair->at(1)->at(0);
                    // A call is a `Call` node whose children are the callee and the two argument
                    // lists (camel/parse/ast/data.h, ReservedDataOp::Call); `f()` writes no
                    // argument, so both lists are empty.
                    const ast::ReservedExprLoad *call = nullptr;
                    if (expr->type() == ast::LoadType::Data) {
                        call = dynamic_cast<const ast::ReservedExprLoad *>(expr->load().get());
                    }
                    bool noArguments = call != nullptr && call->op() == ast::ReservedDataOp::Call &&
                                       expr->size() >= 2;
                    for (size_t i = 1; noArguments && i < expr->size(); ++i) {
                        const auto &list = expr->at(i);
                        if (list != nullptr && list->size() > 0) {
                            noArguments = false;
                        }
                    }
                    if (noArguments) {
                        const auto &callee = expr->at(0);
                        if (callee != nullptr && callee->type() == ast::LoadType::Data) {
                            const auto *ref =
                                dynamic_cast<const ast::RefDataLoad *>(callee->load().get());
                            if (ref != nullptr) {
                                qualified = ref->ref().toString();
                            }
                        }
                    }
                }
                const size_t lastColon = qualified.rfind("::");
                if (lastColon == std::string::npos || lastColon == 0 ||
                    lastColon + 2 >= qualified.size()) {
                    throw std::runtime_error(
                        std::format(
                            "pass declaration '{}': the default of '{}' is not a call of a "
                            "function; a rule set's default is `rules::<function>()`",
                            passName,
                            name));
                }
                param.defaultValue = qualified + "()";
                param.required     = false;
                declared.push_back(std::move(param));
                continue;
            }
            if (pair->size() > 1 && pair->at(1)->size() > 0) {
                const auto &expr = pair->at(1)->at(0);
                PassParamValue value;
                try {
                    value = evalNode(expr);
                } catch (const EvalError &e) {
                    throw std::runtime_error(
                        std::format(
                            "pass declaration '{}': the default of '{}' is not a constant: {}",
                            passName,
                            name,
                            e.message));
                }
                if (param.type == PassParamType::Float && std::holds_alternative<int64_t>(value)) {
                    value = static_cast<double>(std::get<int64_t>(value));
                }
                if (!passValueFits(param.type, param.nullable, value)) {
                    throw std::runtime_error(
                        std::format(
                            "pass declaration '{}': the default of '{}' is {}, not {}",
                            passName,
                            name,
                            kindWithArticle(value),
                            passParamTypeName(param.type, param.nullable)));
                }
                param.defaultValue = std::move(value);
                param.required     = false;
                sawDefault         = true;
                defaulted          = name;
            } else {
                if (sawDefault) {
                    throw std::runtime_error(
                        std::format(
                            "pass declaration '{}': the parameter '{}' has no default and follows "
                            "'{}', which has one",
                            passName,
                            name,
                            defaulted));
                }
                param.defaultValue = zeroValue(param.type);
                param.required     = true;
            }
            declared.push_back(std::move(param));
        }
    } catch (const std::out_of_range &) {
        throw std::runtime_error(
            std::format("pass declaration '{}': the parameters could not be read", passName));
    }
    return declared;
}

// -----------------------------------------------------------------------------
// parseSpec
// -----------------------------------------------------------------------------

std::optional<ParamProblem>
camel::execute::detail::parseSpec(const std::string &spec, ParsedSpec &out) {
    out                       = {};
    const size_t firstContent = spec.find_first_not_of(" \t\r\n");
    if (firstContent == std::string::npos) {
        ParamProblem problem;
        problem.kind   = ParamProblemKind::Syntax;
        problem.text   = "the pass specification is empty";
        problem.column = 0;
        problem.length = 1;
        return problem;
    }
    size_t nameEnd = firstContent;
    while (nameEnd < spec.size() && !std::isspace(static_cast<unsigned char>(spec[nameEnd]))) {
        ++nameEnd;
    }
    out.name = spec.substr(firstContent, nameEnd - firstContent);

    // A parameter is a word of its own after the name. The parentheses form is gone.
    if (const size_t open = out.name.find('('); open != std::string::npos) {
        ParamProblem problem;
        problem.kind   = ParamProblemKind::Syntax;
        problem.text   = "a pass parameter is written key=value after the pass name, not in "
                         "parentheses";
        problem.column = firstContent + open;
        problem.length = 1;
        return problem;
    }

    size_t cursor = nameEnd;
    while (true) {
        while (cursor < spec.size() && std::isspace(static_cast<unsigned char>(spec[cursor]))) {
            ++cursor;
        }
        if (cursor >= spec.size()) {
            break;
        }
        const size_t wordStart = cursor;
        std::string word;
        char quote = 0;
        while (cursor < spec.size()) {
            const char c = spec[cursor];
            if (quote != 0) {
                word += c;
                ++cursor;
                if (c == '\\' && cursor < spec.size()) {
                    word += spec[cursor++];
                } else if (c == quote) {
                    quote = 0;
                }
                continue;
            }
            if (c == '"' || c == '\'') {
                quote = c;
                word += c;
                ++cursor;
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(c))) {
                break;
            }
            word += c;
            ++cursor;
        }
        if (quote != 0) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Syntax;
            problem.text   = std::format("'{}': the string is not closed", word);
            problem.column = wordStart;
            problem.length = word.size();
            return problem;
        }
        const size_t equals = word.find('=');
        if (equals == std::string::npos) {
            ParamProblem problem;
            problem.kind = ParamProblemKind::Syntax;
            if (const size_t colon = word.find(':');
                colon != std::string::npos && word.find("::") == std::string::npos) {
                problem.text = std::format(
                    "'{}': a pass parameter is written key=value on the command line; "
                    "key: value is the spelling of a named argument in Camel source",
                    word);
            } else {
                problem.text =
                    std::format("'{}' is not a parameter: a parameter is written key=value", word);
            }
            problem.column = wordStart;
            problem.length = word.size();
            return problem;
        }
        const std::string key   = word.substr(0, equals);
        const std::string value = word.substr(equals + 1);
        if (key.empty() || !std::all_of(key.begin(), key.end(), isIdentifierChar)) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Syntax;
            problem.text   = std::format("'{}' is not a parameter name", key);
            problem.column = wordStart;
            problem.length = word.size();
            return problem;
        }
        if (value.empty()) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Syntax;
            problem.text   = std::format("the parameter '{}' has no value", key);
            problem.column = wordStart;
            problem.length = word.size();
            return problem;
        }

        // The value is a Camel constant expression, read by the language's parser as the value
        // of one named argument. Whether it has to be one is the declaration's business: a bool,
        // int or float parameter takes a constant of its type, while a string parameter takes the
        // word as written (design principles 9.3). The declaration is not known here, so a value
        // that does not read as a constant keeps its text and the reason, and `bindArgs` asks for
        // the one the declared type needs.
        WrittenParam param;
        param.key                = key;
        param.raw                = value;
        param.column             = wordStart;
        param.length             = word.size();
        const std::string source = "let v = f(" + key + ": " + value + ");\n";
        auto sources             = std::make_shared<camel::source::SourceContext>();
        auto diags               = std::make_shared<camel::core::error::Diagnostics>(
            "pass",
            "<pass specification>",
            sources);
        camel::parse::CamelParser parser(diags);
        parser.setSourceContext(sources);
        std::istringstream is(source);
        if (!parser.parse(is) || diags->hasErrors() || !parser.ast()) {
            param.constantProblem =
                firstParseError(diags, std::format("the value of '{}' is not a constant", key));
            out.params.push_back(std::move(param));
            continue;
        }
        try {
            const auto &call  = parser.ast()->at(2)->at(0)->at(1)->at(0);
            const auto &named = call->at(2)->at(0);
            param.value       = evalNode(named->at(0));
            param.isConstant  = true;
        } catch (const std::out_of_range &) {
            param.constantProblem = std::format("the value of '{}' could not be read", key);
        } catch (const EvalError &e) {
            param.constantProblem =
                std::format("the value of '{}' is not a constant: {}", key, e.message);
        }
        out.params.push_back(std::move(param));
    }
    return std::nullopt;
}
