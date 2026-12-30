// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which operator a written call means: the overloads the program declares and the ones the
 * modules it imports declare (operatorOverloadsOf, addDeclaringModuleOverloads,
 * hasDeclaringModuleOperator), the group a call is resolved in and the graph the chosen answer
 * gives an operand or the result (overloadValueFor, answerValueGraphOf, settledAnswerOf). The
 * selection itself is the overload resolver's and is read from the typed record.
 *
 * A write is in builder_operator_writes.cpp, the interval `a..b` and the composition `f <> g` in
 * builder_composition.cpp, and the graph a LINK node becomes in builder_call.cpp.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gct/argument_entering.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/other.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

// ---- Operator overloads of the program (design principles 14.2) --------------------------
//
// Where this meets the resolution of names: an operator is the one kind of name that does not
// take the first row having it (`name_layers.h` is the one list of those rows, and
// `visitDRefNode` walks it); operatorOverloadsOf gathers every row instead. The rows it reads are
// the graph scopes of this module (local functions and the module's own), the module's generic
// operator templates, ProgramExports::importedOperatorOverloads (every import of a module brings
// its operator overloads, as for a C++ module's operators), and the prelude's own declarations of
// the name (`preludeOperatorOverloadsOf`: the ambient layer, which no import names and which is
// not a module of this program). Nothing else of the name lookup is involved, so the lookup can
// change around it as long as those four rows stay reachable.

Builder::OperatorOverloads Builder::operatorOverloadsOf(const std::string &group) {
    OperatorOverloads set;
    set.name            = group;
    const auto addGraph = [&](const compile_graph_ptr_t &graph, const std::string &module) {
        if (graph && std::ranges::find(set.graphs, graph) == set.graphs.end()) {
            set.graphs.push_back(graph);
            if (!module.empty()) {
                set.moduleOf[graph.get()] = module;
            }
        }
    };
    // The program's own, from the innermost scope out: every layer, not the first one that has
    // the name.
    for (graph_scope_ptr_t scope = graphScope_; scope; scope = scope->outer()) {
        if (auto graphs = scope->get(group, false); graphs.has_value() && graphs.value()) {
            for (const auto &graph : *graphs.value()) {
                addGraph(graph, {});
            }
        }
    }
    if (auto it = operatorTemplates_.find(group); it != operatorTemplates_.end()) {
        for (const auto &[declaredIn, tmpl] : it->second) {
            for (template_scope_ptr_t scope = templateScope_; scope; scope = scope->outer()) {
                if (scope == declaredIn) {
                    set.templates.push_back(tmpl);
                    break;
                }
            }
        }
    }
    // Imported (the same at every use: the imports of a module are complete before its graphs
    // are built).
    const OperatorOverloads &imported = importedOperatorOverloadsOf(group);
    for (const auto &graph : imported.graphs) {
        addGraph(graph, imported.moduleOf.at(graph.get()));
    }
    for (const auto &tmpl : imported.templates) {
        if (std::ranges::find(set.templates, tmpl) == set.templates.end()) {
            set.templates.push_back(tmpl);
            set.moduleOf[tmpl.get()] = imported.moduleOf.at(tmpl.get());
        }
    }
    // The prelude's own bodies of the name are overloads of the same set: the ambient layer is
    // the one a name needs no import for (design principles 14.2, layer 5), so a body it declares
    // under the name is a candidate of the call like one this module declares or an import
    // brings. Without this the set is the group's rules and this program's functions, and a call
    // only the prelude's body takes -- `(0 .. n)->map<f>`, the prelude's `map` over a range --
    // is an ordinary no-match even though the body is in the program.
    const OperatorOverloads &prelude = preludeOperatorOverloadsOf(group);
    for (const auto &graph : prelude.graphs) {
        addGraph(graph, prelude.moduleOf.at(graph.get()));
    }
    for (const auto &tmpl : prelude.templates) {
        if (std::ranges::find(set.templates, tmpl) == set.templates.end()) {
            set.templates.push_back(tmpl);
            set.moduleOf[tmpl.get()] = prelude.moduleOf.at(tmpl.get());
        }
    }
    set.ops = imported.ops;
    // The rules of this module's own body-less declarations are its operator overloads too
    // (design principles 14.2): a call written here reaches them, and
    // the comparison of the candidates counts them. They come before what an import brings, and
    // a fixed rule before a generic one (a call both accept is the more specific rule's).
    if (module_ != nullptr) {
        if (const auto own = ownNativeEntity(Reference(group));
            own.has_value() && own->isOperGroup() && own->operGroup() != nullptr) {
            std::vector<std::pair<std::string, resolver_ptr_t>> resolvers;
            for (const auto &overload : own->operGroup()->resolvers()) {
                resolvers.push_back(overload);
            }
            for (const auto &overload : imported.ops->resolvers()) {
                const bool known = std::ranges::any_of(resolvers, [&](const auto &have) {
                    return have.first == overload.first && have.second == overload.second;
                });
                if (!known) {
                    resolvers.push_back(overload);
                }
            }
            std::stable_sort(resolvers.begin(), resolvers.end(), [](const auto &a, const auto &b) {
                return a.second->fixedSignature() != nullptr &&
                       b.second->fixedSignature() == nullptr;
            });
            set.ops = OperatorGroup::merged(group, std::move(resolvers));
        }
    }
    // A numeric array's operators are those of the module that declares them (design principles
    // 7.7): a unit that reads that module's interface gets its rule group here, after its own
    // rules and its imports' and beside nothing else of the module. `!` over a mask is read so too.
    if (module_ != nullptr &&
        (camel::core::isNumericArrayOperatorGroup(group) || group == "__not__")) {
        std::vector<std::pair<std::string, resolver_ptr_t>> resolvers(
            set.ops->resolvers().begin(),
            set.ops->resolvers().end());
        for (const auto &readGroup : module_->readOperatorGroups(group)) {
            for (const auto &overload : readGroup->resolvers()) {
                if (std::ranges::none_of(resolvers, [&](const auto &have) {
                        return have.first == overload.first && have.second == overload.second;
                    })) {
                    resolvers.push_back(overload);
                }
            }
        }
        set.ops = OperatorGroup::merged(group, std::move(resolvers));
    }
    return set;
}

std::optional<Builder::OperatorOverloads> Builder::mergedOverloadsNamed(const std::string &name) {
    // A name a body-less declaration and a declaration with a body both write is one overload
    // set -- at the one layer both are reachable from. Design principles 14.2: a name takes the
    // first layer that has it, and every layer but an operator's is one layer's name only.
    //
    // So this gathers THIS module's layer and nothing else: the functions of the name with a
    // body (or a generic body) this module declares, and the rules of a body-less declaration of
    // the name this module makes. A name a body-less `from` declaration and a body both write is
    // one set (6.4), and it stays one set when the same spelling also exists in a layer below --
    // the prelude's `filter` and `map` among them, which a module's own `filter` and `map`
    // shadow rather than join. Merging those in made a name that has a body here and a group
    // below two candidates for one call, which is the cross-layer merge 10.2 forbids: it was
    // how a comprehension over a program's own `filter` reported "fits more than one overload".
    //
    // A name this module does NOT declare is left to the ordinary lookup (resolveDRefNode,
    // layers 3 to 5): the layer that has it answers with its own name, which is one entity
    // already -- ProgramExports::exportedEntity gives the rules of a module's body-less
    // declaration and the functions of the same name it declares as one set. What it does not
    // ask is whether the name has a body at all, and a name with no body keeps the resolution it
    // had: this answers nullopt for it, and the lookup goes on as before.
    const ModuleUnit *unit = currentModuleUnit();
    // A name has a body at the module's top level when one of its declaration tables holds it
    // (`graphScope` for a function with a body, `templateScope` for a generic one).
    const bool declaredHere = unit != nullptr && declaredAtTopLevel(*unit, name);
    if (!declaredHere) {
        return std::nullopt;
    }
    OperatorOverloads set;
    set.name = name;
    // The functions of the name, from the innermost scope out -- layers 1 and 2, both this
    // module's. Not `operatorOverloadsOf`: that one gathers every layer, which is the rule for
    // an operator (`operatorDrefOf`) and not for an ordinary name.
    const auto addGraph = [&](const compile_graph_ptr_t &graph) {
        if (graph && std::ranges::find(set.graphs, graph) == set.graphs.end()) {
            set.graphs.push_back(graph);
        }
    };
    for (graph_scope_ptr_t scope = graphScope_; scope; scope = scope->outer()) {
        if (auto graphs = scope->get(name, false); graphs.has_value() && graphs.value()) {
            for (const auto &graph : *graphs.value()) {
                addGraph(graph);
            }
        }
    }
    // The rules of a body-less declaration of the name this module makes (`from`): the same
    // layer's, so they join the functions above and nothing else.
    //
    // The prelude is the exception that proves the rule: it IS the built-in layer -- the names
    // it declares are the built-in ones -- and the rules of its own `from` declarations are
    // installed into the built-in module's group of that name rather than kept here
    // (builder_modules.cpp, the `preludeModule` branch: "the name is the built-in group's own").
    // Inside the prelude, then, the built-in group of a name is not a layer below it; it is the
    // same layer, and the functions the prelude declares under the name are one set with those
    // rules. Reading only this module's own group there left `len(to_array(r))` -- written in
    // the prelude, over an `int[]` -- with the prelude's `len(Range)` alone, and no overload fit.
    bool ownRules = false;
    if (module_ != nullptr) {
        if (const auto own = ownNativeEntity(Reference(name));
            own.has_value() && own->isOperGroup() && own->operGroup() != nullptr &&
            !own->operGroup()->resolvers().empty()) {
            set.ops  = own->operGroup();
            ownRules = true;
        }
    }
    if (!ownRules && module_ != nullptr && context_ != nullptr &&
        module_ == context_->preludeModule()) {
        const auto builtins = context_->importModule("");
        const auto entity   = builtins ? builtins->getNativeEntity(Reference(name)) : std::nullopt;
        if (entity.has_value() && entity->isOperGroup() && entity->operGroup() != nullptr) {
            set.ops = entity->operGroup();
        }
    }
    // A generic declaration with a body is a template, not a graph, and the walk above reads the
    // graph scopes only. A name whose body is generic is one of these: the templates visible
    // here are the functions of the name too, and a call chooses among them and the rules alike.
    std::vector<generic_template_ptr_t> templates;
    for (template_scope_ptr_t scope = templateScope_; scope; scope = scope->outer()) {
        const auto found = scope->get(name, false);
        if (!found.has_value()) {
            continue;
        }
        if (GenericGroup *group = genericGroupOf(found.value()); group != nullptr) {
            for (const auto &tmpl : *group) {
                if (std::ranges::find(templates, tmpl) == templates.end()) {
                    templates.push_back(tmpl);
                }
            }
        }
    }
    for (const auto &tmpl : templates) {
        if (std::ranges::find(set.templates, tmpl) == set.templates.end()) {
            set.templates.push_back(tmpl);
        }
    }
    const bool hasRules = set.ops != nullptr && !set.ops->resolvers().empty();
    if (set.graphs.empty() && set.templates.empty()) {
        // No body of the name to merge: the name keeps the resolution it had.
        return std::nullopt;
    }
    if (!hasRules && (set.graphs.empty() || set.templates.empty())) {
        // One form alone needs no set; the plain branches resolve it. A resource-only template
        // is an ordinary function in its overload set, so a name carrying both forms is one set
        // even when no rule group gives it a second layer to join.
        return std::nullopt;
    }
    return set;
}

