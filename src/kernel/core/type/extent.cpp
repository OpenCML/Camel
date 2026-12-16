// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/extent.h"

namespace camel::core::type {

ExtentCallEvaluator &extentCallEvaluator() {
    // One for the process: the compiler installs it while it builds and the kernel's extent
    // evaluation asks it. The storage is here rather than in the header so the two libraries share
    // the evaluator in the split build.
    static thread_local ExtentCallEvaluator evaluator;
    return evaluator;
}

std::shared_ptr<const ExtentExpr> ExtentExpr::makeCall(
    std::shared_ptr<const void> call, std::vector<std::string> names, std::string text) {
    auto expr       = std::make_shared<ExtentExpr>();
    expr->op        = Op::Call;
    expr->call      = std::move(call);
    expr->callNames = std::move(names);
    expr->name      = std::move(text);
    return expr;
}

std::optional<int64_t> ExtentExpr::evaluate(const ExtentValues &values) const {
    switch (op) {
    case Op::Constant:
        return value;
    case Op::Name: {
        auto it = values.find(name);
        if (it == values.end()) {
            return std::nullopt;
        }
        return it->second;
    }
    case Op::Neg: {
        auto inner = lhs->evaluate(values);
        return inner ? std::optional<int64_t>(-*inner) : std::nullopt;
    }
    case Op::Call: {
        for (const std::string &used : callNames) {
            if (!values.contains(used)) {
                return std::nullopt;
            }
        }
        const ExtentCallEvaluator &evaluator = extentCallEvaluator();
        return evaluator ? evaluator(call, values) : std::nullopt;
    }
    default:
        break;
    }
    const auto a = lhs->evaluate(values);
    const auto b = rhs->evaluate(values);
    if (!a || !b) {
        return std::nullopt;
    }
    switch (op) {
    case Op::Add:
        return *a + *b;
    case Op::Sub:
        return *a - *b;
    case Op::Mul:
        return *a * *b;
    case Op::Div:
        return *b == 0 ? std::nullopt : std::optional<int64_t>(*a / *b);
    case Op::Mod:
        return *b == 0 ? std::nullopt : std::optional<int64_t>(*a % *b);
    default:
        return std::nullopt;
    }
}

void ExtentExpr::collectNames(std::set<std::string> &out) const {
    if (op == Op::Name) {
        out.insert(name);
    }
    if (op == Op::Call) {
        out.insert(callNames.begin(), callNames.end());
    }
    if (lhs) {
        lhs->collectNames(out);
    }
    if (rhs) {
        rhs->collectNames(out);
    }
}

std::string ExtentExpr::toString() const {
    switch (op) {
    case Op::Constant:
        return std::to_string(value);
    case Op::Name:
        return name;
    case Op::Neg:
        return "-" + lhs->toString();
    case Op::Call:
        return name;
    default:
        break;
    }
    const char *symbol = op == Op::Add   ? " + "
                         : op == Op::Sub ? " - "
                         : op == Op::Mul ? " * "
                         : op == Op::Div ? " / "
                                         : " % ";
    const auto wrap    = [](const ExtentExpr &e) {
        const bool simple = e.op == Op::Constant || e.op == Op::Name;
        return simple ? e.toString() : "(" + e.toString() + ")";
    };
    return wrap(*lhs) + symbol + wrap(*rhs);
}

ExtentForm
ExtentForm::linear(int64_t constant, std::vector<std::pair<std::string, int64_t>> terms) {
    ExtentForm form;
    form.constant_ = constant;
    // Terms over the same name are added up (`n + n` is `2 * n`); the map keeps them sorted
    // by name, which is the canonical form two extents are compared in.
    std::map<std::string, int64_t> merged;
    for (auto &[name, coefficient] : terms) {
        if (coefficient != 0) {
            merged[std::move(name)] += coefficient;
        }
    }
    for (auto &[name, coefficient] : merged) {
        if (coefficient != 0) {
            form.terms_.emplace_back(name, coefficient);
        }
    }
    form.kind_ = form.terms_.empty() ? Kind::Constant : Kind::Linear;
    return form;
}

ExtentForm ExtentForm::computed(std::shared_ptr<const ExtentExpr> expr) {
    ExtentForm form;
    form.kind_ = Kind::Computed;
    form.expr_ = std::move(expr);
    std::set<std::string> names;
    form.expr_->collectNames(names);
    form.names_.assign(names.begin(), names.end());
    return form;
}

std::vector<std::string> ExtentForm::usedNames() const {
    std::vector<std::string> out;
    for (const auto &[name, coefficient] : terms_) {
        out.push_back(name);
    }
    out.insert(out.end(), names_.begin(), names_.end());
    return out;
}

std::optional<int64_t> ExtentForm::evaluate(const ExtentValues &values) const {
    if (kind_ == Kind::Unknown) {
        return std::nullopt;
    }
    if (kind_ == Kind::Computed) {
        return expr_->evaluate(values);
    }
    int64_t result = constant_;
    for (const auto &[name, coefficient] : terms_) {
        auto it = values.find(name);
        if (it == values.end()) {
            return std::nullopt;
        }
        result += coefficient * it->second;
    }
    return result;
}

bool ExtentForm::bind(int64_t value, ExtentValues &values) const {
    if (kind_ == Kind::Unknown || kind_ == Kind::Computed) {
        // A computed extent is not solved for its names; it is checked once they are bound.
        return true;
    }
    if (kind_ == Kind::Constant) {
        return constant_ == value;
    }
    int64_t rest                                   = value - constant_;
    const std::pair<std::string, int64_t> *unbound = nullptr;
    size_t unboundCount                            = 0;
    for (const auto &term : terms_) {
        auto it = values.find(term.first);
        if (it == values.end()) {
            ++unboundCount;
            unbound = &term;
        } else {
            rest -= term.second * it->second;
        }
    }
    if (unboundCount == 0) {
        return rest == 0;
    }
    if (unboundCount == 1) {
        if (rest % unbound->second != 0) {
            return false;
        }
        values[unbound->first] = rest / unbound->second;
    }
    return true;
}

std::string ExtentForm::toString() const {
    if (kind_ == Kind::Unknown) {
        return "?";
    }
    if (kind_ == Kind::Computed) {
        return expr_->toString();
    }
    if (terms_.empty()) {
        return std::to_string(constant_);
    }
    std::string result;
    for (const auto &[name, coefficient] : terms_) {
        const bool negative     = coefficient < 0;
        const int64_t magnitude = negative ? -coefficient : coefficient;
        if (result.empty()) {
            result += negative ? "-" : "";
        } else {
            result += negative ? " - " : " + ";
        }
        if (magnitude != 1) {
            result += std::to_string(magnitude) + " * ";
        }
        result += name;
    }
    if (constant_ > 0) {
        result += " + " + std::to_string(constant_);
    } else if (constant_ < 0) {
        result += " - " + std::to_string(-constant_);
    }
    return result;
}

std::optional<ExtentForm> ExtentForm::substituteNames(const ExtentFormValues &forms) const {
    if (kind_ == Kind::Unknown) {
        return *this;
    }
    if (kind_ == Kind::Computed) {
        // Rewriting the expression would need an expression the extent layer cannot hold here, so
        // a computed extent that would have to change is left to its caller.
        for (const std::string &name : usedNames()) {
            if (forms.find(name) != forms.end()) {
                return std::nullopt;
            }
        }
        return *this;
    }
    int64_t constant = constant_;
    std::vector<std::pair<std::string, int64_t>> terms;
    terms.reserve(terms_.size());
    for (const auto &[name, coefficient] : terms_) {
        const auto found = forms.find(name);
        if (found == forms.end()) {
            terms.emplace_back(name, coefficient);
            continue;
        }
        const ExtentForm &form = found->second;
        if (form.kind_ == Kind::Unknown || form.kind_ == Kind::Computed) {
            return std::nullopt;
        }
        constant += coefficient * form.constant_;
        for (const auto &[inner, innerCoefficient] : form.terms_) {
            terms.emplace_back(inner, coefficient * innerCoefficient);
        }
    }
    return ExtentForm::linear(constant, std::move(terms));
}

} // namespace camel::core::type
