// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "pass_spec.h"

#include "camel/utils/escape.h"
#include "camel/utils/token.h"

#include <algorithm>
#include <cctype>
#include <atomic>
#include <cmath>
#include <format>
#include <set>
#include <sstream>
#include <stdexcept>

using namespace camel::execute::detail;

// -----------------------------------------------------------------------------
// PassArgs
// -----------------------------------------------------------------------------

std::string passParamTypeName(PassParamType type, bool nullable) {
    const char *base = "?";
    switch (type) {
    case PassParamType::Bool:
        base = "bool";
        break;
    case PassParamType::Int:
        base = "int";
        break;
    case PassParamType::Float:
        base = "float";
        break;
    case PassParamType::String:
        base = "string";
        break;
    case PassParamType::IntArray:
        base = "int[]";
        break;
    case PassParamType::RuleArray:
        base = "Rule[]";
        break;
    case PassParamType::Function:
        base = "function";
        break;
    }
    return nullable ? std::string(base) + "?" : std::string(base);
}

std::string passParamValueText(const PassParamValue &value) {
    if (std::holds_alternative<std::monostate>(value)) {
        return "null";
    }
    if (const auto *b = std::get_if<bool>(&value)) {
        return *b ? "true" : "false";
    }
    if (const auto *i = std::get_if<int64_t>(&value)) {
        return std::to_string(*i);
    }
    if (const auto *d = std::get_if<double>(&value)) {
        return std::format("{}", *d);
    }
    if (const auto *a = std::get_if<std::vector<int64_t>>(&value)) {
        std::string text = "[";
        for (size_t i = 0; i < a->size(); ++i) {
            text += (i == 0 ? "" : ", ") + std::to_string((*a)[i]);
        }
        return text + "]";
    }
    if (const auto *names = std::get_if<std::vector<std::string>>(&value)) {
        // A rule set: the names the constant lists, as the declaration writes them.
        std::string text = "[";
        for (size_t i = 0; i < names->size(); ++i) {
            text += (i == 0 ? "" : ", ") + (*names)[i];
        }
        return text + "]";
    }
    return "\"" + std::get<std::string>(value) + "\"";
}

void PassArgs::set(const std::string &name, PassParamValue value, bool written) {
    values_[name]  = std::move(value);
    written_[name] = written;
}

void PassArgs::setFunction(const std::string &name, PassFunction function) {
    functions_[name] = std::move(function);
}

bool PassArgs::isFunction(const std::string &name) const {
    return functions_.find(name) != functions_.end();
}

const PassFunction &PassArgs::getFunction(const std::string &name) const {
    const auto it = functions_.find(name);
    if (it == functions_.end()) {
        throw std::logic_error(
            "pass parameter '" + name +
            "' is a function and the pipeline did not resolve it; a pass reads the value, never "
            "the text");
    }
    return it->second;
}

const PassParamValue &PassArgs::at(const std::string &name) const {
    auto it = values_.find(name);
    if (it == values_.end()) {
        throw std::logic_error("pass parameter '" + name + "' is not declared by the pass");
    }
    return it->second;
}

template <typename T> static const T &getAs(const PassParamValue &value, const std::string &name) {
    if (const T *p = std::get_if<T>(&value)) {
        return *p;
    }
    throw std::logic_error("pass parameter '" + name + "' is asked for with the wrong type");
}

bool PassArgs::getBool(const std::string &name) const { return getAs<bool>(at(name), name); }
int64_t PassArgs::getInt(const std::string &name) const { return getAs<int64_t>(at(name), name); }
double PassArgs::getFloat(const std::string &name) const { return getAs<double>(at(name), name); }
const std::string &PassArgs::getString(const std::string &name) const {
    return getAs<std::string>(at(name), name);
}
const std::vector<int64_t> &PassArgs::getIntArray(const std::string &name) const {
    return getAs<std::vector<int64_t>>(at(name), name);
}
const std::vector<std::string> &PassArgs::getRuleNames(const std::string &name) const {
    return getAs<std::vector<std::string>>(at(name), name);
}
bool PassArgs::isNull(const std::string &name) const {
    return std::holds_alternative<std::monostate>(at(name));
}
std::vector<std::string> PassArgs::names() const {
    std::vector<std::string> out;
    out.reserve(values_.size());
    for (const auto &[name, value] : values_) {
        out.push_back(name);
    }
    return out;
}
std::string PassArgs::text(const std::string &name) const {
    // A function parameter was resolved to a value; the text a report shows is the qualified name
    // the call wrote, not a quoted string.
    if (functions_.find(name) != functions_.end()) {
        const auto *text = std::get_if<std::string>(&at(name));
        return text != nullptr ? *text : std::string("null");
    }
    return passParamValueText(at(name));
}
bool PassArgs::given(const std::string &name) const {
    auto it = written_.find(name);
    return it != written_.end() && it->second;
}