std::optional<Builder::OperatorOverloads>
Builder::overloadsOfLayer(const camel::core::module::entity &e) {
    // One layer's name as one call's overload set: a module exports a body-less `from`
    // declaration of a name and a declaration of the same name with a body as ONE entity
    // (design principles 9.4; ProgramExports::exportedEntity), so a name that reaches this
    // module from that layer carries both forms here.
    using camel::core::module::detail::EntityAccess;
    const auto *set = EntityAccess::overloadSetOf(e);
    if (set == nullptr || set->ops == nullptr || set->ops->resolvers().empty() ||
        (set->graphs == nullptr && set->tmpls == nullptr)) {
        // One form only, or no rules at all: the plain branches of resolveDRefNode resolve it,
        // and a name whose layer has no rules is a name of functions, not of a group.
        return std::nullopt;
    }
    OperatorOverloads out;
    out.ops = set->ops;
    if (set->graphs != nullptr) {
        for (const auto &graph : *asCompileGraphSet(set->graphs)) {
            if (graph && std::ranges::find(out.graphs, graph) == out.graphs.end()) {
                out.graphs.push_back(graph);
            }
        }
    }
    for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(e)) {
        if (std::ranges::find(out.templates, tmpl) == out.templates.end()) {
            out.templates.push_back(tmpl);
        }
    }
    return out;
}

void Builder::gatherOverloads(
    const camel::core::module::entity &e, OperatorOverloads &out, bool includeTemplates) {
    // What one entity carries of a name, into a set being assembled: the rules of a body-less
    // `from` declaration of it (`ops`), the functions of it with a body (`graphs`), the generic
    // ones (`templates`). No completeness check -- a caller that joins two halves of one layer
    // needs each half as it is, and one half alone is what an entity of one form holds.
    using camel::core::module::detail::EntityAccess;
    if (const auto *payload = EntityAccess::overloadSetOf(e); payload != nullptr) {
        if (payload->ops != nullptr && payload->ops->resolvers().size() != 0) {
            out.ops = payload->ops;
        }
        if (payload->graphs != nullptr) {
            for (const auto &graph : *asCompileGraphSet(payload->graphs)) {
                if (graph && std::ranges::find(out.graphs, graph) == out.graphs.end()) {
                    out.graphs.push_back(graph);
                }
            }
        }
    } else if (
        e.isOperGroup() && e.operGroup() != nullptr && e.operGroup()->resolvers().size() != 0) {
        out.ops = e.operGroup();
    } else if (EntityAccess::isGraphSet(e)) {
        for (const auto &graph : *asCompileGraphSet(EntityAccess::graphSet(e))) {
            if (graph && std::ranges::find(out.graphs, graph) == out.graphs.end()) {
                out.graphs.push_back(graph);
            }
        }
    }
    if (includeTemplates && EntityAccess::isGenericTemplate(e)) {
        for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(e)) {
            if (std::ranges::find(out.templates, tmpl) == out.templates.end()) {
                out.templates.push_back(tmpl);
            }
        }
    }
}

std::optional<Builder::OperatorOverloads>
Builder::builtinLayerNamed(const std::string &name, const camel::core::module::entity &answered) {
    // The built-in layer's name, assembled. The prelude IS the built-in layer (design principles
    // 14.2), and the two halves of such a name are kept in two places only because a `from`
    // declaration of the prelude installs its rules into the built-in module's group of that name
    // rather than keeping them (builder_modules.cpp, the `preludeModule` branch). So `filter`,
    // `map`, `len` and `fold` are ONE set here: the built-in group's rules and the functions
    // the prelude declares under the name -- the array's `map` and the range's, not one of the
    // two.
    //
    // This is not the cross-layer merge design principles 14.2 forbids: those two halves are one
    // layer, and a lookup that answered from one of them alone reported "no overload takes an
    // `int[]`" (the functions without the rules) or "no overload takes a `Range`" (the rules
    // without the functions) about a name that has both.
    OperatorOverloads set;
    gatherOverloads(answered, set);
    if (context_ != nullptr) {
        if (const auto fromPrelude = preludeEntity(name); fromPrelude.has_value()) {
            gatherOverloads(*fromPrelude, set);
        }
        const auto builtins = context_->importModule("");
        const auto entity   = builtins ? builtins->getNativeEntity(Reference(name)) : std::nullopt;
        if (entity.has_value()) {
            gatherOverloads(*entity, set);
        }
    }
    if (set.ops == nullptr || set.ops->resolvers().empty() ||
        (set.graphs.empty() && set.templates.empty())) {
        // No rules to choose among, or no function to choose: the plain branches of
        // resolveDRefNode resolve each form on its own.
        return std::nullopt;
    }
    return set;
}

const Builder::OperatorOverloads &Builder::importedOperatorOverloadsOf(const std::string &group) {
    const auto key = std::make_pair(static_cast<const void *>(module_.get()), group);
    if (auto it = importedOperators_.find(key); it != importedOperators_.end()) {
        return it->second;
    }
    // The operator groups of the built-in module and of the C++ modules merge into one group;
    // the overloads of modules written in Camel are functions and templates.
    OperatorOverloads set;
    std::vector<std::pair<std::string, resolver_ptr_t>> resolvers;
    for (const auto &imported : program_->exports_->importedOperatorOverloads(*module_, group)) {
        const auto &ent = imported.overloads;
        const std::string moduleName =
            imported.mod != nullptr ? imported.mod->name() : std::string();
        // One entity may carry the whole set -- the rules of the name's operator group and the
        // functions of the name a module also declares with a body -- so each form it carries is
        // a candidate, not only the first one: a module that declares the name both ways
        // contributes both forms, and taking only one would hide the other from resolution.
        if (ent.isOperGroup()) {
            if (const auto &ops = ent.operGroup()) {
                for (const auto &overload : ops->resolvers()) {
                    const bool known = std::ranges::any_of(resolvers, [&](const auto &have) {
                        return have.first == overload.first && have.second == overload.second;
                    });
                    if (!known) {
                        resolvers.push_back(overload);
                    }
                }
            }
        }
        if (camel::core::module::detail::EntityAccess::isGraphSet(ent)) {
            for (const auto &graph :
                 *asCompileGraphSet(camel::core::module::detail::EntityAccess::graphSet(ent))) {
                if (std::ranges::find(set.graphs, graph) == set.graphs.end()) {
                    set.graphs.push_back(graph);
                }
                // The merge that brings the ambient layer first does not know which module a
                // function came from; the module that exported it does, and its name is what a
                // diagnostic writes beside the overload.
                std::string &origin = set.moduleOf[graph.get()];
                if (origin.empty()) {
                    origin = moduleName;
                }
            }
        }
        if (camel::core::module::detail::EntityAccess::isGenericTemplate(ent)) {
            for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(ent)) {
                if (std::ranges::find(set.templates, tmpl) == set.templates.end()) {
                    set.templates.push_back(tmpl);
                }
                std::string &origin = set.moduleOf[tmpl.get()];
                if (origin.empty()) {
                    origin = moduleName;
                }
            }
        }
    }
    set.ops = OperatorGroup::merged(group, std::move(resolvers));
    return importedOperators_.emplace(key, std::move(set)).first->second;
}

