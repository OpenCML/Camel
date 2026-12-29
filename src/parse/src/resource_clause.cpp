// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/resource_clause.h"

#include <string>
#include <vector>

#include "camel/core/resource_semantics.h"
#include "camel/parse/ast/type.h"

namespace camel::parse {
namespace {

constexpr size_t kNoParameter = static_cast<size_t>(-1);

size_t parameterNamed(std::span<const std::string_view> parameters, std::string_view name) {
    for (size_t index = 0; index < parameters.size(); ++index) {
        if (parameters[index] == name) {
            return index;
        }
    }
    return kNoParameter;
}

/// The text of one key inside an `atLeast` clause: a resource by the name it was written under, a
/// resource variable by the name its parameter has. A handle cannot be named this way -- a clause
/// that lists resources names names, not origins -- so it spells as the representation's own text.
std::string spelledKey(
    const core::sem::resource::ResourceKey &key, std::span<const std::string_view> parameters) {
    switch (key.kind()) {
    case core::sem::resource::ResourceKeyKind::External:
        return std::string(key.qualifiedName());
    case core::sem::resource::ResourceKeyKind::Parameter:
        if (key.parameterIndex() < parameters.size()) {
            return std::string(parameters[key.parameterIndex()]);
        }
        return key.toString();
    case core::sem::resource::ResourceKeyKind::Handle:
        return key.toString();
    }
    return key.toString();
}

} // namespace

ClauseWords readClauseWords(std::string_view written) noexcept {
    ClauseWords words;
    words.rest = written;
    if (words.rest.starts_with("spelling")) {
        words.spelling = true;
        words.rest.remove_prefix(std::string_view("spelling").size());
    }
    for (;;) {
        if (words.rest.starts_with("pure")) {
            words.pure = true;
            words.rest.remove_prefix(std::string_view("pure").size());
        } else if (words.rest.starts_with("panic")) {
            words.panic = true;
            words.rest.remove_prefix(std::string_view("panic").size());
        } else {
            break;
        }
    }
    return words;
}

ClauseReading readResourceClause(
    const ast::ResourceClauseLoad *written, std::span<const std::string_view> parameters) {
    ClauseReading reading;
    if (written == nullptr) {
        return reading;
    }

    reading.panic    = written->panic();
    reading.spelling = written->spelling();

    // `pure` is "only *" and says everything about resources there is to say.
    if (written->pure()) {
        reading.clause = core::sem::resource::ResourceClause::pure();
        return reading;
    }

    // `uses only [...]`: the selectors are names, `*` and `handle`; a selector without `var` reads
    // only and one with `var` reads and writes. Properties are a named gap of this card.
    if (written->only()) {
        std::vector<core::sem::resource::Selector> selectors;
        for (const ast::ResourceClauseLoad::OnlySelector &item : written->onlySelectors()) {
            using Kind = ast::ResourceClauseLoad::OnlySelector::Kind;
            switch (item.kind) {
            case Kind::Star:
                selectors.push_back(core::sem::resource::Selector::any(item.writable));
                break;
            case Kind::Handle:
                selectors.push_back(core::sem::resource::Selector::handles(item.writable));
                break;
            case Kind::Name:
                selectors.push_back(
                    core::sem::resource::Selector::named(item.resource.toString(), item.writable));
                break;
            }
        }
        reading.clause = core::sem::resource::ResourceClause::only(std::move(selectors));
        return reading;
    }

    // `panic` or `spelling` alone writes a capability and no account of the resources: the same
    // reading as a clause that promises nothing, so the clause stays open and the two words are the
    // reading's own.
    const std::vector<ast::ResourceClauseLoad::Uses> &uses = written->uses();
    if (uses.empty()) {
        return reading;
    }

    core::sem::resource::ResourceSet required;
    for (const ast::ResourceClauseLoad::Uses &use : uses) {
        // `*` is every resource: it is kept as the one key the clause language gives it, the
        // external resource named `*`, read without `var` and written with it. The semantic
        // reading (`ResourceSignature::anyResource`) is this same entry, and the graph, the
        // scheduler and every backend meet it through the one conflict rule.
        const std::string name = use.star ? std::string("*") : use.resource.toString();
        const size_t index     = use.star ? kNoParameter : parameterNamed(parameters, name);
        core::sem::resource::ResourceKey key =
            index == kNoParameter ? core::sem::resource::ResourceKey::external(name)
                                  : core::sem::resource::ResourceKey::parameter(index);
        required.add(
            core::sem::resource::Access{
                std::move(key),
                use.write ? core::sem::resource::AccessKind::Write
                          : core::sem::resource::AccessKind::Read,
                std::nullopt});
    }
    reading.clause = core::sem::resource::ResourceClause::atLeast(std::move(required));
    return reading;
}

std::string spellResourceClause(
    const core::sem::resource::ResourceClause &clause,
    std::span<const std::string_view> parameters) {
    switch (clause.form()) {
    case core::sem::resource::ClauseForm::Open:
        return {};
    case core::sem::resource::ClauseForm::AtLeast: {
        // "At least nothing" promises nothing, which is what writing no clause says: it spells as
        // no clause rather than as an entry-less `uses`.
        if (clause.required().empty()) {
            return {};
        }
        std::vector<std::string> entries;
        for (const core::sem::resource::Access &access : clause.required().accesses()) {
            std::string entry;
            if (access.kind == core::sem::resource::AccessKind::Write) {
                entry += "var ";
            }
            entry += spelledKey(access.key, parameters);
            entries.push_back(std::move(entry));
        }
        return "uses " + core::sem::usesList(entries);
    }
    case core::sem::resource::ClauseForm::Only:
        // `pure` is the shorthand and spells as itself; an explicit list spells as the source form
        // `uses only [...]`, with `var` on the selectors that allow writes.
        if (clause.isPure()) {
            return "pure";
        }
        return "uses " + clause.toString();
    }
    return {};
}

} // namespace camel::parse