PassDescriptor passWithoutParameters(PassFactory factory) {
    PassDescriptor d;
    d.make = [factory = std::move(factory)](
                 const camel::core::context::context_ptr_t &ctx,
                 const PassArgs &) { return factory(ctx); };
    return d;
}

// -----------------------------------------------------------------------------
// splitPassList
// -----------------------------------------------------------------------------

std::vector<std::string> splitPassList(std::string_view text) {
    std::vector<std::string> out;
    std::string current;
    char quote     = 0;
    const auto add = [&] {
        size_t first = current.find_first_not_of(" \t\r\n");
        if (first != std::string::npos) {
            size_t last = current.find_last_not_of(" \t\r\n");
            out.push_back(current.substr(first, last - first + 1));
        }
        current.clear();
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quote != 0) {
            current += c;
            if (c == '\\' && i + 1 < text.size()) {
                current += text[++i];
            } else if (c == quote) {
                quote = 0;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == ',') {
            add();
            continue;
        }
        current += c;
    }
    add();
    return out;
}

std::vector<std::string> groupPassWords(const std::vector<std::string> &words, size_t first) {
    std::vector<std::string> out;
    for (size_t i = first; i < words.size(); ++i) {
        const std::string &word = words[i];
        const size_t equals     = word.find('=');
        // A parameter is a word whose text before `=` is a bare name (`safe_fp=true`); a word
        // that is a whole pass (`std::fvm stats=""`) starts a specification of its own.
        const bool parameter =
            equals != std::string::npos && equals > 0 &&
            std::all_of(
                word.begin(), word.begin() + static_cast<std::ptrdiff_t>(equals), [](char c) {
                    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
                });
        if (parameter && !out.empty()) {
            out.back() += " " + word;
        } else {
            out.push_back(word);
        }
    }
    return out;
}

// -----------------------------------------------------------------------------
// Parameter values
// -----------------------------------------------------------------------------

const char *camel::execute::detail::passValueKind(const PassParamValue &v) {
    if (std::holds_alternative<bool>(v)) {
        return "bool";
    }
    if (std::holds_alternative<int64_t>(v)) {
        return "int";
    }
    if (std::holds_alternative<double>(v)) {
        return "float";
    }
    if (std::holds_alternative<std::vector<int64_t>>(v)) {
        return "int[]";
    }
    if (std::holds_alternative<std::vector<std::string>>(v)) {
        return "Rule[]";
    }
    if (std::holds_alternative<std::monostate>(v)) {
        return "null";
    }
    return "string";
}

bool camel::execute::detail::passValueFits(
    PassParamType type, bool nullable, const PassParamValue &value) {
    if (std::holds_alternative<std::monostate>(value)) {
        // `null` is a value only where the declaration wrote `T?`.
        return nullable;
    }
    switch (type) {
    case PassParamType::Bool:
        return std::holds_alternative<bool>(value);
    case PassParamType::Int:
        return std::holds_alternative<int64_t>(value);
    case PassParamType::Float:
        return std::holds_alternative<double>(value);
    case PassParamType::String:
        return std::holds_alternative<std::string>(value);
    case PassParamType::IntArray:
        return std::holds_alternative<std::vector<int64_t>>(value);
    case PassParamType::RuleArray:
        // A rule set is a constant: the names the declaration (or the word) lists, empty for `[]`.
        // Nothing is called to answer it, so the value is here and not resolved later.
        return std::holds_alternative<std::vector<std::string>>(value);
    case PassParamType::Function:
        // Until the pipeline resolves it, a function parameter's value is the qualified name the
        // call wrote; after that it is a value in `PassArgs`, and `null` where the type says so.
        return std::holds_alternative<std::string>(value);
    }
    return false;
}