const Builder::OperatorOverloads &
Builder::preludeOperatorOverloadsOf(const std::string &group, bool fromInsidePrelude) {
    // The prelude is the ambient layer: what it exports is reachable without an import (design
    // principles 14.2, layer 5), and it is not a module of this program, so the import sets do not
    // bring it. What it declares under `group` with a body is an overload of the name's operator
    // group like one this module declares or an import brings, and this is the set
    // `operatorOverloadsOf` merges. A declaration of the name without a body is a rule of a group
    // and arrives through the group itself, so only the forms with a body are collected here.
    const auto known = preludeOperators_.find(group);
    if (known != preludeOperators_.end()) {
        return known->second;
    }
    OperatorOverloads set;
    const module_ptr_t prelude = context_ != nullptr ? context_->preludeModule() : nullptr;
    if (prelude != nullptr && module_ != nullptr && program_->exports_ != nullptr &&
        (fromInsidePrelude || prelude.get() != module_.get())) {
        // Inside the prelude its names are its own, layer 2: a call there is resolved by the
        // module's declarations alone, and the builder of that module does not read this.
        const std::string name = prelude->name();
        for (const auto &overload :
             program_->exports_->exportedOperatorOverloads(*prelude, group)) {
            const entity &ent = overload.overloads;
            if (camel::core::module::detail::EntityAccess::isGraphSet(ent)) {
                for (const auto &graph :
                     *asCompileGraphSet(camel::core::module::detail::EntityAccess::graphSet(ent))) {
                    if (std::ranges::find(set.graphs, graph) == set.graphs.end()) {
                        set.graphs.push_back(graph);
                    }
                    std::string &origin = set.moduleOf[graph.get()];
                    if (origin.empty()) {
                        origin = name;
                    }
                }
            }
            if (camel::core::module::detail::EntityAccess::isGenericTemplate(ent)) {
                for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(ent)) {
                    if (std::ranges::find(set.templates, tmpl) == set.templates.end()) {
                        set.templates.push_back(tmpl);
                    }
                    std::string &origin = set.moduleOf[tmpl.get()];
                    if (origin.empty()) {
                        origin = name;
                    }
                }
            }
        }
    }
    if (set.graphs.empty() && prelude != nullptr && program_ != nullptr &&
        (fromInsidePrelude || module_.get() != prelude.get())) {
        // The checker reads the range conversion (`to_array(Range): int[]`, `range_nth`) while it
        // selects an operator, before the export table carries the prelude's bodies: the prelude
        // unit has been built already, so read its own top-level graphs directly. An empty answer
        // is still not cached below, so a caller during the prelude's load is answered again.
        const auto unit = program_->units_.find(prelude.get());
        if (unit != program_->units_.end() && unit->second != nullptr) {
            const std::string origin = prelude->name();
            for (graph_scope_ptr_t scope = unit->second->graphScope; scope;
                 scope                   = scope->outer()) {
                if (const auto graphs = scope->get(group, false);
                    graphs.has_value() && graphs.value()) {
                    for (const compile_graph_ptr_t &graph : *graphs.value()) {
                        if (graph && std::ranges::find(set.graphs, graph) == set.graphs.end()) {
                            set.graphs.push_back(graph);
                            set.moduleOf[graph.get()] = origin;
                        }
                    }
                    break;
                }
            }
        }
    }
    // An empty answer is not one to keep: the prelude's declarations are read while a module is
    // being loaded, so a name asked about before that finishes is answered "none" by a table that
    // is still being filled. Reading again later finds them; remembering the empty answer here
    // would keep them out of every later call of the program, which is a different program from
    // the one written. A set with something in it is what this cache is for.
    if (set.graphs.empty() && set.templates.empty()) {
        static const OperatorOverloads empty;
        return empty;
    }
    return preludeOperators_.emplace(group, std::move(set)).first->second;
}

// ---- An operator of the module that declares the operand's type (design principles 7.7) ----
//
// Names are looked up lexically where the expression is written. A value of a dependent type
// variable is also operated on as its type's declaration means, so an instance looks for the
// operator in the module that declares the operand's named type as well, not only in the module
// the generic function is written in; what the caller imported is not looked at. The types are
// concrete by the time an instance is built, so the declaring modules come from the operand
// types. Anonymous types (no declaration), builtin types and aliases of them (no declaration of
// their own) have no declaring module and are left to the lexical scope and the built-ins.
//
// The module that is asked is the one the type's declaration records (5.2: a named type's
// identity is its name and the declaring module), not a name of it: the declaration is where the
// reference was made, and nothing about which modules a program happens to hold -- the unit being
// built, the user modules loaded, the prelude, the imports -- can decide whether the lookup
// reaches it.

std::vector<std::pair<Module *, std::string>>
Builder::declaringModulesOf(const type_vec_t &withTypes, const type_vec_t &normTypes) {
    std::vector<std::pair<Module *, std::string>> found;
    const auto add = [&](Type *type) {
        type = valueTypeOf(type);
        if (type == nullptr) {
            return;
        }
        Module *module = nullptr;
        std::string name;
        if (type->code() == TypeCode::Struct) {
            const auto *structType = tt::as_ptr<StructType>(type);
            if (structType->named()) {
                module = structType->decl()->module();
                name   = structType->decl()->name();
            }
        } else if (const auto *enumType = asEnumType(type); enumType != nullptr) {
            module = enumType->decl()->module();
            name   = enumType->decl()->name();
        }
        // The module this unit builds is already in the lexical scope of the expression.
        if (module == nullptr || module == module_.get()) {
            return;
        }
        if (std::ranges::find(found, std::make_pair(module, name)) == found.end()) {
            found.emplace_back(module, std::move(name));
        }
    };
    for (Type *type : withTypes) {
        add(type);
    }
    for (Type *type : normTypes) {
        add(type);
    }
    return found;
}

Type *Builder::walkedElementTypeOf(Type *type) {
    type = valueTypeOf(type);
    if (type == nullptr || containsTypeVar(type)) {
        return nullptr;
    }
    if (type->code() == TypeCode::Array) {
        return tt::as_ptr<ArrayType>(type)->elemType();
    }
    // The answer of an `__iter__` overload for this type: the stream it hands out, and the element
    // type is what a round of it is.
    const auto elementsOf = [&](FunctionType *signature) -> Type * {
        if (signature == nullptr || signature->normTypesCount() != 1) {
            return nullptr;
        }
        Type *parameter = valueTypeOf(signature->normTypeAt(0));
        if (parameter == nullptr || !parameter->equals(type)) {
            return nullptr;
        }
        Type *answer = valueTypeOf(signature->exitType());
        if (answer == nullptr || answer->code() != TypeCode::Stream) {
            return nullptr;
        }
        return tt::as_ptr<StreamType>(answer)->elemType();
    };
    // The three sources the loop reads, in the loop's order: what this program declares, the
    // built-in group, and the module the type's declaration records (`builder_control.cpp`, the
    // loop's own resolution).
    for (const compile_graph_ptr_t &graph : operatorOverloadsOf("__iter__").graphs) {
        if (Type *element = elementsOf(graph->funcType())) {
            return element;
        }
    }
    for (const auto &[module, typeName] : declaringModulesOf({}, {type})) {
        for (const auto &overload :
             program_->exports_->exportedOperatorOverloads(*module, "__iter__")) {
            const entity &exported = overload.overloads;
            if (!camel::core::module::detail::EntityAccess::isGraphSet(exported)) {
                continue;
            }
            for (const auto &graph : *asCompileGraphSet(
                     camel::core::module::detail::EntityAccess::graphSet(exported))) {
                if (Type *element = elementsOf(graph->funcType())) {
                    return element;
                }
            }
        }
    }
    return nullptr;
}

bool Builder::addDeclaringModuleOverloads(
    node_handle_t dref, const std::string &group, const type_vec_t &withTypes,
    const type_vec_t &normTypes, const std::string &writtenGroup) {
    if (instantiationDepth_ == 0 || dref == nullptr) {
        // No dependent type variable: the operator is looked up where it is written, as before.
        return false;
    }
    const auto declaring = declaringModulesOf(withTypes, normTypes);
    if (declaring.empty()) {
        return false;
    }
    // `!=` and `!==` have no overloads of their own: an overload of `==` gives the first and an
    // overload of `===` the second (design principles 6.2, 6.3), exactly as for the overloads
    // the program declares (operatorDrefOf). What the program wrote says that, not the group
    // the call resolves in: for the built-in rule the DREF's group is already the comparison's.
    const char *negatedWhole = negatedWholeOf(writtenGroup);
    const bool negated       = negatedWhole != nullptr;
    const std::string wanted = negated ? std::string(negatedWhole) : group;
    auto known               = operatorOverloads_.find(dref);
    if (known == operatorOverloads_.end()) {
        known = operatorOverloads_.emplace(dref, operatorOverloadsOf(group)).first;
    }
    OperatorOverloads &set = known->second;
    bool added             = false;
    for (const auto &[module, typeName] : declaring) {
        for (const auto &overload :
             program_->exports_->exportedOperatorOverloads(*module, wanted)) {
            const entity &exported = overload.overloads;
            if (camel::core::module::detail::EntityAccess::isGraphSet(exported)) {
                for (const auto &graph : *asCompileGraphSet(
                         camel::core::module::detail::EntityAccess::graphSet(exported))) {
                    if (std::ranges::find(set.graphs, graph) == set.graphs.end()) {
                        set.graphs.push_back(graph);
                        set.moduleOf[graph.get()] = module->name();
                        added                     = true;
                    }
                }
            } else if (camel::core::module::detail::EntityAccess::isGenericTemplate(exported)) {
                for (const generic_template_ptr_t &generic : girTemplatesOfEntity(exported)) {
                    if (std::ranges::find(set.templates, generic) == set.templates.end()) {
                        set.templates.push_back(generic);
                        set.moduleOf[generic.get()] = module->name();
                        added                       = true;
                    }
                }
            }
        }
    }
    if (negated && added) {
        negatedEqualities_.insert(dref);
    }
    return added;
}

