// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Where the overload resolver gets the candidates a name's row does not spell as source
 * declarations: the native declarations of the module, the entities an import brings, and the
 * built-in layer's rules and functions.
 *
 * The source hands back declaration-level candidates only -- a declaration, a signature, a `when`
 * condition, an operator group or one of its rules. It never hands back a graph, and the checker
 * never asks it to build one. The graph builder's adapter is the one place that reads graphs, and
 * only to name the declaration a graph was made from.
 */

#pragma once

#include "overload.h"

#include <functional>

namespace camel::core::module {
class Entity;
}

namespace camel::compile::typecheck {

class OverloadCandidateSource {
  public:
    virtual ~OverloadCandidateSource() = default;

    /// A source that gathers a generic entity's templates from the graph builder can take them
    /// from a declaration-side provider instead: the provider is called in the entity's candidate
    /// position, so the candidate order (and what counts as a callable of the name) does not
    /// change. It receives the entity, its layer, and the candidates gathered so far.
    using TemplateCandidateProvider = std::function<void(
        const camel::core::module::Entity &entity, int layer, std::vector<Candidate> &out)>;

    /// Installs the template provider (a source that does not read generic entities ignores it).
    virtual void setTemplateProvider(TemplateCandidateProvider provider) { (void)provider; }

    /// Whether generic entities are read through the provider (the declaration side) rather than
    /// through the graph builder's templates.
    virtual void setTemplatesFromDeclarations(bool fromDeclarations) { (void)fromDeclarations; }

    /// The native implementation URI a declaration's function node names (`from
    /// 'module:function'`): what a selected native declaration records so the graph builder can
    /// find the rule of its operator group. Empty when the node names no native implementation.
    virtual std::string nativeUriOf(const gct::Node *node) const {
        (void)node;
        return {};
    }

    /// The candidates an ordinary name has beyond what the name table's row spells:
    ///  - `imported`: the entity the module's imports bring under `name`;
    ///  - `builtin`: the built-in / prelude layer's functions and rules under `name`.
    /// The caller passes each flag only when the first row holding the name is that layer; with
    /// both false it asks for the current module's own native entity, which the row's ordinary
    /// declarations do not spell.
    virtual std::vector<Candidate> nameCandidates(
        const camel::core::module::Module &user, const std::string &name, bool imported,
        bool builtin) = 0;

    /// Whether the program declares its own overload of the operator `group` visible here, the
    /// same question the graph builder's literal folder asks (`Builder::literalValueOfExpr`): an
    /// operator expression the program overloads is not a literal the position may type.
    virtual bool hasProgramOperatorOverloads(const std::string &group) {
        (void)group;
        return false;
    }

    /// Whether the name itself stands for an operator group at this call: a native group whose
    /// body-less declarations the builder reaches as rules, or the prelude's own body-less
    /// functions. A plain function, a generic or a value answers false.
    virtual bool
    isOperatorGroupName(const camel::core::module::Module &user, const std::string &name) {
        (void)user;
        (void)name;
        return false;
    }

    /// The candidates of one operator group: the current module's own declarations and native
    /// rules, the imported operator overloads, and the built-in / prelude layer, in that layer
    /// order. The source returns declarations, entities and rules only; the ordinary call, value
    /// and predicate paths do not ask it.
    ///
    /// `withTypes` and `normTypes` are the arguments the use site was written with. When
    /// `declaringModules` is true (a use inside a generic instance's body), the operator
    /// overloads of the modules that declare the argument types are added after the ordinary
    /// layers, as the graph builder's own operator lookup does for those bodies.
    virtual std::vector<Candidate> operatorCandidates(
        const camel::core::module::Module &user, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, bool declaringModules,
        std::optional<camel::core::OperId> operatorRef = std::nullopt) = 0;

    /// The candidates a use site ends with, once its name row and every source have answered.
    /// A body-less native declaration and the operator group rule that implements it are one
    /// candidate -- the rule, which carries the declaration's written signature, takes the omitted
    /// `with` defaults the declaration states, and carries the declaration's module with the `when`
    /// condition. A written declaration and its native function reached by two paths are one
    /// candidate with both facts, and a declaration a rule answers for is not a second candidate
    /// beside it. A source that reads no rules gets the gathered set back as it was.
    virtual std::vector<Candidate> mergeRuleDeclarations(std::vector<Candidate> candidates) const {
        return candidates;
    }

    /// The value type of a range and the array type it converts to, read from the prelude's own
    /// declarations; null when that layer has not stated them. The operator path asks for these
    /// to try the range entrance after a written-type no-match.
    virtual camel::core::type::Type *rangeValueType() const { return nullptr; }
    virtual camel::core::type::Type *rangeArrayType() const { return nullptr; }
};

} // namespace camel::compile::typecheck