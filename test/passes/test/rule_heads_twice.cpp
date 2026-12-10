// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Reading a ruleset module's collected heads twice, in one process, and what the index does with the
 * same batch filed twice. The pass prints one line for the test plan:
 *
 *   RULEHEADS-TWICE first=<n> second=<n> same=<yes|no> indexed=<n> duplicates=<n>
 *                  family=<f> rules=<n>
 *
 * `first` and `second` are the two reads of one head the pass collects itself, `same` whether the
 * two batches name the same rules in the same order, `indexed` how many rules the family holds
 * after both batches were filed (one, because the second filing of the same name is ignored --
 * `indexRule` answers the empty string for it), `duplicates` how many rule names the family holds
 * more than once (none), and `family`/`rules` the real ruleset the program imports: its count is
 * the table's, unchanged by the double filing.
 *
 * The head is collected by this pass rather than read from a real module because a pass runs after
 * the program was built, and building a ruleset module has already read that module's heads: the
 * pool of a module the program imports is empty by the time a pass asks. What is under test is the
 * read itself -- a second read of one pool must answer the same batch as the first, whatever the
 * module was -- so the pass collects its own head and reads it twice.
 */

#include "camel/passes/test/rule_heads_twice.h"

#include "camel/core/rule_index.h"
#include "camel/execute/pass/registration.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr const char *kModule = "test.rule_heads_twice";
constexpr const char *kHead   = "zz_head";
constexpr const char *kRule   = "zz_rule";

std::vector<std::string> namesOf(const std::vector<camel::core::RuleObject> &rules) {
    std::vector<std::string> names;
    names.reserve(rules.size());
    for (const camel::core::RuleObject &rule : rules) {
        names.push_back(rule.name);
    }
    return names;
}

} // namespace

const camel::runtime::Program *
RuleHeadsTwiceTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    camel::core::collectRuleHead(
        kModule, kHead, kRule, std::string(), std::string(), std::string(), std::string(), 1, 0, 0);
    const std::vector<camel::core::RuleObject> first  = camel::core::takeRuleHeads(kModule);
    const std::vector<camel::core::RuleObject> second = camel::core::takeRuleHeads(kModule);
    const bool same                                   = namesOf(first) == namesOf(second);
    // Filing both batches: the second filing of one name is ignored rather than filed again
    // (`indexRule` answers the empty string for it), so the family holds the rule once.
    for (const std::vector<camel::core::RuleObject> *batch : {&first, &second}) {
        for (const camel::core::RuleObject &rule : *batch) {
            camel::core::indexRule(kModule, rule);
        }
    }
    const std::vector<camel::core::RuleObject> filed = camel::core::rulesOf(kModule);
    std::map<std::string, size_t> seen;
    size_t duplicates = 0;
    for (const camel::core::RuleObject &rule : filed) {
        if (++seen[rule.name] > 1) {
            ++duplicates;
        }
    }
    // The real module the program imports, if it did: its count is what the double filing must not
    // move.
    const std::vector<camel::core::RuleObject> real = camel::core::rulesOf("rulesets.jvp");
    os << "RULEHEADS-TWICE first=" << first.size() << " second=" << second.size()
       << " same=" << (same ? "yes" : "no") << " indexed=" << filed.size()
       << " duplicates=" << duplicates << " family=rulesets.jvp rules=" << real.size() << "\n";
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    ruleHeadsTwiceKernel, kRuleHeadsTwiceTestPass, camel::execute::makePass<RuleHeadsTwiceTestPass>());