bool Builder::hasDeclaringModuleOperator(
    const std::string &group, const type_vec_t &withTypes, const type_vec_t &normTypes) {
    if (instantiationDepth_ == 0) {
        return false;
    }
    for (const auto &[module, typeName] : declaringModulesOf(withTypes, normTypes)) {
        if (!program_->exports_->exportedOperatorOverloads(*module, group).empty()) {
            return true;
        }
    }
    return false;
}

std::string
Builder::operatorSearchScopeText(const type_vec_t &withTypes, const type_vec_t &normTypes) {
    if (instantiationDepth_ == 0) {
        return {};
    }
    const auto declaring = declaringModulesOf(withTypes, normTypes);
    if (declaring.empty()) {
        // Nothing outside the lexical scope was searched: the usual message says it all.
        return {};
    }
    std::string where = "this module";
    if (module_ && context_ && context_->mainModule() != module_ && !module_->name().empty()) {
        where = "module '" + module_->name() + "'";
    }
    std::string text =
        "; searched the operators visible in " + where + " (where the expression is)";
    text += declaring.size() == 1 ? " and those of module " : " and those of modules ";
    for (size_t i = 0; i < declaring.size(); ++i) {
        if (i > 0) {
            text += i + 1 == declaring.size() ? " and " : ", ";
        }
        text +=
            "'" + declaring[i].first->name() + "' (which declares '" + declaring[i].second + "')";
    }
    return text;
}

bool Builder::hasProgramOperatorOverloads(const std::string &group) {
    return module_ != nullptr && hasProgramOperatorOverloadsFor(*module_, group);
}

bool Builder::hasProgramOperatorOverloadsFor(
    const camel::core::module::Module &user, const std::string &group) {
    if (!camel::core::isOverloadableOperatorGroup(group)) {
        return false;
    }
    // Scopes and templates the builder has already made: the question asked while a graph is
    // built sees the overloads of the graph's lexical scope and of the templates it has read.
    for (graph_scope_ptr_t scope = graphScope_; scope; scope = scope->outer()) {
        if (auto graphs = scope->get(group, false);
            graphs.has_value() && graphs.value() && !graphs.value()->empty()) {
            return true;
        }
    }
    if (auto it = operatorTemplates_.find(group);
        it != operatorTemplates_.end() && !it->second.empty()) {
        return true;
    }
    // Before the graph exists (the type stage), the module's own operator declarations are in
    // its name table, not in a graph scope; read them there so the two stages agree. A body-less
    // native operator is in `operators`, not a program function or template, and stays out.
    if (const camel::compile::name::ModuleNames *names = nameTables().find(&user);
        names != nullptr) {
        if (const auto functions = names->functions.find(group);
            functions != names->functions.end() && !functions->second.empty()) {
            return true;
        }
        if (const auto generics = names->generics.find(group);
            generics != names->generics.end() && !generics->second.empty()) {
            return true;
        }
    }
    if (program_ == nullptr || program_->exports_ == nullptr) {
        return false;
    }
    // The overloads the module's imports bring: graph sets (functions) and templates. The
    // built-in and prelude rules alone are not a program overload; the graph builder's own
    // reading above counts only these two forms from the imported set as well.
    for (const auto &imported : program_->exports_->importedOperatorOverloads(user, group)) {
        const auto &ent = imported.overloads;
        if (camel::core::module::detail::EntityAccess::isGraphSet(ent) ||
            camel::core::module::detail::EntityAccess::isGenericTemplate(ent)) {
            return true;
        }
    }
    return false;
}

node_handle_t Builder::operatorDrefOf(const std::string &group, const GCT::node_ptr_t &gct) {
    OperatorOverloads set = operatorOverloadsOf(group);
    // `!=` is not overloaded itself: an overload of `==` gives it (design principles 6.2, 6.3).
    // Where one applies, the call is the negation of that overload's call; where none does, it is
    // the negation of the built-in `==` as well, and the DREF below names `==`'s group so that the
    // call itself resolves it and builds the negation over its one result (visitLinkNode). The
    // built-in group path does not read negatedEqualities_ -- its only reader is the branch
    // above, where a declared overload was chosen -- so nothing is recorded for it here.
    bool negated = false;
    if (const char *whole = negatedWholeOf(group)) {
        if (OperatorOverloads equality = operatorOverloadsOf(whole);
            !equality.graphs.empty() || !equality.templates.empty()) {
            set.graphs    = std::move(equality.graphs);
            set.templates = std::move(equality.templates);
            set.moduleOf  = std::move(equality.moduleOf);
            negated       = true;
        } else if (equality.ops != nullptr) {
            // The built-in `==` / `===` is a registry rule of the operator table (`:op/eq_*`,
            // `:op/eq`), not a declared overload, so the rule itself is the group the DREF
            // names. `ops` is a shared pointer into that table, which outlives this DREF: a
            // borrow, no copy.
            set.ops = equality.ops;
        }
    }
    GUARD(set.ops != nullptr, "An operator has no group.");
    node_handle_t drefNode{currGraph_->addDrefNode(
        std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{set.ops})};
    registerNodeOrigin(context_, drefNode, gct, "gir.dref");
    if (recorder_) {
        std::vector<std::string> signatures;
        for (const auto &[uri, resolver] :
             set.ops != nullptr ? set.ops->resolvers()
                                : std::vector<std::pair<std::string, resolver_ptr_t>>()) {
            signatures.push_back(resolver->signature());
        }
        for (const auto &graph : set.graphs) {
            signatures.push_back(graph->funcType()->toString());
        }
        recorder_->operatorReferenced(gct->origin(), group, std::move(signatures));
    }
    if (!set.graphs.empty() || !set.templates.empty()) {
        operatorOverloads_[drefNode] = std::move(set);
        if (negated) {
            negatedEqualities_.insert(drefNode);
        }
    }
    return drefNode;
}

void Builder::rejectOperatorConflict(
    const std::string &group, FunctionType *funcType, const GCT::node_ptr_t &gct) {
    if (!camel::core::isOverloadableOperatorGroup(group) ||
        !checkedOperatorSignatures_.insert(funcType).second) {
        return;
    }
    type_vec_t params;
    for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
        params.push_back(funcType->normTypeAt(i));
        if (containsTypeVar(funcType->normTypeAt(i))) {
            // A generic overload: which arguments it takes is known at a call
            // (the resolver reports when it and another one both take them).
            return;
        }
    }
    const std::string symbol = operatorSymbolOf(group);
    const std::string types  = strutil::join(params, ", ", [](Type *t) { return t->toString(); });
    const OperatorOverloads set = operatorOverloadsOf(group);
    // A built-in (or C++ module) overload declared for exactly these parameter types is as
    // specific as this one: the two cannot both be meant. One that takes them as members of a
    // family of types (by content, a type rule over several types) is less specific, and this
    // one is preferred where both apply (design principles 6.3; the resolver's operator choice).
    const bool sameAsBuiltin =
        set.ops != nullptr && std::ranges::any_of(set.ops->resolvers(), [&](const auto &entry) {
            const FunctionType *fixed = entry.second->fixedSignature();
            if (fixed == nullptr || fixed->withTypesCount() != 0 ||
                fixed->normTypesCount() != params.size()) {
                return false;
            }
            for (size_t i = 0; i < params.size(); ++i) {
                if (!fixed->normTypeAt(i)->equals(params[i])) {
                    return false;
                }
            }
            return true;
        });
    if (sameAsBuiltin) {
        diags_->of(SemanticDiag::OperatorOverloadConflict)
            .atOrigin(gct->origin())
            .commit(symbol, types, " by the built-in operator or by an operator of a C++ module");
        throw BuildAbortException();
    }
    // An overload of another module with the same parameters (those of this module are a
    // Redeclaration, reported by rejectRedeclaredFunction).
    for (const auto &graph : set.graphs) {
        const auto module   = set.moduleOf.find(graph.get());
        FunctionType *other = graph->funcType();
        if (module == set.moduleOf.end() || other->normTypesCount() != params.size() ||
            other->withTypesCount() != 0) {
            continue;
        }
        bool same = true;
        for (size_t i = 0; same && i < params.size(); ++i) {
            same = other->normTypeAt(i)->equals(params[i]);
        }
        if (same) {
            diags_->of(SemanticDiag::OperatorOverloadConflict)
                .atOrigin(gct->origin())
                .commit(symbol, types, std::format(" by module '{}'", module->second));
            throw BuildAbortException();
        }
    }
}

