// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/ast/rule_match.h"

#include <mutex>
#include <unordered_map>

namespace camel::parse::ast {

namespace {
std::mutex &shapeMutex() {
    static std::mutex mutex;
    return mutex;
}

/// The rules each module declares: the module's identity, then the name a shape is filed under.
/// A rule name is a name within its module only, so two modules called `lib` each keep their own
/// rows even when both declare a rule of one name.
using ModuleShapes = std::unordered_map<std::string, RuleMatchShape>;
std::unordered_map<std::string, ModuleShapes> &shapes() {
    static std::unordered_map<std::string, ModuleShapes> table;
    return table;
}
} // namespace

void registerRuleMatchShape(
    const std::string &name, const std::string &qualified, RuleMatchShape shape) {
    std::lock_guard<std::mutex> lock(shapeMutex());
    ModuleShapes &table = shapes()[shape.module];
    table[name]         = shape;
    if (!qualified.empty() && qualified != name) {
        table[qualified] = shape;
    }
}

const RuleMatchShape *findRuleMatchShape(const std::string &module, const std::string &name) {
    std::lock_guard<std::mutex> lock(shapeMutex());
    const auto table = shapes().find(module);
    if (table == shapes().end()) {
        return nullptr;
    }
    const auto found = table->second.find(name);
    if (found == table->second.end()) {
        return nullptr;
    }
    // The table is process-wide and a shape lives for the rest of the process; callers read it
    // during the same compilation, so the reference stays valid after the lock is released.
    return &found->second;
}

std::vector<const RuleMatchShape *> ruleMatchShapesOfModule(const std::string &module) {
    std::lock_guard<std::mutex> lock(shapeMutex());
    std::vector<const RuleMatchShape *> answer;
    const auto table = shapes().find(module);
    if (table == shapes().end()) {
        return answer;
    }
    for (const auto &entry : table->second) {
        const RuleMatchShape &shape = entry.second;
        // A shape is filed under its name and its qualified name; the declaration wrote one, and
        // that is the one the answer keeps each rule by.
        if (!shape.qualified.empty() && entry.first != shape.qualified) {
            continue;
        }
        answer.push_back(&shape);
    }
    return answer;
}

} // namespace camel::parse::ast
