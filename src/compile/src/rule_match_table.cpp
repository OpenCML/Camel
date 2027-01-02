// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/rule_match_table.h"

#include <utility>

namespace camel::compile {

RuleMatchShape *
RuleMatchTable::file(const std::string &name, const std::string &qualified, RuleMatchShape shape) {
    std::unique_ptr<RuleMatchShape> owned = std::make_unique<RuleMatchShape>(std::move(shape));
    RuleMatchShape *filed                 = owned.get();
    auto &shapes                          = moduleShapes_[filed->module];
    shapes.push_back(std::move(owned));
    auto &names = names_[filed->module];
    names[name] = filed;
    if (!qualified.empty()) {
        names[qualified] = filed;
    }
    return filed;
}

void RuleMatchTable::addRuleMatchShape(
    const std::string &name, const std::string &qualified,
    camel::parse::ast::RuleMatchShape shape) {
    RuleMatchShape filed;
    filed.name      = shape.name;
    filed.qualified = shape.qualified;
    filed.module    = shape.module;
    filed.generic   = shape.generic;
    filed.fields.reserve(shape.fields.size());
    for (const camel::parse::ast::RuleMatchField &field : shape.fields) {
        RuleMatchFieldShape out;
        out.name = field.name;
        out.kind = field.kind;
        out.type = field.type;
        filed.fields.push_back(std::move(out));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // A later declaration of a rule of the same name in the same module replaces the shape the
    // earlier text read: the module's declaration is the one its build stands on.
    if (names_[filed.module].contains(name)) {
        RuleMatchShape *existing = names_[filed.module][name];
        // The shape keeps its address: readers of the table hold it.
        existing->qualified = filed.qualified;
        existing->generic   = filed.generic;
        existing->fields    = std::move(filed.fields);
        if (!qualified.empty()) {
            names_[filed.module][qualified] = existing;
        }
        return;
    }
    file(name, qualified, std::move(filed));
}

const RuleMatchShape *
RuleMatchTable::find(const std::string &module, const std::string &name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto byName = names_.find(module);
    if (byName == names_.end()) {
        return nullptr;
    }
    const auto found = byName->second.find(name);
    return found == byName->second.end() ? nullptr : found->second;
}

RuleMatchShape *RuleMatchTable::findMutable(const std::string &module, const std::string &name) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto byName = names_.find(module);
    if (byName == names_.end()) {
        return nullptr;
    }
    const auto found = byName->second.find(name);
    return found == byName->second.end() ? nullptr : found->second;
}

std::vector<const RuleMatchShape *> RuleMatchTable::ofModule(const std::string &module) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<const RuleMatchShape *> answer;
    const auto shapes = moduleShapes_.find(module);
    if (shapes == moduleShapes_.end()) {
        return answer;
    }
    answer.reserve(shapes->second.size());
    for (const std::unique_ptr<RuleMatchShape> &shape : shapes->second) {
        answer.push_back(shape.get());
    }
    return answer;
}

void RuleMatchTable::addRecordShape(RuleMatchShape shape) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (names_[shape.module].contains(shape.name)) {
        // The module read the rule itself: its text is what the record describes.
        return;
    }
    const std::string name      = shape.name;
    const std::string qualified = shape.qualified;
    file(name, qualified, std::move(shape));
}

} // namespace camel::compile