void Builder::exportOperatorOverloads(const std::string &group, camel::source::origin_id_t origin) {
    bool exported = false;
    if (auto graphs = graphScope_->get(group, false);
        graphs.has_value() && graphs.value() && !graphs.value()->empty()) {
        program_->exports_->exportEntity(
            *module_,
            Reference(group),
            camel::core::module::detail::EntityAccess::makeGraphSet(
                eraseCompileGraphSet(graphs.value())));
        exported = true;
    }
    // Each generic overload under a name of its own (`__add__#0`): an exported name holds one
    // entity, and a template is not a graph a set could hold.
    if (auto it = operatorTemplates_.find(group); it != operatorTemplates_.end()) {
        size_t index = 0;
        for (const auto &[declaredIn, tmpl] : it->second) {
            if (declaredIn != templateScope_) {
                continue; // declared inside a function: not the module's
            }
            const Reference ref(std::format("{}#{}", group, index++));
            const std::vector<camel::compile::TemplatePtr> exportedTemplates{tmpl->decl};
            const std::vector<std::shared_ptr<void>> payload =
                camel::compile::makeTemplatePayload(exportedTemplates);
            if (payload.empty()) {
                continue;
            }
            program_->exports_->exportEntity(
                *module_,
                ref,
                camel::core::module::detail::EntityAccess::makeGenericTemplate(payload.front()));
            exported = true;
        }
    }
    if (!exported) {
        // A body-less declaration of an operator group (`export func operator ==(…): bool` in a
        // C++ module's declaration file) has no graph and no template. Its group was made from
        // the declaration and is already the module's own entity (`exportNativeOperators`), so
        // there is nothing missing here.
        if (const auto existing = module_->getNativeEntity(Reference(group));
            existing.has_value() && existing->isOperGroup()) {
            return;
        }
        // The group is the unit's own by the rules its fact rows state, and its export waits for
        // the pending rows the name shares with them (`declareModule`): the name is not missing,
        // and `exportNativeOperators` exports the group after that read.
        if (currentUnit() != nullptr) {
            const auto index = currentUnit()->nativeOperatorIndex.find(group);
            if (index != currentUnit()->nativeOperatorIndex.end() &&
                !currentUnit()->nativeOperators[index->second].rules.empty()) {
                return;
            }
        }
        diags_->of(SemanticDiag::UnresolvedReference).atOrigin(origin).commit(displayNameOf(group));
        throw BuildAbortException();
    }
}

