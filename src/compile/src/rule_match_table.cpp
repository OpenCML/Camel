// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/rule_match_table.h"

#include <algorithm>
#include <utility>

namespace camel::compile {

void RuleMatchTable::index(RuleMatchShape *shape) {
    // A rule answers to its own name and to the qualified name its declaration wrote. A rule at
    // the module's top level writes one and the same name for both and is filed once, and two
    // rules of one name each file under that name: the name then answers several rules.
    auto &names = names_[shape->module];
    names[shape->name].push_back(shape);
    if (!shape->qualified.empty() && shape->qualified != shape->name) {
        names[shape->qualified].push_back(shape);
    }
}

void RuleMatchTable::unindex(RuleMatchShape *shape) {
    const auto byModule = names_.find(shape->module);
    if (byModule == names_.end()) {
        return;
    }
    for (const std::string &name : {shape->name, shape->qualified}) {
        const auto found = byModule->second.find(name);
        if (found == byModule->second.end()) {
            continue;
        }
        std::vector<RuleMatchShape *> &shapes = found->second;
        shapes.erase(std::remove(shapes.begin(), shapes.end(), shape), shapes.end());
        if (shapes.empty()) {
            byModule->second.erase(found);
        }
    }
}

RuleMatchShape *
RuleMatchTable::file(const std::string &name, const std::string &qualified, RuleMatchShape shape) {
    shape.name      = name;
    shape.qualified = qualified;
    auto &shapes    = moduleShapes_[shape.module];
    // A later declaration of one and the same rule (the same qualified name) replaces the shape
    // the earlier one read: the module's declaration is the one its build stands on. The shape
    // keeps its address: readers of the table hold it.
    for (const std::unique_ptr<RuleMatchShape> &owned : shapes) {
        if (ruleMatchKey(*owned) != ruleMatchKey(shape)) {
            continue;
        }
        unindex(owned.get());
        owned->generic = shape.generic;
        owned->fields  = std::move(shape.fields);
        index(owned.get());
        return owned.get();
    }
    std::unique_ptr<RuleMatchShape> owned = std::make_unique<RuleMatchShape>(std::move(shape));
    RuleMatchShape *filed                 = owned.get();
    shapes.push_back(std::move(owned));
    index(filed);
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
    if (found == byName->second.end() || found->second.size() != 1) {
        return nullptr;
    }
    return found->second.front();
}

RuleMatchLookup RuleMatchTable::lookup(const std::string &module, const std::string &name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    RuleMatchLookup answer;
    const auto byName = names_.find(module);
    if (byName == names_.end()) {
        return answer;
    }
    const auto found = byName->second.find(name);
    if (found == byName->second.end()) {
        return answer;
    }
    answer.rules.reserve(found->second.size());
    for (const RuleMatchShape *shape : found->second) {
        answer.rules.push_back(ruleMatchKey(*shape));
    }
    if (found->second.size() == 1) {
        answer.shape = found->second.front();
    }
    return answer;
}

RuleMatchShape *RuleMatchTable::findMutable(const std::string &module, const std::string &name) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto byName = names_.find(module);
    if (byName == names_.end()) {
        return nullptr;
    }
    const auto found = byName->second.find(name);
    if (found == byName->second.end() || found->second.size() != 1) {
        return nullptr;
    }
    return found->second.front();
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
    // The rule the record describes is one rule: a shape the table already holds for it came from
    // the module's own text, which is the declaration the record describes.
    const auto shapes = moduleShapes_.find(shape.module);
    if (shapes != moduleShapes_.end()) {
        for (const std::unique_ptr<RuleMatchShape> &owned : shapes->second) {
            if (ruleMatchKey(*owned) == ruleMatchKey(shape)) {
                return;
            }
        }
    }
    const std::string name      = shape.name;
    const std::string qualified = shape.qualified;
    file(name, qualified, std::move(shape));
}

} // namespace camel::compile
