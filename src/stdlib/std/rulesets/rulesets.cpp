// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "src/stdlib/std/rulesets/rulesets.h"

#include "camel/execute/pass/registration.h"
#include "camel/core/forward.h"
#include "camel/core/rule_index.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

namespace {

// One question of `query`: `family|head|arity`, or an operator on its own (`std:op/itod`), which
// asks for the key its rule is looked up under rather than for a rule under a key. The words are
// the program's, so a half-written one is reported rather than guessed at: guessing would answer a
// question nobody asked.
void answerKey(const std::string &word, std::ostream &os) {
    // The key a transform asks the family for, read off the operator itself (`ruleKeyOf`): a
    // conversion's is its destination's spelling, an operator written with a token has the token, a
    // module operator has its own name. `none` means the operator has no key at all, and a
    // transform refuses it by name -- a read of a variable converts nothing.
    //
    // Two spellings ask two questions. `KEY <uri>` asks whether *this URI* has a key, and an
    // operator spelled differently at two counts answers with the key its first entry holds
    // (`:op/idx_arr` -> `index_into/2`). `KEY <uri>@<arity>` asks the transform's question about a
    // node of that count, which is what the family is asked for: the count is written after the URI
    // with `@`, the way a family line writes a key's `<head>/<arity>`.
    std::string uri = word;
    std::optional<size_t> operandCount;
    if (const size_t at = word.rfind('@'); at != std::string::npos) {
        const std::string digits = word.substr(at + 1);
        if (!digits.empty() && std::all_of(digits.begin(), digits.end(), [](unsigned char c) {
                return std::isdigit(c) != 0;
            })) {
            uri          = word.substr(0, at);
            operandCount = static_cast<size_t>(std::strtoull(digits.c_str(), nullptr, 10));
        }
    }
    const auto key = camel::core::ruleKeyOf("rulesets.jvp", uri, operandCount);
    os << "KEY " << word << " -> ";
    if (!key.has_value()) {
        os << "none";
    } else {
        os << key->head << '/' << key->arity;
    }
    os << '\n';
}

void answerOne(const std::string &question, std::ostream &os) {
    const size_t bar1 = question.find('|');
    const size_t bar2 = bar1 == std::string::npos ? std::string::npos : question.find('|', bar1 + 1);
    if (bar1 == std::string::npos) {
        answerKey(question, os);
        return;
    }
    if (bar2 == std::string::npos) {
        os << "LOOKUP " << question << " -> malformed" << '\n';
        return;
    }
    const std::string family = question.substr(0, bar1);
    const std::string head   = question.substr(bar1 + 1, bar2 - bar1 - 1);
    const long arity         = std::strtol(question.c_str() + bar2 + 1, nullptr, 10);
    const auto answer =
        camel::core::lookupRule(family, head, static_cast<uint32_t>(arity < 0 ? 0 : arity));
    // A key holds one or more rules and the engine decides which of them answers, so the count of
    // rules the index holds under this key is the number of rules it chooses among. It is a fact
    // about the key, not about the class a transform will extract.
    const auto candidates =
        camel::core::lookupRules(family, head, static_cast<uint32_t>(arity < 0 ? 0 : arity));
    os << "LOOKUP " << family << ' ' << head << '/' << arity << " -> ";
    switch (answer.status) {
    case camel::core::RuleLookup::Found:
        os << answer.rule.name;
        break;
    case camel::core::RuleLookup::NoRuleForPrimitive:
        os << "no rule";
        break;
    case camel::core::RuleLookup::NoSuchFamily:
        os << "no such family";
        break;
    }
    os << " (" << candidates.size() << " candidates)" << '\n';
}

} // namespace

