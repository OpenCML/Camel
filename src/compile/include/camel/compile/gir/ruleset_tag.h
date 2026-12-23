// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The rule-set mark, read the same way by the checker and the graph builder.
 *
 * A module is a rule set when a type it declares carries the standard tag `ruleset`
 * (`rewrite::ruleset`, stdlib/rewrite.cml). The tag is an entity of the module, so a tag a
 * program declares itself under the same word is a different tag: only the resolved tag's
 * identity says whether the mark is the standard one. This header is the one place that
 * resolves a written tag use and makes that comparison, and both readers ask it before a
 * module body exists.
 */

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/core/context/context.h"
#include "camel/core/module/module.h"
#include "camel/core/tags.h"

#include <functional>
#include <optional>
#include <string>
#include <unordered_set>

namespace camel::compile::gir {

/// The tag a use written in `module` names: a tag the module declares, a core tag for an
/// unqualified name, or the tag an import brings (design principles 6.2). This is the
/// resolution order of the builder's tag reader.
inline std::optional<camel::core::tag::TagId> resolveTagUse(
    const camel::core::module::Module &module, camel::core::module::ProgramExports &exports,
    const std::string &written) {
    if (auto local = module.declaredTag(written); local.has_value()) {
        return local;
    }
    if (written.find("::") == std::string::npos) {
        if (auto core = camel::core::tag::find(std::string_view{}, written); core.has_value()) {
            return core;
        }
    }
    auto entity = exports.importedEntity(module, Reference(written));
    if (entity.has_value() && entity->isTag()) {
        return entity->tagId();
    }
    return std::nullopt;
}

/// The tag `rewrite::ruleset` declares: what a `#ruleset` mark must be, not a tag of the same
/// word declared elsewhere.
inline std::optional<camel::core::tag::TagId> standardRuleSetTag() {
    return camel::core::tag::find("rewrite", "ruleset");
}

/// Whether the use written in `module` resolves to the standard rule-set tag.
inline bool tagUseIsRuleSet(
    const camel::core::module::Module &module, camel::core::module::ProgramExports &exports,
    const std::string &written) {
    const std::optional<camel::core::tag::TagId> use      = resolveTagUse(module, exports, written);
    const std::optional<camel::core::tag::TagId> standard = standardRuleSetTag();
    return use.has_value() && standard.has_value() && *use == *standard;
}

/// Whether one of the types `module` declares carries the standard rule-set tag. The type
/// declarations and the namespace tag scopes are the construction tree's, so the fact is
/// available before the module body (and its rules) is built.
inline bool moduleDeclaresRuleSet(
    const camel::core::module::Module &module, camel::core::module::ProgramExports &exports,
    const camel::compile::gct::Tree &tree) {
    const camel::compile::gct::node_ptr_t root = tree.root();
    if (root == nullptr) {
        return false;
    }
    std::unordered_set<const camel::compile::gct::Node *> seen;
    std::function<bool(const camel::compile::gct::node_ptr_t &)> visit =
        [&](const camel::compile::gct::node_ptr_t &node) -> bool {
        if (node == nullptr || !seen.insert(node).second) {
            return false;
        }
        if (node->type() == camel::compile::gct::NodeKind::DECL && !node->isFunc()) {
            if (const auto *uses = tree.tagUsesOf(node); uses != nullptr) {
                for (const camel::compile::gct::TagUse &use : *uses) {
                    if (tagUseIsRuleSet(module, exports, use.name)) {
                        return true;
                    }
                }
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (visit(node->at(i))) {
                return true;
            }
        }
        return false;
    };
    if (visit(root)) {
        return true;
    }
    if (const auto *scopes = tree.namespaceTagScopes(); scopes != nullptr) {
        for (const auto &[scope, tags] : *scopes) {
            (void)scope;
            if (!tags.hasType) {
                continue;
            }
            for (const camel::compile::gct::TagUse &use : tags.uses) {
                if (tagUseIsRuleSet(module, exports, use.name)) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace camel::compile::gir
