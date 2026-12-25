// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A generic declaration, as the name phase read it from the module's construction tree: the
 * function that still holds type variables, its written signature, its head parameters and its
 * `when` condition, plus the identity an instance is keyed by (module, qualified name, declared
 * signature and overload ordinal).
 *
 * The template is the declaration side's own fact. A module entity exported under a generic name
 * carries its templates as an opaque payload (`makeTemplatePayload`); a reader that needs the
 * tokens of the declaration reads them with `templatesOfEntity`, and the graph builder's
 * templates are paired with these by the function node they were declared as.
 */

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/core/type/typevar.h"

namespace camel::core::module {
class Module;
class Entity;
} // namespace camel::core::module

namespace camel::core::type {
class FunctionType;
}

namespace camel::compile {

struct Template {
    const camel::core::module::Module *module = nullptr;
    /// The name the program writes: the written name of a generic function, the displayed name
    /// (`operator +`) of a generic operator.
    std::string name;
    /// The base name inside its module: the namespace path and the base name, without the module.
    std::string qualifiedName;
    /// The template's ordinal among the templates of the same name and declared signature of its
    /// module, in declaration order. It is the overload identity the instance key carries.
    std::string overload                      = "0";
    const gct::Node *func                     = nullptr;
    camel::core::type::FunctionType *funcType = nullptr;
    std::vector<std::string> headParams;
    const gct::Tree::WhenClause *when            = nullptr;
    const gct::Tree::ParameterDefaults *defaults = nullptr;
    /// The bindings in force where the template was declared (a generic function declared inside
    /// an instance of another one); empty at the module's top level.
    camel::core::type::type_bindings_t outerBindings;
};

using TemplatePtr = std::shared_ptr<const Template>;

/// The payload a module entity exports for a name with generic functions: every template of the
/// name, in declaration order. The list is opaque to the core; only compile-side readers cast it
/// back to `Template`.
std::vector<std::shared_ptr<void>> makeTemplatePayload(const std::vector<TemplatePtr> &templates);

/// The templates the generic payload of `entity` carries, in declaration order; empty for an
/// entity that is not a generic template.
std::vector<TemplatePtr> templatesOfEntity(const camel::core::module::Entity &entity);

/// Whether a template is a resource-generic function: a named, non-native, non-rule function
/// with no type parameters or type variables, no rest, `constas` or `with`-pack parameter, and
/// a parameter whose type reaches an open resource at any member position (`forEachTypeMember`).
/// Its instances differ by the resources of the values they are given, not by types. A rule's
/// generated side functions are not such a declaration: the rule machinery holds and applies
/// them as function values.
bool isResourceGenericTemplate(const Template &tmpl);

/// The same reading for a declaration node and its signature. `headHasTypeParameters` is the
/// declaration's own head (`::<...>`), the one fact a template already carries. This is the one
/// place that decides the resource-generic question; the name table, the checker, overload
/// selection and the graph builder all call it rather than writing the conditions again.
bool isResourceGenericTemplate(
    const gct::Node *func, camel::core::type::FunctionType *signature, bool headHasTypeParameters);

/// The declaration templates one program has made, by the function node they were declared as.
/// The store keeps them alive for the name tables and the program's graph builder.
class TemplateStore {
  public:
    void add(TemplatePtr tmpl);
    const Template *find(const gct::Node *func) const;
    TemplatePtr findShared(const gct::Node *func) const;
    std::size_t size() const { return byFunc_.size(); }

  private:
    std::unordered_map<const gct::Node *, TemplatePtr> byFunc_;
};

} // namespace camel::compile