namespace {

// One component of a rule's right-side signature, with whether the type table holds it. `absent`
// says the signature has no such component (no result type decided, a hole the declaration did not
// type); it is not the same answer as `no`, which is a type that exists and is not in the table.
void printComponent(std::ostream &os, const std::string &graph, const std::string &slot,
                    camel::core::type::Type *type) {
    os << "SIG " << graph << ' ' << slot;
    if (type == nullptr) {
        os << " interned=absent\n";
        return;
    }
    os << " interned=" << (type->isInterned() ? "yes" : "no") << " type=" << type->toString();
    // A signature the table does not hold is open (intern.h: an open signature is the builder's
    // working object), and that is the second half of the reading: the type exists, it is named,
    // and it has no id because the table never holds this shape of it.
    if (type->code() == camel::core::type::TypeCode::Function) {
        const auto *signature = static_cast<const camel::core::type::FunctionType *>(type);
        os << " open=" << (signature->isOpen() ? "yes" : "no")
           << " exit=" << (signature->hasExitType() ? "yes" : "no");
    }
    os << '\n';
}

// Every component of one rule's right side: the result and each parameter of the signature the
// program holds for it. The graph is the rule's right side itself (`<rule>__rhs`, under the scope it
// was written in when it was written in a module), so this is the signature a frozen graph records
// -- the one whose components a `TypeId` key compares.
void printSignature(const camel::runtime::GCGraph &graph, std::ostream &os) {
    const camel::core::type::FunctionType *signature = graph.funcType();
    if (signature == nullptr) {
        os << "SIG " << graph.name() << " signature=none\n";
        return;
    }
    const std::string name = graph.name();
    printComponent(os, name, "exit", signature->exitType());
    for (size_t i = 0; i < signature->withTypesCount(); ++i) {
        printComponent(os, name, "with " + std::to_string(i), signature->withTypeAt(i));
    }
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        printComponent(os, name, "norm " + std::to_string(i), signature->normTypeAt(i));
    }
}

// A rule's right side is the graph the front end named `<rule>__rhs` (`builder_generics.cpp`).
bool isRhsGraph(const camel::runtime::GCGraph &graph) {
    const std::string &name = graph.name();
    const size_t side       = name.rfind("__");
    return side != std::string::npos && name.compare(side, std::string::npos, "__rhs") == 0;
}
} // namespace

const camel::runtime::Program *
RulesetsPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // Every right side the program holds, before the index below: a rule's right side is a graph of
    // its own, and the question `sig=true` answers is about the graphs, not about the index entry
    // that names one.
    if (sig_) {
        for (const camel::runtime::GCGraph *graph : program->graphs()) {
            if (isRhsGraph(*graph)) {
                printSignature(*graph, os);
            }
        }
    }
    for (const std::string &family : camel::core::ruleFamilies()) {
        // A row is a key, so the row prints the key: the operator's URI. The written head is not
        // the key -- one spelling can name several operators (`concat` is `std:struct/concat` and
        // `std:struct/concat_arr`), whose rules are filed apart -- so printing the head gives two
        // rows that look alike and a reader who cannot tell which key answered. The URI is what
        // `lookupRule` is asked for and what a transform stands on.
        for (const auto &[uri, entry] : camel::core::keyedRulesOf(family)) {
            os << "RULESET " << family << ' ' << uri << '/' << entry.arity << " -> " << entry.name;
            // The function the rule calls is what a replacement has to call, and it is written in
            // the rule: printing it shows the two halves of a replacement -- which rule, and what
            // to call -- without either half being copied into C++. Both halves are members of the
            // object the compiler filed (`camel/core/rule_index.h`), so printing them asks the index
            // for nothing it was not already handed.
            const std::string &callee = entry.rhsCallee;
            if (!callee.empty()) {
                os << " (rhs " << callee << ')';
            }
            os << '\n';
        }
    }
    // The keys a rule is filed under are read off the operator, so there is no per-operator table to
    // print. What is worth printing is the other half of that: the operators whose key is *not*
    // derivable, and why. With `forward=true` -- the reading of what the three transform families
    // resolve -- those lines come out, because a table a transform reads has to be a table a reading
    // can show, exceptions included.
    if (forward_) {
        for (const camel::core::RuleKeyException &exception : camel::core::ruleKeyExceptions()) {
            os << "RULEKEY-EXCEPTION " << exception.uri << " -> " << exception.head << '/'
               << exception.arity << " because " << exception.why << '\n';
        }
        os << "RULEKEY derivable: an operator's key is its own spelling -- the five tokens of the "
              "arithmetic, and a module operator's own name at the operand count its rule is filed "
              "under\n";
    }
    size_t start = 0;
    while (start <= query_.size() && !query_.empty()) {
        const size_t end      = query_.find(';', start);
        const std::string one = query_.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        start = end == std::string::npos ? query_.size() + 1 : end + 1;
        if (!one.empty()) {
            answerOne(one, os);
        }
    }
    os.flush();
    // A reading of the index, not a rewrite: the graph goes on exactly as it came.
    return program;
}

CAMEL_PASS_KERNEL(
    rulesetsKernel, "std:rulesets",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<RulesetsPass>(
            ctx,
            args.isNull("query") ? std::string() : args.getString("query"),
            args.getBool("forward"),
            args.getBool("sig"));
    });
