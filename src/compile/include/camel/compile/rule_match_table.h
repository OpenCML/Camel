// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The shapes of the rules a context parsed: what `Match<rule>` is built from.
 *
 * A rule declaration's shape is read while it is still AST (`parse/ast/rule_match.h`) and filed
 * with the sink the parse was given -- the table of the context the module belongs to. The table
 * belongs to the context: two contexts never read one another's shapes, and a context's shapes
 * end with it. A unit's record carries the shapes of its rules (`UnitRecord::shapes`), so a
 * module declared from its record answers `Match<rule>` for its rules before any of its rule text
 * is read.
 */

#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "camel/core/context/context.h"
#include "camel/core/type/base.h"
#include "camel/parse/ast/rule_match.h"

namespace camel::compile {

/// One parameter of a rule as a `Match<rule>` field: the kind the parse read, the type the
/// declaration wrote (`type`, for a shape read from the module's text) and the type the field was
/// read as (`resolved`, once a `Match` record was built from the shape or the shape was read from
/// a unit's record). A field that carries no declared type (a value, a pack, a body formal, or a
/// generic rule's field) has neither.
struct RuleMatchFieldShape {
    std::string name;
    camel::parse::ast::RuleFieldKind kind = camel::parse::ast::RuleFieldKind::Value;
    camel::parse::ast::node_ptr_t type;
    camel::core::type::Type *resolved = nullptr;
};

struct RuleMatchShape {
    std::string name;
    std::string qualified;
    std::string module;
    bool generic = false;
    std::vector<RuleMatchFieldShape> fields;
};

/// The shapes a context parsed, by module identity (`Context::moduleIdentity`) and rule name.
/// A shape is also filed under the qualified name its declaration wrote, as `find` names it.
class RuleMatchTable : public camel::parse::ast::RuleMatchSink {
  public:
    void addRuleMatchShape(
        const std::string &name, const std::string &qualified,
        camel::parse::ast::RuleMatchShape shape) override;

    /// The shape `module` filed under `name`, or nullptr when that module read no rule of that
    /// name in this context.
    const RuleMatchShape *find(const std::string &module, const std::string &name) const;

    /// The shape `module` filed under `name` as the table owns it, so a reader that resolved a
    /// field's type (`Match` record build) can keep the resolved type with the shape.
    RuleMatchShape *findMutable(const std::string &module, const std::string &name);

    /// The shapes `module` declared, one per rule: the same shape filed under its name and its
    /// qualified name answers once.
    std::vector<const RuleMatchShape *> ofModule(const std::string &module) const;

    /// Adds a shape a unit's record carries. A rule the table already holds from the module's own
    /// text keeps that shape: the text is the declaration the record describes.
    void addRecordShape(RuleMatchShape shape);

  private:
    RuleMatchShape *
    file(const std::string &name, const std::string &qualified, RuleMatchShape shape);

    mutable std::mutex mutex_;
    /// The shapes of each module, one per rule the module declares, in the order they were read.
    std::unordered_map<std::string, std::vector<std::unique_ptr<RuleMatchShape>>> moduleShapes_;
    /// The names each module's shapes answer to: the rule's name and its qualified name.
    std::unordered_map<std::string, std::unordered_map<std::string, RuleMatchShape *>> names_;
};

/// The slot the context keeps its rule shape table in (`Context::libraryTable`).
inline constexpr const char *kRuleMatchTableSlot = "compile.rule_match_shapes";

inline RuleMatchTable &ruleMatchTableOf(camel::core::context::Context &context) {
    return context.libraryTable<RuleMatchTable>(kRuleMatchTableSlot);
}

} // namespace camel::compile
