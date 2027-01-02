// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/parse/ast/base.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace camel::parse::ast {

/// The type a rule parameter gives a `Match<rule>` field: a value parameter is a handle of the
/// node it matched, a body parameter a handle of the region its code is (`Region`, graph.cn.md
/// 3.6, graph-editing design 2.2), a `const` parameter its value, a function parameter the
/// function value it matched, and a pack parameter the array of the handles one run of arguments
/// was matched to (`Node[]`). The fields are read from the declaration while it is still AST,
/// before the compiler builds the rule's graphs.
enum class RuleFieldKind : uint8_t { Value, Const, Function, Pack, Body };

/// One parameter of a rule, as a `Match<rule>` field. `type` is the declared type when its
/// field carries a value (a `const` parameter or a function parameter of a non-generic rule);
/// it is detached from the tree so that each use can visit it again. A body parameter's field
/// is a `Region` handle whatever its entries and value are, so its type is kept only as written
/// (the function type the formal denotes), not read for the field.
struct RuleMatchField {
    std::string name;
    RuleFieldKind kind = RuleFieldKind::Value;
    node_ptr_t type;
};

/// What a rule declaration contributes to `Match<rule>`: its fields in parameter order and
/// whether it is generic. For a generic rule the fields that depend on a type parameter are
/// handles, so no declared type is kept.
struct RuleMatchShape {
    std::string name;
    /// The rule's name as the declaration qualified it, and the identity of the module the
    /// declaration is in (`Context::moduleIdentity`): a rule name means a rule of one module, so
    /// two modules of one name keep two tables.
    std::string qualified;
    std::string module;
    bool generic = false;
    std::vector<RuleMatchField> fields;
};

/// Where a parse files the shape of each rule its module declares: one call per `rule`
/// declaration, with the rule's name, the name its declaration wrote and its shape. The AST
/// builder is given the sink of the context it parses for; a parse given none files nothing, and
/// no shape is kept anywhere outside a context.
class RuleMatchSink {
  public:
    virtual ~RuleMatchSink() = default;
    virtual void addRuleMatchShape(
        const std::string &name, const std::string &qualified, RuleMatchShape shape) = 0;
};

} // namespace camel::parse::ast