compile_graph_ptr_t
Builder::operatorValueGraphOf(const oper_idx_ptr_t &op, const GCT::node_ptr_t &origin) {
    FunctionType *opType = op->funcType();
    if (opType == nullptr || !opType->hasExitType()) {
        return nullptr;
    }
    for (size_t i = 0; i < opType->withTypesCount(); ++i) {
        if (opType->withIsVarAt(i)) {
            return nullptr;
        }
    }
    for (size_t i = 0; i < opType->normTypesCount(); ++i) {
        if (opType->normIsVarAt(i)) {
            return nullptr;
        }
    }
    // One per place that names the operator: the function is built where it is used.
    const std::string key = std::format(
        "{}|{}|{}",
        static_cast<const void *>(currGraph_.get()),
        op->uri(),
        opType->toString());
    if (auto known = operatorValueGraphs_.find(key); known != operatorValueGraphs_.end()) {
        return known->second;
    }
    // Its own type object (a graph completes its function type in place).
    FunctionTypeFactory factory;
    factory.setExitType(opType->exitType());
    // The function value promises what the operator's type promises (effects plan 2.3): a call
    // through this value takes its accesses from the type, not by walking the one-node body.
    factory.setResources(opType->resources());
    const auto nameAt = [&](size_t argIndex, const char *prefix, size_t i) {
        return argIndex < opType->argNamesCount() && !opType->argNameAt(argIndex).empty()
                   ? std::string(opType->argNameAt(argIndex))
                   : std::format("{}{}", prefix, i);
    };
    for (size_t i = 0; i < opType->withTypesCount(); ++i) {
        factory.addWithArg(
            nameAt(i, "__w", i),
            opType->withTypeAt(i),
            false,
            opType->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < opType->normTypesCount(); ++i) {
        factory.addNormArg(
            nameAt(opType->withTypesCount() + i, "__n", i),
            opType->normTypeAt(i),
            false);
    }
    FunctionType *type = factory.build();

    compile_graph_ptr_t graph = enterScope(type);
    try {
        bodyStates_[graph.get()] = BodyState::Open;
        node_handle_t call       = graph->addOperNode(op, 0);
        stampPermissions(call);
        registerNodeOrigin(context_, call, origin, "gir.link.oper");
        for (draft_node_ref_t port : graph->view().withPorts()) {
            linkNodes(LinkType::With, graph->view().ref(port), call);
        }
        for (draft_node_ref_t port : graph->view().normPorts()) {
            linkNodes(LinkType::Norm, graph->view().ref(port), call);
        }
        setGraphReturnFromResult(graph, nodeIdOf(call), nodeIdOf(call), opType->exitType());
        bodyStates_[graph.get()] = BodyState::Built;
        registerBuiltBody(graph);
    } catch (...) {
        bodyStates_[graph.get()] = BodyState::Built;
        leaveScope();
        throw;
    }
    leaveScope();
    operatorValueGraphs_[key] = graph;
    return graph;
}

std::optional<Builder::SettledAnswer> Builder::settledAnswerOf(
    const oper_group_ptr_t &ops, const std::string &ruleUri,
    const camel::core::type::type_vec_t &types, Type *knownType) {
    if (types.empty()) {
        // No type argument was written, so no rule can be asked what it answers about one: a call
        // of it is a call, and a name of it is not yet a value of any particular type.
        return std::nullopt;
    }
    for (const auto &[uri, rule] : ops->resolvers()) {
        if (rule == nullptr || (!ruleUri.empty() && uri != ruleUri)) {
            continue;
        }
        const std::optional<slot_t> answer = rule->valueFromTypeArgs(types);
        if (!answer.has_value()) {
            // This rule reads something a run has: a call of it is a node, and a name of it is a
            // function that calls it. Not an answer, and not this rule's question.
            continue;
        }
        // The answer is the call's result, so its type is the one `resolveForCall` promises for the
        // same type arguments -- unless the call is already resolved and holds that type.
        Type *answerType = knownType;
        if (answerType == nullptr) {
            const std::optional<FunctionType *> callType =
                rule->resolveForCall(types, nullptr, {}, {}, static_args_t{});
            answerType =
                callType.has_value() && *callType != nullptr ? (*callType)->exitType() : nullptr;
        }
        if (answerType == nullptr) {
            return std::nullopt;
        }
        return SettledAnswer{*answer, answerType};
    }
    return std::nullopt;
}

compile_graph_ptr_t
Builder::answerValueGraphOf(Type *answerType, slot_t answer, const GCT::node_ptr_t &origin) {
    if (answerType == nullptr) {
        return nullptr;
    }
    // Its own type object (a graph completes its function type in place): no parameters, and the
    // answer's type as the result -- the call it stands for takes no argument either.
    FunctionTypeFactory factory;
    factory.setExitType(answerType);
    FunctionType *type        = factory.build();
    compile_graph_ptr_t graph = enterScope(type);
    registerGraphOrigin(context_, graph, origin, unitIndexOf(graph), "gir.answer.graph");
    try {
        bodyStates_[graph.get()] = BodyState::Open;
        // The body is the value: a settled answer is a constant of the program, and no port of
        // this function is read (`FuncTypeResolver::valueFromTypeArgs`).
        auto &draft         = graph->transaction().edit();
        node_handle_t value = draft.ref(draft.materializeStaticValue(answer, answerType, 0));
        registerNodeOrigin(context_, value, origin, "gir.answer.graph");
        setGraphReturnFromResult(graph, nodeIdOf(value), nodeIdOf(value), answerType);
        bodyStates_[graph.get()] = BodyState::Built;
        registerBuiltBody(graph);
    } catch (...) {
        bodyStates_[graph.get()] = BodyState::Built;
        leaveScope();
        throw;
    }
    leaveScope();
    return graph;
}

node_handle_t Builder::overloadValueFor(
    node_handle_t node, FunctionType *expected, const GCT::node_ptr_t &origin) {
    if (!isDrefNode(node) || expected == nullptr || !expected->hasExitType()) {
        return nullptr;
    }
    const type_vec_t withTypes(expected->withTypesSpan().begin(), expected->withTypesSpan().end());
    const type_vec_t normTypes(expected->normTypesSpan().begin(), expected->normTypesSpan().end());
    const auto &target = nodeGraphOf(node)->drefTarget(node);
    if (std::holds_alternative<graph_vec_ptr_t>(target)) {
        auto graphs = asCompileGraphVec(target);
        if (!graphs) {
            return nullptr;
        }
        // The checker chose the function this name stands for in the position it is written
        // (`let f: (x: int) => int = inc`, `on_int(twice, 21)`, `map<trim>`) and the record
        // names the declaration: its written signature is the graph's signature. A decorated
        // function's value is its decorator's and stays `functionValueOf`'s.
        const GCT::TypedTree::TypedNode *typed = typedRecordOf(origin);
        if (typed == nullptr || typed->resolution == nullptr ||
            typed->resolution->status != GCT::TypedTree::ResolutionRecord::Status::Selected) {
            return nullptr;
        }
        for (const auto &g : *graphs) {
            if (!decoratedOf_.contains(g.get()) &&
                g->funcType() == typed->resolution->selectedSourceSignature) {
                if (typed->resolution->filledDefaults.empty()) {
                    return createFuncDataNode(g, true, false);
                }
                // The position states a type shorter than the declaration's: the declaration's
                // trailing parameters the type leaves out are filled from its written defaults,
                // and the value passes them (expressions 6.1).
                node_handle_t value = createFuncDataNode(g, true, false);
                if (value == nullptr) {
                    return nullptr;
                }
                return filledValue(
                    node,
                    value,
                    g->funcType(),
                    defaultsOfDeclaration(g.get(), g->funcType()),
                    typed->resolution->filledDefaults,
                    origin);
            }
        }
        return nullptr;
    }
    if (std::holds_alternative<oper_group_ptr_t>(target)) {
        const auto &ops = std::get<oper_group_ptr_t>(target);
        oper_idx_ptr_t chosen;
        const auto typed = explicitOperatorTypes_.find(node);
        const type_vec_t explicitTypes =
            typed == explicitOperatorTypes_.end() ? type_vec_t{} : typed->second;
        const std::vector<StaticArg> statics(normTypes.size());
        for (size_t i = 0; i < ops->resolvers().size(); ++i) {
            const std::string &uri = ops->resolvers()[i].first;
            const type::resolver_ptr_t &resolver = ops->resolvers()[i].second;
            auto type = resolver->resolveForCall(
                explicitTypes,
                expected->exitType(),
                withTypes,
                normTypes,
                statics);
            if (!type || !(*type)->hasExitType() ||
                !(*type)->exitType()->equals(expected->exitType())) {
                continue;
            }
            // The rule is one of the call's overloads only where its own `when` says so
            // (design principles 6.4): a rule whose condition is false for these arguments
            // cannot be the one the value means, so it is not a second candidate and the
            // writing order of two declarations never decides (the same question
            // the resolver answers for a call).
            if (ruleVerdictForCall(
                    resolver,
                    ops->name(),
                    withTypes,
                    normTypes,
                    nullptr,
                    explicitTypes) != RuleVerdict::Applies) {
                continue;
            }
            if (chosen) {
                return nullptr;
            }
            chosen = std::make_shared<OperatorIndex>(ops->name(), *type, uri, ops->operAt(i));
        }
        if (chosen) {
            explicitOperatorTypes_.erase(node);
            // A call that is already its own answer (`extent_of::<float[2, 3]>`) is a function of
            // no parameters that gives it, not a call of the operator: the answer is a fact of the
            // type arguments written with this name, and nothing in the graph or at run time reads
            // them back. `settledAnswerOf` is where the rule is asked; this position builds the
            // function that gives what it answers, as the two other positions that take such a
            // name as a value do.
            if (const auto settled = settledAnswerOf(
                    ops,
                    chosen->uri(),
                    explicitTypes,
                    chosen->funcType() != nullptr ? chosen->funcType()->exitType() : nullptr)) {
                if (compile_graph_ptr_t graph =
                        answerValueGraphOf(settled->type, settled->value, origin)) {
                    return createFuncDataNode(graph, true, false);
                }
            }
            if (compile_graph_ptr_t graph = operatorValueGraphOf(chosen, origin)) {
                return createFuncDataNode(graph, true, false);
            }
        }
    }
    return nullptr;
}

void Builder::recordMadeCallOperator(const GCT::node_ptr_t &call, const oper_group_ptr_t &ops) {
    if (call == nullptr || ops == nullptr) {
        return;
    }
    const auto &rules = ops->resolvers();
    if (rules.size() != 1) {
        // The compiler makes these calls of the built-in groups it knows: a tag check, an
        // interval's `to_range`, the failure of `fail`, a write's index. Each names one rule,
        // and that rule is the selection. A group that grew a second rule is a different
        // mechanism, not an answer this site can state; no record is written for such a call,
        // and a reader of its record skips it (`madeCallsWithoutRecord_`, typedRecordOf).
        madeCallsWithoutRecord_.insert(call);
        return;
    }
    const GCT::Tree::NodeId id = tree_->idOf(call);
    if (id == GCT::Tree::kInvalidNodeId) {
        return;
    }
    GCT::TypedTree::TypedNode &record = tree_->typed().entry(id);
    if (record.resolution != nullptr) {
        return;
    }
    auto resolution            = std::make_shared<GCT::TypedTree::ResolutionRecord>();
    resolution->status         = GCT::TypedTree::ResolutionRecord::Status::Selected;
    resolution->candidateCount = 1;
    record.resolution          = std::move(resolution);
    record.selected.kind       = GCT::TypedTree::SelectedDecl::Kind::Rule;
    GCT::TypedTree::ResolvedOperator &selected = record.selected.resolvedOperator;
    selected.group                             = ops.get();
    selected.ruleIndex                         = 0;
    selected.uri                               = rules.front().first;
    selected.oper                              = ops->operAt(0);
}

namespace {

/// One rule's answer to a call, with the one retry the declaration's form ports need. A `with`
/// argument whose parameter is written `T?` or `T!` enters the form, as it always did here. An
/// ordinary argument is not entered here: the checker decides whether a rule takes the call, and
/// a call the checker refused is not asked again by the builder. A rest pack takes its arguments
/// as they are.
std::optional<FunctionType *> callRuleWithEntering(
    const type::resolver_ptr_t &active, FunctionType *declared, const type_vec_t &explicitTypes,
    Type *expectedResult, type_vec_t &ruleWith, type_vec_t &ruleNorm,
    std::vector<camel::core::type::StaticArg> &ruleStatics, size_t withStaticsAt) {
    auto result =
        active->resolveForCall(explicitTypes, expectedResult, ruleWith, ruleNorm, ruleStatics);
    if (result || declared == nullptr) {
        return result;
    }
    bool changed = false;
    {
        type_vec_t entered = ruleWith;
        for (size_t j = 0; j < entered.size() && j < declared->withTypesCount(); ++j) {
            Type *param = declared->withTypeAt(j);
            if (param == nullptr || param == entered[j] || asTagged(param) == nullptr ||
                asTagged(entered[j]) != nullptr) {
                continue;
            }
            if (entersImplicitly(param, entered[j])) {
                // The `with` argument's constant is read in the type it entered, like an
                // ordinary one: the word a rule reads and the type it reads it in are one.
                if (withStaticsAt + j < ruleStatics.size()) {
                    ruleStatics[withStaticsAt + j] =
                        gct::enteredStaticArg(ruleStatics[withStaticsAt + j], entered[j], param);
                }
                entered[j] = param;
                changed    = true;
            }
        }
        ruleWith = std::move(entered);
    }
    if (!changed) {
        return result;
    }
    return active->resolveForCall(explicitTypes, expectedResult, ruleWith, ruleNorm, ruleStatics);
}

} // namespace

std::optional<oper_idx_ptr_t> Builder::resolveUnrecordedGroupedCall(
    const oper_group_ptr_t &ops, const type_vec_t &explicitTypes, Type *expectedResult,
    const type_vec_t &withTypes, const type_vec_t &normTypes, static_args_t normStatics,
    std::vector<std::pair<std::string, std::string>> &unmet, std::vector<std::string> *ambiguous,
    const std::vector<Argument> *withInputs, const GCT::node_ptr_t &origin) {
    // The fallback for the calls the checker left without a selected body: the compiler's own
    // calls (its `to_range` and built-in checks, which the checker never walks as source), the
    // calls whose candidates carry a type-layer condition the checker does not read yet, and a
    // selected body the group set's own formation holds (the selected signature is never used in
    // its place). A call the checker answered with Selected, UnmetCondition or Ambiguous does not
    // come here unless that selected body is missing from the set.
    std::optional<oper_idx_ptr_t> chosen;
    std::vector<std::string> holding;
    for (size_t i = 0; i < ops->resolvers().size(); ++i) {
        const std::string &uri               = ops->resolvers()[i].first;
        const type::resolver_ptr_t &resolver = ops->resolvers()[i].second;
        type_vec_t ruleWith                  = withTypes;
        FunctionType *declaration            = resolver->fixedSignature() != nullptr
                                                   ? resolver->fixedSignature()
                                                   : resolver->declaredSignature();
        FunctionType *declared               = declaration;
        type::resolver_ptr_t active          = resolver;
        if (declared != nullptr && withInputs != nullptr &&
            dynamic_cast<const camel::core::type::DeclaredFuncTypeResolver *>(resolver.get()) !=
                nullptr) {
            FunctionType *resolved = resolveDependentCallSignature(
                declared,
                *withInputs,
                withTypes,
                ops->name(),
                origin);
            if (resolved != nullptr && resolved != declared) {
                declared = resolved;
                active   = camel::core::type::DeclaredFuncTypeResolver::create(resolved);
            }
        }
        if (declared != nullptr) {
            const auto completed = withTypesCompletedFor(declaration, withTypes, withInputs);
            // As on the selected path: a rule that does not need the missing `with` still answers
            // the call as written (`debug::print` without `<fmt>`).
            if (completed.has_value()) {
                ruleWith = *completed;
            }
        }
        // A heterogeneous group (`slice_sub`/`slice_str`/`slice_bytes`, `debug::print`'s two
        // forms, `error`) has no single declaration for `defaultsOfCallee` to read; the rule's
        // declaration signature does name the declaration whose ordinary defaults the call leaves
        // out.
        type_vec_t ruleNorm = normTypes;
        std::vector<camel::core::type::StaticArg> ruleStatics(
            normStatics.begin(),
            normStatics.end());
        if (declared != nullptr) {
            completeNormDefaultsFor(declaration, ruleNorm, ruleStatics);
        }
        auto result = callRuleWithEntering(
            active,
            declared,
            explicitTypes,
            expectedResult,
            ruleWith,
            ruleNorm,
            ruleStatics,
            normTypes.size());
        if (!result) {
            continue;
        }
        std::string condition;
        type_vec_t verdictTypes = explicitTypes;
        if (explicitTypes.empty()) {
            if (const auto *entered = dynamic_cast<const DeclaredFuncTypeResolver *>(active.get());
                entered != nullptr && !entered->resolve(ruleWith, ruleNorm).has_value()) {
                if (auto fromExpected = entered->typesFromExpected(expectedResult)) {
                    verdictTypes = std::move(*fromExpected);
                }
            }
        }
        const RuleVerdict verdict =
            ruleVerdictForCall(active, ops->name(), ruleWith, ruleNorm, &condition, verdictTypes);
        if (verdict == RuleVerdict::ConditionUnmet) {
            unmet.emplace_back(active->signature(), std::move(condition));
            continue;
        }
        if (verdict == RuleVerdict::NotThisRule) {
            continue;
        }
        if (!chosen) {
            chosen = std::make_shared<OperatorIndex>(ops->name(), *result, uri, ops->operAt(i));
        }
        if (ambiguous != nullptr && program_->nativeRuleConditions_.contains(resolver.get())) {
            holding.push_back(active->signature() + " — when " + condition);
        }
    }
    if (ambiguous != nullptr && holding.size() > 1) {
        std::ranges::sort(holding);
        holding.erase(std::ranges::unique(holding).begin(), holding.end());
        *ambiguous = std::move(holding);
    }
    return chosen;
}

std::optional<oper_idx_ptr_t> Builder::resolveSelectedOperatorRule(
    const oper_group_ptr_t &ops, const type_vec_t &explicitTypes, Type *expectedResult,
    const type_vec_t &withTypes, const type_vec_t &normTypes, static_args_t normStatics,
    const std::vector<Argument> *withInputs, const GCT::node_ptr_t &origin,
    const gct::TypedTree::ResolvedOperator &selected) {
    // The checker already chose this rule and asked it (the written types first, the entered
    // instance only when the rule refuses them); the instance the record holds is the call's
    // signature. The builder uses that instance and asks no rule again. A record that does not
    // carry the whole call -- a declaration selection, a dependent signature, a `with` or
    // ordinary default the declaration completes -- is resolved here from the declaration's
    // arguments: those are the arguments' reading of the chosen declaration, not a choice among
    // declarations.
    // A rule identified by the record's group/operator is that rule, even when the group holds
    // other rules under the same URI (a native name's overloads share the implementation URI).
    // A selected native declaration carries no group identity: its rule is the one of that URI
    // whose parameters take this call, and every rule under the URI is tried.
    // `a != b` resolves in `==`'s group (the checker reads the equality group for the written
    // inequality and negates the one result), while the DREF this call follows still names the
    // written group. A candidate from a declaring-module overlay also records the group copy the
    // checker gathered it from, which need not be the group this call's DREF holds the rule in.
    // Use the recorded group when it actually holds the selected rule; otherwise the group the
    // call follows answers for it, as it did before the record.
    const auto holdsRule = [&](const OperatorGroup *group) {
        if (group == nullptr || selected.uri.empty()) {
            return false;
        }
        const auto &rules = group->resolvers();
        if (selected.ruleEntity != nullptr) {
            return std::any_of(rules.begin(), rules.end(), [&](const auto &entry) {
                return entry.first == selected.uri &&
                       static_cast<const void *>(entry.second.get()) == selected.ruleEntity;
            });
        }
        if (selected.ruleIndex < rules.size() && rules[selected.ruleIndex].first == selected.uri) {
            return true;
        }
        return std::any_of(rules.begin(), rules.end(), [&](const auto &entry) {
            return entry.first == selected.uri;
        });
    };
    const OperatorGroup *ruleGroup = ops.get();
    if (holdsRule(selected.group)) {
        ruleGroup = selected.group;
    } else if (!holdsRule(ops.get()) && selected.group != nullptr) {
        ruleGroup = selected.group;
    }
    const auto &ruleResolvers = ruleGroup->resolvers();
    const bool ruleIdentity   = selected.group != nullptr || selected.oper != 0;
    if (!selected.uri.empty()) {
        // A candidate gathered from another copy of the group (an exported overload set and the
        // target's own set are different group objects) keeps the rule entity, not an index into
        // this group's resolver list. Locate the rule by that entity first; only when it is absent
        // here does the record's index apply, and only if the index names the same URI.
        std::optional<size_t> identityIndex;
        if (selected.ruleEntity != nullptr) {
            for (size_t i = 0; i < ruleResolvers.size(); ++i) {
                if (static_cast<const void *>(ruleResolvers[i].second.get()) ==
                    selected.ruleEntity) {
                    identityIndex = i;
                    break;
                }
            }
        }
        if (!identityIndex.has_value() && ruleIdentity &&
            selected.ruleIndex < ruleResolvers.size() &&
            ruleResolvers[selected.ruleIndex].first == selected.uri) {
            identityIndex = selected.ruleIndex;
        }
        for (size_t i = 0; i < ruleResolvers.size(); ++i) {
            const std::string &uri               = ruleResolvers[i].first;
            const type::resolver_ptr_t &resolver = ruleResolvers[i].second;
            if (uri != selected.uri || (identityIndex.has_value() && i != *identityIndex)) {
                continue;
            }
            type_vec_t ruleWith         = withTypes;
            FunctionType *declaration   = resolver->fixedSignature() != nullptr
                                              ? resolver->fixedSignature()
                                              : resolver->declaredSignature();
            FunctionType *declared      = declaration;
            type::resolver_ptr_t active = resolver;
            if (declared != nullptr && withInputs != nullptr &&
                dynamic_cast<const camel::core::type::DeclaredFuncTypeResolver *>(resolver.get()) !=
                    nullptr) {
                FunctionType *resolved = resolveDependentCallSignature(
                    declared,
                    *withInputs,
                    withTypes,
                    ops->name(),
                    origin);
                if (resolved != nullptr && resolved != declared) {
                    declared = resolved;
                    active   = camel::core::type::DeclaredFuncTypeResolver::create(resolved);
                }
            }
            if (declared != nullptr) {
                const auto completed = withTypesCompletedFor(declaration, withTypes, withInputs);
                // A missing `with` the module gives no default for is still asked of the rule as
                // written: `debug::print`'s `<fmt>` selects the formatted form, and the call
                // without it is the plain form the same rule answers (`debugPrinting` takes no
                // `with`). A rule that needs the parameter refuses it here itself.
                if (completed.has_value()) {
                    ruleWith = *completed;
                }
            }
            type_vec_t ruleNorm = normTypes;
            std::vector<camel::core::type::StaticArg> ruleStatics(
                normStatics.begin(),
                normStatics.end());
            if (declared != nullptr) {
                completeNormDefaultsFor(declaration, ruleNorm, ruleStatics);
            }
            // The record states the instance the checker read the call as: the written type where
            // the position takes it, and the entered type where the rule refused the written one
            // (`state::set(rq, 5)` is `(r: int?&, v: int?)`, `slice` keeps its constant bounds as
            // the `int` they are written as). The builder asks no rule which types the call has:
            // it asks the resolver once with that instance -- the constants of the positions that
            // enter read in the entered type (`gct::enteredStaticArg`) -- and keeps the answer,
            // because the graph reads a rule's answer as its declaration states it (`sum<axis>`
            // answers the open rank `T[...]`, `grad` a `pure` function) while the rule's own
            // answer may state a narrower result than the declaration the call wrote.
            if (const FunctionType *instance = selected.funcType;
                instance != nullptr && declared == declaration &&
                ruleWith.size() == withTypes.size() && ruleNorm.size() == normTypes.size() &&
                instance->withTypesCount() == ruleWith.size() &&
                instance->normTypesCount() == ruleNorm.size()) {
                type_vec_t askWith                                   = ruleWith;
                type_vec_t askNorm                                   = ruleNorm;
                std::vector<camel::core::type::StaticArg> askStatics = ruleStatics;
                for (size_t n = 0; n < askNorm.size(); ++n) {
                    Type *entered = instance->normTypeAt(n);
                    if (entered == nullptr || entered->assignableFrom(askNorm[n])) {
                        continue;
                    }
                    if (n < askStatics.size()) {
                        askStatics[n] = gct::enteredStaticArg(askStatics[n], askNorm[n], entered);
                    }
                    askNorm[n] = entered;
                }
                for (size_t w = 0; w < askWith.size(); ++w) {
                    Type *entered = instance->withTypeAt(w);
                    if (entered == nullptr || entered->assignableFrom(askWith[w])) {
                        continue;
                    }
                    const size_t at = normTypes.size() + w;
                    if (at < askStatics.size()) {
                        askStatics[at] = gct::enteredStaticArg(askStatics[at], askWith[w], entered);
                    }
                    askWith[w] = entered;
                }
                if (auto result = active->resolveForCall(
                        explicitTypes,
                        expectedResult,
                        askWith,
                        askNorm,
                        askStatics);
                    result.has_value() && *result != nullptr) {
                    return std::make_shared<OperatorIndex>(
                        ops->name(),
                        *result,
                        uri,
                        ruleGroup->operAt(i));
                }
            }
            // A record that does not carry the call whole (a declaration selection, a completed
            // default, a dependent signature) or an instance the resolver refuses: the rule is
            // read from the declaration as written first -- `slice` reads its bounds as an `int`
            // or as the tagged `int?` -- and an argument the declaration takes only after entering
            // is entered to the instance the record holds when the written types are refused.
            const type_vec_t writtenWith = ruleWith;
            const type_vec_t writtenNorm = normTypes;
            const std::vector<camel::core::type::StaticArg> writtenStatics(
                normStatics.begin(),
                normStatics.end());
            auto result = callRuleWithEntering(
                active,
                declared,
                explicitTypes,
                expectedResult,
                ruleWith,
                ruleNorm,
                ruleStatics,
                normTypes.size());
            // A rule that refuses the written types is asked with the instance the checker
            // selected: an ordinary argument that entered a `T?`/`T!` parameter is that form's
            // type there (`state::set(rq, 5)` asks `(r: int?&, v: int?)`), and a `with` argument
            // that entered one is the same. The constants of the positions that enter are read in
            // the entered type (`gct::enteredStaticArg`), so the word the rule reads and the type
            // it reads it in are one.
            if (!result.has_value()) {
                if (const FunctionType *instance = selected.funcType;
                    instance != nullptr && instance->withTypesCount() == writtenWith.size() &&
                    instance->normTypesCount() >= writtenNorm.size()) {
                    type_vec_t enteredWith                                   = writtenWith;
                    type_vec_t enteredNorm                                   = writtenNorm;
                    std::vector<camel::core::type::StaticArg> enteredStatics = writtenStatics;
                    bool enteredAny                                          = false;
                    for (size_t i = 0; i < enteredNorm.size(); ++i) {
                        Type *entered = instance->normTypeAt(i);
                        // A written type the position already takes as written stays: the
                        // instance's `float[]` does not narrow `float[4]` to no extent.
                        if (entered == nullptr || entered->assignableFrom(enteredNorm[i])) {
                            continue;
                        }
                        if (i < enteredStatics.size()) {
                            enteredStatics[i] =
                                gct::enteredStaticArg(enteredStatics[i], writtenNorm[i], entered);
                        }
                        enteredNorm[i] = entered;
                        enteredAny     = true;
                    }
                    for (size_t j = 0; j < enteredWith.size() && j < instance->withTypesCount();
                         ++j) {
                        Type *entered = instance->withTypeAt(j);
                        if (entered == nullptr || entered->assignableFrom(enteredWith[j])) {
                            continue;
                        }
                        const size_t at = writtenNorm.size() + j;
                        if (at < enteredStatics.size()) {
                            enteredStatics[at] =
                                gct::enteredStaticArg(enteredStatics[at], writtenWith[j], entered);
                        }
                        enteredWith[j] = entered;
                        enteredAny     = true;
                    }
                    if (enteredAny) {
                        if (declared != nullptr) {
                            completeNormDefaultsFor(declaration, enteredNorm, enteredStatics);
                        }
                        result = callRuleWithEntering(
                            active,
                            declared,
                            explicitTypes,
                            expectedResult,
                            enteredWith,
                            enteredNorm,
                            enteredStatics,
                            normTypes.size());
                    }
                }
            }
            if (result.has_value()) {
                return std::make_shared<OperatorIndex>(
                    ops->name(),
                    *result,
                    uri,
                    ruleGroup->operAt(i));
            }
        }
    }
    // The selected rule or declaration names an implementation the group holds, but its own
    // answer refused this call (a static index check, a shape check, a type rule that declines
    // these arguments). The call's report is that refusal, asked of the group's rules by the
    // caller; it is not a missing rule, and the selected signature is not used in its place.
    if (std::any_of(ruleResolvers.begin(), ruleResolvers.end(), [&](const auto &entry) {
            return entry.first == selected.uri;
        })) {
        return std::nullopt;
    }
    reportInternalError(
        origin,
        std::format(
            "the overload record selected a rule of '{}' with URI '{}' for this call, but the "
            "group holds no rule under that URI; the selected signature is not used as a fallback",
            ops->name(),
            selected.uri));
}

bool Builder::completeNormDefaultsFor(
    FunctionType *declaration, type_vec_t &normTypes,
    std::vector<camel::core::type::StaticArg> &statics) const {
    if (declaration == nullptr) {
        return false;
    }
    const size_t count = declaration->normTypesCount();
    const size_t fixed = declaration->hasRest() && count > 0 ? count - 1 : count;
    if (normTypes.size() >= fixed) {
        return false;
    }
    const auto defaults = defaults_.find(declaration);
    if (defaults == defaults_.end()) {
        return false;
    }
    for (size_t i = normTypes.size(); i < fixed; ++i) {
        if (i >= defaults->second.norm.size() || !defaults->second.norm[i].has_value() ||
            defaults->second.norm[i]->data == nullptr) {
            return false;
        }
    }
    for (size_t i = normTypes.size(); i < fixed; ++i) {
        const auto &value = *defaults->second.norm[i];
        normTypes.push_back(value.data->type());
        statics.emplace_back();
    }
    return true;
}

std::optional<type_vec_t> Builder::withTypesCompletedFor(
    FunctionType *declaration, const type_vec_t &withTypes,
    const std::vector<Argument> *withInputs) const {
    // A pack among the `with` parameters takes whatever is written beyond the fixed ones, and
    // is not a parameter a default could fill.
    const size_t arity = declaration->withTypesCount() - (declaration->hasWithRest() ? 1 : 0);
    if (withTypes.size() > arity) {
        return withTypes; // too many: the rule says so itself
    }
    const auto defaults  = defaults_.find(declaration);
    type_vec_t completed = withTypes;
    completed.resize(arity, nullptr);
    for (size_t i = 0; i < arity; ++i) {
        const bool written =
            i < withTypes.size() &&
            !(withInputs != nullptr && i < withInputs->size() && (*withInputs)[i].left);
        if (written) {
            continue;
        }
        if (defaults == defaults_.end() || i >= defaults->second.with.size() ||
            !defaults->second.with[i].has_value()) {
            return std::nullopt;
        }
        completed[i] = defaults->second.with[i]->data->type();
    }
    return completed;
}

std::string Builder::unstatedBindingForCall(
    const oper_group_ptr_t &ops, const type_vec_t &explicitTypes, const type_vec_t &normTypes) {
    // A call that writes its type arguments has already fixed the variables they name, so an
    // empty literal among its arguments is an argument the call answered for itself: what it
    // said is what the argument takes, and the type it takes is not one the call infers.
    if (std::ranges::any_of(explicitTypes, [](Type *type) {
            return type != nullptr && type->code() != TypeCode::Void;
        })) {
        return {};
    }
    for (const auto &[uri, resolver] : ops->resolvers()) {
        (void)uri;
        // The signature the rule declares, with its type variables still in it: a rule that
        // computes its signature from the arguments writes no variable a call could leave open.
        FunctionType *declared = resolver->declaredSignature();
        if (declared == nullptr) {
            continue;
        }
        // The arguments are matched to the parameters the way the call wrote them: a `constas`
        // parameter is written at its own position and is not a runtime argument.
        size_t written = 0;
        for (size_t i = 0; i < declared->normTypesCount() && written < normTypes.size(); ++i) {
            if (declared->normIsConstasAt(i)) {
                continue;
            }
            const std::string name =
                unstatedBindingOf(declared->normTypeAt(i), valueTypeOf(normTypes[written]));
            ++written;
            if (!name.empty()) {
                return name;
            }
        }
    }
    return {};
}

bool Builder::plainOperatorAvailableFor(
    const std::string &group, const std::vector<Argument> &operands, const type_vec_t &normTypes) {
    if (normTypes.size() != operands.size()) {
        return false;
    }
    std::vector<StaticArg> statics;
    statics.reserve(operands.size());
    for (const Argument &operand : operands) {
        statics.push_back(staticArgOf(operand.node));
    }
    // A built-in operator, or one a module registers for the types it declares (the `+` the
    // tensor module declares for a numeric array): the group answers for the operand types
    // alone (design principles 6.3).
    if (operatorOverloadsOf(group).ops->resolve({}, normTypes, statics).has_value()) {
        return true;
    }
    // An `operator` the program writes, or one an import brings: its parameters are matched
    // where the ordinary call of the plain operator is built, and no type's origin enters it.
    if (hasProgramOperatorOverloads(group)) {
        return true;
    }
    // The module that declares the operand's type offers the operator with the type
    // (design principles 7.7): asked of the types, as the operator itself is.
    return hasDeclaringModuleOperator(group, {}, normTypes);
}

} // namespace camel::compile::gir
