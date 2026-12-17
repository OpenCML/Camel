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

std::unordered_map<std::string, RuleMatchShape> &shapes() {
    static std::unordered_map<std::string, RuleMatchShape> table;
    return table;
}
} // namespace

void registerRuleMatchShape(
    const std::string &name, const std::string &qualified, RuleMatchShape shape) {
    std::lock_guard<std::mutex> lock(shapeMutex());
    shapes()[name] = shape;
    if (!qualified.empty() && qualified != name) {
        shapes()[qualified] = shape;
    }
}

const RuleMatchShape *findRuleMatchShape(const std::string &name) {
    std::lock_guard<std::mutex> lock(shapeMutex());
    const auto found = shapes().find(name);
    if (found == shapes().end()) {
        return nullptr;
    }
    // The table is process-wide and a shape lives for the rest of the process; callers read it
    // during the same compilation, so the reference stays valid after the lock is released.
    return &found->second;
}

} // namespace camel::parse::ast