std::string camel::execute::detail::describeParams(const std::vector<PassParam> &declared) {
    if (declared.empty()) {
        return "no parameters";
    }
    std::string text;
    for (const auto &p : declared) {
        if (!text.empty())
            text += ", ";
        text += p.name + ": " +
                (p.written.empty() ? passParamTypeName(p.type, p.nullable) : p.written);
        if (p.required) {
            text += " (required)";
            continue;
        }
        text += " = " + passParamValueText(p.defaultValue);
    }
    return text;
}

std::optional<ParamProblem> camel::execute::detail::bindArgs(
    const std::string &passName, const std::vector<PassParam> &declared, const ParsedSpec &parsed,
    PassArgs &args) {
    for (const auto &p : declared) {
        args.set(p.name, p.defaultValue, false);
    }
    std::set<std::string> seen;
    for (const auto &w : parsed.params) {
        const auto it = std::find_if(declared.begin(), declared.end(), [&](const PassParam &p) {
            return p.name == w.key;
        });
        if (it == declared.end()) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Unknown;
            problem.name   = w.key;
            problem.column = w.column;
            problem.length = w.key.size();
            return problem;
        }
        if (!seen.insert(w.key).second) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Duplicate;
            problem.name   = w.key;
            problem.column = w.column;
            problem.length = w.key.size();
            return problem;
        }
        // How the word is read is the declared type's business, not the text's (design
        // principles 10.3): a string parameter takes the word as written, so `out=model.onnx` names
        // that file, while a bool, int, float or `int[]` parameter takes a constant of its type
        // and refuses a bare word. A value the language read as a string constant keeps that
        // reading, which is how a quoted value with a space (`out="a b.onnx"`) arrives whole, and
        // `null` written for a nullable parameter is that parameter's null value.
        PassParamValue value;
        if (it->type == PassParamType::String || it->type == PassParamType::Function) {
            // A function parameter takes the word as written too: the qualified name of the
            // function value, which the pipeline resolves once it has a context to resolve it in
            // (it is not a constant, and the text is not the value).
            if (it->nullable && w.isConstant &&
                std::holds_alternative<std::monostate>(w.value)) {
                args.set(w.key, std::monostate{}, true);
                continue;
            }
            value = (w.isConstant && std::holds_alternative<std::string>(w.value)) ? w.value
                                                                                 : w.raw;
            args.set(w.key, std::move(value), true);
            continue;
        }
        if (!w.isConstant) {
            ParamProblem problem;
            problem.kind   = ParamProblemKind::Syntax;
            problem.text   = w.constantProblem;
            problem.name   = w.key;
            problem.column = w.column;
            problem.length = w.length;
            return problem;
        }
        value = w.value;
        if (it->type == PassParamType::Float && std::holds_alternative<int64_t>(value)) {
            value = static_cast<double>(std::get<int64_t>(value));
        }
        if (it->type == PassParamType::RuleArray) {
            // The written form of the empty set is the empty array constant `[]`, which the
            // language reads as an array of no elements; the declared type says which array, so
            // here it is the rule set it names and not an `int[]`. A set with rules in it would
            // name rule values, which no constant expression writes (a declaration cannot write
            // one either): leaving the array empty is the same value the declaration's default
            // gives, and a list of names stays "not a constant", the refusal it has always been.
            if (const auto *elements = std::get_if<std::vector<int64_t>>(&value);
                elements != nullptr && elements->empty()) {
                value = std::vector<std::string>{};
            }
        }
        if (!passValueFits(it->type, it->nullable, value)) {
            ParamProblem problem;
            problem.kind     = ParamProblemKind::WrongType;
            problem.name     = w.key;
            problem.found    = passValueKind(value);
            problem.expected = passParamTypeName(it->type, it->nullable);
            problem.column   = w.column;
            problem.length   = w.key.size();
            return problem;
        }
        args.set(w.key, std::move(value), true);
    }
    // A parameter without a default has to be written: the pass has no value to fall back to.
    for (const auto &p : declared) {
        if (p.required && !seen.contains(p.name)) {
            ParamProblem problem;
            problem.kind = ParamProblemKind::Missing;
            problem.name = p.name;
            return problem;
        }
    }
    return std::nullopt;
}


