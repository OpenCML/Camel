// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resource declarations of operators (see resource_semantics.h): names, builders, the
 * conservative reading, the consistency check and the text form.
 */

#include "camel/core/resource_semantics.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <unordered_set>

#include "camel/core/module/module.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/other.h"

namespace camel::core::sem {

std::string_view resourceClassName(ResourceClass cls) {
    switch (cls) {
    case ResourceClass::Unknown:
        return "unknown";
    case ResourceClass::Variable:
        return "variable";
    case ResourceClass::Object:
        return "object";
    case ResourceClass::Foreign:
        return "foreign";
    case ResourceClass::Ambient:
        return "ambient";
    case ResourceClass::Handle:
        return "handle";
    }
    return "unknown";
}

std::string_view accessModeName(AccessMode mode) {
    switch (mode) {
    case AccessMode::Read:
        return "read";
    case AccessMode::Write:
        return "write";
    case AccessMode::ReadModifyWrite:
        return "rmw";
    case AccessMode::AtomicUpdate:
        return "atomic";
    }
    return "rmw";
}

std::string_view resultAliasName(ResultAlias::Kind kind) {
    switch (kind) {
    case ResultAlias::Kind::Fresh:
        return "fresh";
    case ResultAlias::Kind::Same:
        return "same";
    case ResultAlias::Kind::View:
        return "view";
    case ResultAlias::Kind::MayAlias:
        return "may_alias";
    case ResultAlias::Kind::Unknown:
        return "unknown";
    }
    return "unknown";
}

ResourceAccess
operandAccess(ResourceClass cls, uint8_t operand, AccessMode mode, std::string name) {
    return ResourceAccess{
        .resource = Resource{.cls = cls, .name = std::move(name)},
        .binding  = ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = operand},
        .region   = ResourceRegion{},
        .mode     = mode,
    };
}

ResourceAccess ambientAccess(std::string name, AccessMode mode, ResourceModifiers modifiers) {
    return ResourceAccess{
        .resource  = Resource{.cls = ResourceClass::Ambient, .name = std::move(name)},
        .binding   = ResourceBinding{.kind = ResourceBinding::Kind::Ambient},
        .region    = ResourceRegion{},
        .mode      = mode,
        .modifiers = std::move(modifiers),
    };
}

ResourceSpec externalAmbient(std::string name, AccessMode mode) {
    return ResourceSpec{.accesses = {ambientAccess(std::move(name), mode)}, .externalEffect = true};
}

ResourceSpec
externalAmbient(std::string name, AccessMode mode, const ResourceModifiers &modifiers) {
    return ResourceSpec{
        .accesses       = {ambientAccess(std::move(name), mode, modifiers)},
        .externalEffect = true};
}

ResourceAccess globalAccess(AccessMode mode) {
    // The class is Unknown on purpose: this is the reading of an operator that declares nothing,
    // not something a module may write (design principles 3.3, the "global" resource).
    return ResourceAccess{
        .resource = Resource{.cls = ResourceClass::Unknown, .name = "global"},
        .binding  = ResourceBinding{.kind = ResourceBinding::Kind::Ambient},
        .region   = ResourceRegion{.kind = ResourceRegion::Kind::Unknown},
        .mode     = mode,
    };
}

ResourceSpec externalGlobal(AccessMode mode) {
    return ResourceSpec{.accesses = {globalAccess(mode)}, .externalEffect = true};
}

ResourceSpec
conservativeResources(size_t normCount, size_t withCount, bool pure, bool externalEffect) {
    ResourceSpec spec;
    if (pure) {
        return spec;
    }
    // Every operand may name a resource the operator reads and writes, whole; the result may be
    // any of them. Indexes past a byte are not representable, and no operator has that many.
    for (size_t i = 0; i < normCount && i < 0xFF; ++i) {
        spec.accesses.push_back(
            ResourceAccess{
                .resource = Resource{},
                .binding =
                    ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = uint8_t(i)},
                .region = ResourceRegion{.kind = ResourceRegion::Kind::Unknown},
                .mode   = AccessMode::ReadModifyWrite,
            });
    }
    for (size_t i = 0; i < withCount && i < 0xFF; ++i) {
        spec.accesses.push_back(
            ResourceAccess{
                .resource = Resource{},
                .binding =
                    ResourceBinding{.kind = ResourceBinding::Kind::With, .index = uint8_t(i)},
                .region = ResourceRegion{.kind = ResourceRegion::Kind::Unknown},
                .mode   = AccessMode::ReadModifyWrite,
            });
    }
    spec.result         = ResultAlias{.kind = ResultAlias::Kind::Unknown};
    spec.externalEffect = externalEffect;
    return spec;
}

bool writesOperand(const ResourceSpec &spec, bool isWith, size_t index) {
    const auto kind = isWith ? ResourceBinding::Kind::With : ResourceBinding::Kind::Norm;
    for (const ResourceAccess &access : spec.accesses) {
        if (access.binding.kind == kind && access.binding.index == index && writes(access.mode)) {
            return true;
        }
    }
    return false;
}

bool touchesClass(const ResourceSpec &spec, ResourceClass cls, bool writesOnly) {
    for (const ResourceAccess &access : spec.accesses) {
        if (access.resource.cls == cls && (!writesOnly || writes(access.mode))) {
            return true;
        }
    }
    return false;
}

std::optional<std::string> checkVarParameters(
    const ResourceSpec &spec, const std::vector<bool> &withVars,
    const std::vector<bool> &normVars) {
    for (const bool isWith : {false, true}) {
        const std::vector<bool> &vars = isWith ? withVars : normVars;
        for (size_t i = 0; i < vars.size(); ++i) {
            const bool written = writesOperand(spec, isWith, i);
            if (vars[i] && !written) {
                return std::format(
                    "the signature has a var {} parameter {} that the declaration does not write",
                    isWith ? "with" : "ordinary",
                    i);
            }
            if (!vars[i] && !isWith) {
                // A cell or an in-place object is written through a var parameter only.
                for (const ResourceAccess &access : spec.accesses) {
                    if (access.binding.kind == ResourceBinding::Kind::Norm &&
                        access.binding.index == i && writes(access.mode) &&
                        (access.resource.cls == ResourceClass::Variable ||
                         access.resource.cls == ResourceClass::Object)) {
                        return std::format(
                            "the declaration writes a {} through ordinary parameter {}, which is "
                            "not a var parameter",
                            resourceClassName(access.resource.cls),
                            i);
                    }
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> checkResources(const ResourceSpec &spec) {
    const auto named = [](ResourceClass cls) {
        return cls == ResourceClass::Foreign || cls == ResourceClass::Ambient ||
               cls == ResourceClass::Handle;
    };
    for (const ResourceAccess &access : spec.accesses) {
        const Resource &r = access.resource;
        if (r.cls == ResourceClass::Unknown) {
            // The one declaration that names no class: the "global" access of `externalGlobal`,
            // which is every resource with the access it gives (`process::exit`'s `uses var *`).
            // Anything else of unknown class is still the reading of an undeclared operator.
            if (r.name != "global" || access.binding.kind != ResourceBinding::Kind::Ambient) {
                return std::string(
                    "an access names the class of its resource (unknown is the reading "
                    "of an undeclared operator, not a declaration)");
            }
            continue;
        }
        if (named(r.cls) && r.name.empty()) {
            return std::format("a resource of class {} has a name", resourceClassName(r.cls));
        }
        if (!named(r.cls) && !r.name.empty()) {
            return std::format(
                "a resource of class {} has no name ('{}')",
                resourceClassName(r.cls),
                r.name);
        }
        const bool ambientBinding = access.binding.kind == ResourceBinding::Kind::Ambient;
        if ((r.cls == ResourceClass::Ambient) != ambientBinding) {
            return std::string(
                ambientBinding ? "only an ambient resource is named by no operand"
                               : "an ambient resource is named by no operand");
        }
        if (access.binding.kind == ResourceBinding::Kind::Capture) {
            return std::string("an operator's access is bound to an operand, not a capture");
        }
    }
    if (spec.allocates) {
        if (spec.allocates->cls == ResourceClass::Unknown ||
            spec.allocates->cls == ResourceClass::Ambient) {
            return std::string(
                "an operator allocates a variable, an object, a handle or a foreign resource");
        }
        if (named(spec.allocates->cls) == spec.allocates->name.empty()) {
            return std::string(
                "the resource it allocates is named exactly when it is a handle or foreign");
        }
    }
    const ResultAlias::Kind k = spec.result.kind;
    if ((k == ResultAlias::Kind::Same || k == ResultAlias::Kind::View) &&
        spec.result.operand == 0xFF) {
        return std::format("a result that is {} names its operand", resultAliasName(k));
    }
    for (const ResourceBinding &at : spec.functionSlots) {
        // A node's effect is the union of two sources (design principles 3.3): the accesses the
        // operator declares for itself and the accesses of the function value the named operand
        // carries -- `map` over a function that prints reaches `console`, and an operator that runs
        // the program's code *and* touches a driver reaches both. The two are statements about
        // different things, so having both is the true shape of such an operator and not a
        // double statement; each half is checked on its own above.
        //
        // What no declaration can mean is an access to the very operand that carries the function:
        // a function value has no identity (design principles 7.2), so it is not a resource, and
        // an access bound to that operand would say the operand is one.
        for (const ResourceAccess &access : spec.accesses) {
            if (access.binding.kind == at.kind && access.binding.index == at.index) {
                return std::format(
                    "an access is bound to the {} operand {} that carries the function, and a "
                    "function value is not a resource",
                    at.kind == ResourceBinding::Kind::Norm ? "ordinary" : "with",
                    at.index);
            }
        }
    }
    return std::nullopt;
}

AccessMode uniteAccess(AccessMode left, AccessMode right) {
    return left == right ? left : AccessMode::ReadModifyWrite;
}

ResourceModifierConflict conflictOf(const ResourceModifiers &modifiers) {
    // The page's "组合" list, in the order it states them. The words are read from the record, not
    // from a spelling, so an entry that states the same record cannot be refused where the other is
    // accepted.
    if (modifiers.unordered && modifiers.overwriting) {
        return ResourceModifierConflict::UnorderedOverwriting;
    }
    if (modifiers.readonly &&
        (modifiers.unordered || modifiers.idempotent || modifiers.overwriting)) {
        return ResourceModifierConflict::ReadonlyWritten;
    }
    if (modifiers.observed && modifiers.readonly) {
        return ResourceModifierConflict::ObservedReadonly;
    }
    return ResourceModifierConflict::None;
}

ResourceModifierConflictWords
conflictWords(const ResourceModifiers &modifiers, ResourceModifierConflict conflict) {
    switch (conflict) {
    case ResourceModifierConflict::None:
        return {};
    case ResourceModifierConflict::UnorderedOverwriting:
        return {"unordered", "overwriting"};
    case ResourceModifierConflict::ReadonlyWritten:
        // The write word the statement actually wrote, so the report names what the author sees.
        if (modifiers.unordered) {
            return {"readonly", "unordered"};
        }
        if (modifiers.idempotent) {
            return {"readonly", "idempotent"};
        }
        return {"readonly", "overwriting"};
    case ResourceModifierConflict::ObservedReadonly:
        return {"observed", "readonly"};
    }
    return {};
}

namespace {

/// The record's own table: one row per word, in the one order the words are printed in. Adding a
/// word to the record is a field above and a row here -- the parse layer has its own table for the
/// words a program writes (`parse/ast/resource_modifiers.h`), and this one is the semantic record's
/// half of that pair (design principles 3.3).
struct ModifierRow {
    std::string_view word;
    bool ResourceModifiers::*field;
};

constexpr auto kModifierRows = std::to_array<ModifierRow>({
    {"unordered", &ResourceModifiers::unordered},
    {"idempotent", &ResourceModifiers::idempotent},
    {"overwriting", &ResourceModifiers::overwriting},
    {"readonly", &ResourceModifiers::readonly},
    {"observed", &ResourceModifiers::observed},
});

} // namespace

bool ResourceModifiers::hasModifier(size_t index) const {
    return index < kModifierRows.size() && this->*(kModifierRows[index].field);
}

void ResourceModifiers::setModifier(size_t index, bool written) {
    if (index < kModifierRows.size()) {
        this->*(kModifierRows[index].field) = written;
    }
}

bool ResourceModifiers::any() const {
    for (const ModifierRow &row : kModifierRows) {
        if (this->*(row.field)) {
            return true;
        }
    }
    return false;
}

std::string toString(const ResourceModifiers &modifiers) {
    // The table's order. Two entries that state the same record print the same text, which is what
    // the agreement check compares.
    std::string out;
    for (const ModifierRow &row : kModifierRows) {
        if (modifiers.*(row.field)) {
            out += " ";
            out += row.word;
        }
    }
    return out;
}

ResourceModifiers uniteModifiers(const ResourceModifiers &left, const ResourceModifiers &right) {
    // A word holds if either statement says it: a use united with another use of the same resource
    // cannot lose what one of them promised.
    ResourceModifiers united;
    united.unordered   = left.unordered || right.unordered;
    united.idempotent  = left.idempotent || right.idempotent;
    united.overwriting = left.overwriting || right.overwriting;
    united.readonly    = left.readonly || right.readonly;
    united.observed    = left.observed || right.observed;
    return united;
}

ResourceEqualities equalitiesOf(const ResourceModifiers &modifiers, AccessMode mode) {
    ResourceEqualities equalities;
    // A read is a dependency (design principles 3.3): its value may go unused, two identical reads
    // with no write between them are one, and reads may be ordered either way. It never erases --
    // reading a resource changes nothing, but a program that reads a value it uses is not
    // "nothing".
    if (!writes(mode)) {
        equalities.discard = true;
        equalities.copy    = true;
        equalities.commute = true;
        return equalities;
    }
    // A write is an effect: by default it satisfies none of the four, and each word of the
    // declaration grants one. `observed` is the exception that erases the access in the semantics
    // (the implementation keeps the node: that is the other layer,
    // docs/design/evaluation/resources.cn.md).
    equalities.erase   = modifiers.observed;
    equalities.discard = modifiers.observed;
    equalities.copy    = modifiers.idempotent || modifiers.overwriting;
    equalities.commute = modifiers.unordered;
    return equalities;
}

bool commute(
    const ResourceModifiers &modifiers, AccessMode left, AccessMode right, bool leftResultUsed) {
    // The pair question, read from the per-access answers: a read never commutes with a write (a
    // read must see the writes before it, whatever the resource grants), and two accesses of one
    // kind commute when each of them may be ordered either way. One thing the per-access answers
    // cannot see is added here: an atomic update's answer is the state before the update, so when
    // the program reads it, a reader can tell which of two updates ran first and the update
    // commutes with nothing that writes, `unordered` or not (evaluation 6.9, 9).
    if (left == AccessMode::AtomicUpdate && leftResultUsed) {
        return false;
    }
    if (writes(left) != writes(right)) {
        return false;
    }
    return equalitiesOf(modifiers, left).commute && equalitiesOf(modifiers, right).commute;
}

bool accessesConflict(
    const ResourceModifiers &left, AccessMode leftMode, bool leftResultUsed,
    const ResourceModifiers &right, AccessMode rightMode, bool rightResultUsed) {
    // The pair, as the negation of what `commute` grants: the two may stand in either order only
    // when each side's declaration lets the other cross it. Written here once, so a caller asking
    // "do these two conflict" cannot arrive at a different pair rule by asking the two sides in
    // the other order or by combining the answers itself.
    return !(
        commute(left, leftMode, rightMode, leftResultUsed) &&
        commute(right, rightMode, leftMode, rightResultUsed));
}

bool accessesConflict(
    const ResourceModifiers &left, AccessMode leftMode, const ResourceModifiers &right,
    AccessMode rightMode) {
    return accessesConflict(left, leftMode, true, right, rightMode, true);
}

std::string toString(const ResourceAccess &access) {
    std::string out =
        std::format("{} {}", accessModeName(access.mode), resourceClassName(access.resource.cls));
    if (!access.resource.name.empty()) {
        out += " " + access.resource.name;
    }
    switch (access.binding.kind) {
    case ResourceBinding::Kind::Norm:
        out += std::format(" norm {}", access.binding.index);
        break;
    case ResourceBinding::Kind::With:
        out += std::format(" with {}", access.binding.index);
        break;
    case ResourceBinding::Kind::Capture:
        out += std::format(" capture {}", access.binding.index);
        break;
    case ResourceBinding::Kind::Ambient:
        break;
    }
    switch (access.region.kind) {
    case ResourceRegion::Kind::Whole:
        if (access.resource.cls != ResourceClass::Ambient) {
            out += " whole";
        }
        break;
    case ResourceRegion::Kind::Unknown:
        out += " region unknown";
        break;
    case ResourceRegion::Kind::Mapped:
        switch (access.region.map) {
        case ResourceRegion::Map::Norm:
            out += std::format(" region of norm {}", access.region.operand);
            break;
        case ResourceRegion::Map::With:
            out += std::format(" region of with {}", access.region.operand);
            break;
        case ResourceRegion::Map::Write:
            out += " region of the write";
            break;
        }
        break;
    }
    return out;
}

std::string toString(const ResourceSpec &spec) {
    if (spec.none()) {
        return "none";
    }
    std::string out;
    const auto part = [&](const std::string &text) { out += (out.empty() ? "" : "; ") + text; };
    for (const ResourceAccess &access : spec.accesses) {
        part(toString(access));
    }
    if (spec.result.kind != ResultAlias::Kind::Fresh) {
        std::string result = std::format("result {}", resultAliasName(spec.result.kind));
        if (spec.result.operand != 0xFF) {
            result += std::format(" {}", spec.result.operand);
        }
        part(result);
    }
    if (spec.allocates) {
        std::string allocates = std::format("allocates {}", resourceClassName(spec.allocates->cls));
        if (!spec.allocates->name.empty()) {
            allocates += " " + spec.allocates->name;
        }
        part(allocates);
    }
    if (spec.externalEffect) {
        part("external");
    }
    for (const ResourceBinding &at : spec.functionSlots) {
        // The accesses are not itemized here: they are the function's that the operand carries.
        // Said in words, because "none" would be a different statement.
        part(
            std::format(
                "accesses of the function in {} {}",
                at.kind == ResourceBinding::Kind::Norm ? "norm" : "with",
                at.index));
    }
    return out;
}

ResourceSignature signatureOf(const ResourceSpec &spec, size_t withCount) {
    ResourceSignature sig;
    sig.mode     = ResourceSignature::Mode::Concrete;
    sig.external = spec.externalEffect;
    sig.spelling = spec.spelling;
    for (const ResourceAccess &access : spec.accesses) {
        // An `observed` resource is only written, and in the semantics the write is nothing at all
        // (design principles 3.1, "程序输出与调试观察分开"): it does not enter the signature -- not
        // a parameter's uses, not the ambient's -- so an operator that only observes is pure and a
        // pure function that calls it stays pure, which is what lets `debug::print` stand in a pure
        // body without changing the body's type. The write is the implementation's: the kernel
        // runs, the resource's declaration says the build keeps it, and nothing in the graph is
        // ordered by it.
        if (access.modifiers.observed) {
            continue;
        }
        // The "global" resource (`globalAccess`, class Unknown, ambient) is the reading of an
        // operator that declares nothing: it stands for every resource, and the signature keeps it
        // as the `*` entry a clause writes (ResourceSignature::anyResource), not as an ambient
        // resource of a name no declaration gives.
        if (access.binding.kind == ResourceBinding::Kind::Ambient &&
            access.resource.cls == ResourceClass::Unknown) {
            sig.anyResource = sig.anyResource.has_value()
                                  ? uniteAccess(*sig.anyResource, access.mode)
                                  : access.mode;
            continue;
        }
        switch (access.binding.kind) {
        case ResourceBinding::Kind::Norm:
        case ResourceBinding::Kind::With: {
            // The signature numbers with parameters first, ordinary ones after them; a spec
            // numbers the two kinds separately.
            const size_t index =
                size_t(access.binding.index) +
                (access.binding.kind == ResourceBinding::Kind::With ? 0 : withCount);
            if (index > 0xFF) {
                break;
            }
            auto found = std::find_if(sig.params.begin(), sig.params.end(), [&](const auto &use) {
                return use.index == index && use.cls == access.resource.cls &&
                       use.name == access.resource.name;
            });
            if (found == sig.params.end()) {
                sig.params.push_back(
                    ResourceSignature::ParamUse{
                        .index = static_cast<uint8_t>(index),
                        .cls   = access.resource.cls,
                        .name  = access.resource.name,
                        .mode  = access.mode});
            } else {
                // One parameter can carry more than one resource: the value handed to it is one
                // place, and a `var` parameter is read both as the cell it names and as what the
                // cell holds. Two uses of the *same* resource are one use, and the wider mode is
                // the promise; a use of another class or another resource is another entry.
                found->mode = uniteAccess(found->mode, access.mode);
            }
            break;
        }
        case ResourceBinding::Kind::Ambient: {
            auto found = std::find_if(sig.ambient.begin(), sig.ambient.end(), [&](const auto &use) {
                return use.name == access.resource.name;
            });
            if (found == sig.ambient.end()) {
                sig.ambient.push_back(
                    ResourceSignature::AmbientUse{
                        .name      = access.resource.name,
                        .mode      = access.mode,
                        .modifiers = access.modifiers});
            } else {
                found->mode      = uniteAccess(found->mode, access.mode);
                found->modifiers = uniteModifiers(found->modifiers, access.modifiers);
            }
            break;
        }
        case ResourceBinding::Kind::Capture:
            sig.captures.push_back(access.binding.index);
            break;
        }
    }
    for (const ResourceBinding &slot : spec.functionSlots) {
        if (slot.kind != ResourceBinding::Kind::Norm && slot.kind != ResourceBinding::Kind::With) {
            continue;
        }
        const size_t index =
            size_t(slot.index) + (slot.kind == ResourceBinding::Kind::With ? 0 : withCount);
        if (index > 0xFF) {
            continue;
        }
        sig.params.push_back(
            ResourceSignature::ParamUse{
                .index = static_cast<uint8_t>(index),
                .cls   = ResourceClass::Object,
                .mode  = AccessMode::Read,
                .kind  = ResourceSignature::ParamKind::Function});
    }
    // One order for every signature, and it is the one `ResourceSignature::params` documents
    // (`resource_semantics.h`): a signature's identity is a memberwise comparison -- what a type's
    // intern key and its mangled form read -- so two spellings of one signature have to be one
    // sequence, and a parameter that carries more than one resource needs an answer for the entries
    // it shares an index with. Sorting by the index alone left their order to the sort, which is
    // not stable.
    std::sort(sig.params.begin(), sig.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.kind != b.kind) {
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    std::sort(sig.ambient.begin(), sig.ambient.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    std::sort(sig.captures.begin(), sig.captures.end());
    sig.captures.erase(std::unique(sig.captures.begin(), sig.captures.end()), sig.captures.end());
    ambientCarriesExternal(sig);
    return sig;
}

bool writesSomething(const ResourceSignature &signature) {
    // A type parameter the clause names (`uses F`) is not a promise about what the function type
    // it stands for does: until it is substituted the signature is open, and an open signature
    // reads as a touch (the conservative reading every unnamed access gets).
    if (!signature.typeUses.empty()) {
        return true;
    }
    for (const ResourceSignature::ParamUse &use : signature.params) {
        // A function slot is not a promise about what the function does: it is filled by an
        // argument, and the check against `pure` or `uses only` happens where the argument fills
        // it. Reading the slot conservatively here would refuse a callback that is pure.
        if (use.kind == ResourceSignature::ParamKind::Function) {
            continue;
        }
        if (writes(use.mode)) {
            return true;
        }
    }
    for (const ResourceSignature::AmbientUse &use : signature.ambient) {
        // An ambient resource is state the program does not own, by definition: writing one is a
        // write outside the program whatever its name (`console`, `fs`, a module's own state). An
        // `observed` resource is the exception: its write is passive and enters no footprint, so
        // it does not break a `pure` promise.
        if (writes(use.mode) && !use.modifiers.observed) {
            return true;
        }
    }
    // A capture is recorded where it is written: the cell lives longer than the call, so writing it
    // is an effect of the call (design principles 3.3).
    if (!signature.captures.empty()) {
        return true;
    }
    // A class the walk could not name, or a cell of the function's own making that outlives the
    // call because a closure holding it was handed out: a read of any one of the class is still a
    // read; only a write is a write (effect-facts.cn.md 1: the class top carries its access).
    for (const AnyUse &use : signature.anyOf) {
        if (writes(use.mode)) {
            return true;
        }
    }
    // `*` is every resource: `uses *` reads every one and writes none, `uses var *` writes every
    // one, and both listed is a read-modify-write. What the caller may count on is the write: a
    // read of every resource is no more a write than a read of one, and its `external` entry is
    // that read, not an unknown write (the `uses` clause has no separate "outside" word).
    if (signature.anyResource.has_value()) {
        return writes(*signature.anyResource);
    }
    // An external effect with no ambient resource to explain it: the write an operator that
    // declares an effect and itemizes nothing is read as. A signature that names an ambient
    // resource is external whether it writes it or only reads it (`ambientCarriesExternal`), so
    // the resource's own modes answer for that one.
    return signature.external && signature.ambient.empty();
}

namespace {

/// Whether one selector allows an access of this shape. `*` allows everything, `handle` every
/// handle, a name the resource (or handle type) of that name, and a property selector is a named
/// gap of this card. A selector without `var` allows reads only.
bool selectorAccepts(
    const resource::Selector &selector, bool write, ResourceClass cls, std::string_view name) {
    if (write && !selector.writable()) {
        return false;
    }
    switch (selector.kind()) {
    case resource::SelectorKind::Star:
        return true;
    case resource::SelectorKind::Handle:
        return cls == ResourceClass::Handle;
    case resource::SelectorKind::Name:
        return ((cls == ResourceClass::Ambient || cls == ResourceClass::Foreign ||
                 cls == ResourceClass::Unknown) &&
                name == selector.name()) ||
               (cls == ResourceClass::Handle && name == selector.name());
    case resource::SelectorKind::Properties:
        return false; // property selectors are a named gap of this card
    }
    return false;
}

/// `uses only [...]`: every access a call is known to make must fall under a selector. What comes
/// through a function parameter is the instantiation's and is checked there; its open (`anyOf`)
/// reading is not evidence of an overflow, so it is left for that check. A handle parameter is
/// known and is checked here, because its selector is part of what the position promises.
bool onlyAllows(const ResourceSignature &target, const ResourceSignature &source) {
    if (target.onlySelectors.empty()) {
        return false;
    }
    const auto allows = [&](bool write, ResourceClass cls, std::string_view name) {
        return onlyAllowsAccess(target, write, cls, name);
    };
    for (const auto &use : source.ambient) {
        // An `observed` access is passive (a write) or refused (a read): neither is a resource the
        // selectors have to cover.
        if (use.modifiers.observed) {
            continue;
        }
        if (!allows(writes(use.mode), ResourceClass::Ambient, use.name)) {
            return false;
        }
    }
    // `*` is every resource: the list has to leave every one of them in -- a writable `*` for a
    // write or a read-modify-write, a plain `*` for a read.
    if (source.anyResource.has_value() &&
        !allows(writes(*source.anyResource), ResourceClass::Unknown, {})) {
        return false;
    }
    for (const auto &use : source.params) {
        if (use.kind == ResourceSignature::ParamKind::Function) {
            // The callback is filled by an argument; what it touches is checked there, against
            // `pure` or `uses only`, not guessed here.
            continue;
        }
        if (use.cls == ResourceClass::Handle &&
            !allows(writes(use.mode), ResourceClass::Handle, use.name)) {
            return false;
        }
    }
    // An external effect with no ambient resource to explain it is an unknown write; it is only
    // allowed by a writable `*`. An open reading (`anyOf`) is left to instantiation. A signature
    // whose `*` is read alone explains its `external` with that read: no write of the unknown.
    if (source.external && source.ambient.empty() && source.anyOf.empty() &&
        !source.anyResource.has_value() && !allows(true, ResourceClass::Unknown, {})) {
        return false;
    }
    return true;
}

} // namespace

bool onlyAllowsAccess(
    const ResourceSignature &target, bool write, ResourceClass cls, std::string_view name) {
    return std::any_of(
        target.onlySelectors.begin(),
        target.onlySelectors.end(),
        [&](const resource::Selector &selector) {
            return selectorAccepts(selector, write, cls, name);
        });
}

bool coversAccess(AccessMode targetMode, AccessMode sourceMode) {
    // A promise is read as the two bits it makes -- does it read, does it write -- so a
    // read-modify-write or an atomic update at either side is one thing: a promise writing only
    // does not cover a source that reads, and a promise reading only does not cover a source that
    // writes. `uses var X` writes and `uses [X, var X]` both reads and writes (design principles
    // 3.3).
    const bool targetReads  = targetMode != AccessMode::Write;
    const bool targetWrites = writes(targetMode);
    const bool sourceReads  = sourceMode != AccessMode::Write;
    const bool sourceWrites = writes(sourceMode);
    return (!sourceReads || targetReads) && (!sourceWrites || targetWrites);
}

bool covers(const ResourceSignature &target, const ResourceSignature &source) {
    if (target.mode == ResourceSignature::Mode::Generic) {
        return true; // a signature that promises nothing asks for nothing
    }
    // A clause that names a type parameter promises nothing about it until the parameter is
    // substituted: a target carrying one asks for nothing, and a source carrying one is not
    // proved to fit anything (docs/reference/evaluation.cn.md 6.6: open while the parameter's
    // clause is open).
    if (!target.typeUses.empty()) {
        return true;
    }
    if (source.mode == ResourceSignature::Mode::Generic) {
        return false; // nothing is known about the source, so it is not proved to fit
    }
    if (!source.typeUses.empty()) {
        return false;
    }
    // `uses only [...]` is a restriction: every access the call is known to make must match a
    // selector. Unlike `pure` it also bounds reads; `observed` writes are not in the set and so
    // pass without a selector.
    if (target.onlySet) {
        return onlyAllows(target, source);
    }
    // A `pure` target promises no write, not an empty set (design principles 3.3: "效应就是写",
    // and "读什么都可以"): what a call reads is a dependency, not an effect, and a pure function's
    // reads are its hidden inputs. So the source is asked what it writes, and its reads -- of a
    // handle's box, of an external resource -- are not compared.
    if (target.pure()) {
        return !writesSomething(source);
    }
    // `read-modify-write` at the target allows either mode at the source: the source may read
    // less than it is allowed to. The other direction is not symmetric, which is why the mode is
    // compared with this helper rather than for equality.
    const auto coversMode = [](AccessMode targetMode, AccessMode sourceMode) {
        return coversAccess(targetMode, sourceMode);
    };
    // `*` at the target is every resource: it stands for the entry an access would have had to be
    // named by, with the same mode comparison. Every resource is named by `*` except a variable
    // cell: `var` is where a cell is declared, not a resource a clause names (design principles
    // 3.3), so a `var` parameter's use is passed the way a `uses` clause passes it, and the
    // capture of a variable stays the own effect of the closure that writes it.
    const auto starCovers = [&](AccessMode sourceMode) {
        return target.anyResource.has_value() && coversMode(*target.anyResource, sourceMode);
    };
    // `*` at the source is the source's own promise to reach every resource: only a target that
    // wrote `*` allows it, and only with a mode that leaves the source's access in.
    if (source.anyResource.has_value() &&
        !(target.anyResource.has_value() && coversMode(*target.anyResource, *source.anyResource))) {
        return false;
    }
    for (const auto &use : source.params) {
        if (use.kind == ResourceSignature::ParamKind::Function) {
            // An unfilled function slot is not judged at signature comparison; the value that
            // fills it is checked where it is passed (`pure`/`uses only`).
            continue;
        }
        const bool covered = std::any_of(
                                 target.params.begin(),
                                 target.params.end(),
                                 [&](const auto &t) {
                                     return t.kind == ResourceSignature::ParamKind::Value &&
                                            t.index == use.index && t.cls == use.cls &&
                                            t.name == use.name && coversMode(t.mode, use.mode);
                                 }) ||
                             (use.cls != ResourceClass::Variable && starCovers(use.mode));
        const bool any =
            std::any_of(target.anyOf.begin(), target.anyOf.end(), [&](const AnyUse &t) {
                return (t.cls == use.cls || t.cls == ResourceClass::Unknown) &&
                       coversMode(t.mode, use.mode);
            });
        if (!covered && !any) {
            return false;
        }
    }
    for (const auto &use : source.ambient) {
        const bool covered = std::any_of(
                                 target.ambient.begin(),
                                 target.ambient.end(),
                                 [&](const auto &t) {
                                     return t.name == use.name && coversMode(t.mode, use.mode);
                                 }) ||
                             starCovers(use.mode);
        if (!covered) {
            return false;
        }
    }
    for (uint8_t capture : source.captures) {
        if (std::find(target.captures.begin(), target.captures.end(), capture) ==
            target.captures.end()) {
            return false;
        }
    }
    for (const AnyUse &use : source.anyOf) {
        // A class the call may touch without naming a value: the target covers it with an entry of
        // that class (or of Unknown), carrying the access the source makes; `*` covers it the way
        // it covers a named access of the same mode.
        const bool covered =
            std::any_of(target.anyOf.begin(), target.anyOf.end(), [&](const AnyUse &t) {
                return (t.cls == use.cls || t.cls == ResourceClass::Unknown) &&
                       coversMode(t.mode, use.mode);
            });
        if (!covered && !starCovers(use.mode)) {
            return false;
        }
    }
    if (source.external && !target.external) {
        return false;
    }
    // Reading the spelling is not read here: it is a capability the check of a body's declaration
    // owns (Builder::checkInferredResources), where the clause the writer made is in hand.
    // Comparing it here would refuse every body written in place against a position whose type
    // promises `pure`, and a lambda has no clause to write the capability in (design
    // principles 7.9, 10.4).
    return true;
}

ResourceSignature both(const ResourceSignature &left, const ResourceSignature &right) {
    if (left.mode == ResourceSignature::Mode::Generic ||
        right.mode == ResourceSignature::Mode::Generic) {
        // Nothing is known of an open signature, so uniting it with anything still says nothing:
        // the answer stays open, and an open signature covers nothing a Concrete one asks for.
        return ResourceSignature{};
    }
    ResourceSignature united;
    united.mode     = ResourceSignature::Mode::Concrete;
    united.params   = left.params;
    united.ambient  = left.ambient;
    united.captures = left.captures;
    united.anyOf    = left.anyOf;
    for (const ResourceSignature::ParamUse &use : right.params) {
        auto found = std::find_if(united.params.begin(), united.params.end(), [&](const auto &own) {
            return own.index == use.index && own.kind == use.kind && own.cls == use.cls &&
                   own.name == use.name;
        });
        if (found == united.params.end()) {
            united.params.push_back(use);
        } else {
            found->mode = uniteAccess(found->mode, use.mode);
        }
    }
    for (const ResourceSignature::AmbientUse &use : right.ambient) {
        auto found =
            std::find_if(united.ambient.begin(), united.ambient.end(), [&](const auto &own) {
                return own.name == use.name;
            });
        if (found == united.ambient.end()) {
            united.ambient.push_back(use);
        } else {
            found->mode      = uniteAccess(found->mode, use.mode);
            found->modifiers = uniteModifiers(found->modifiers, use.modifiers);
        }
    }
    united.captures.insert(united.captures.end(), right.captures.begin(), right.captures.end());
    std::sort(united.captures.begin(), united.captures.end());
    united.captures.erase(
        std::unique(united.captures.begin(), united.captures.end()),
        united.captures.end());
    for (const AnyUse &use : right.anyOf) {
        auto found = std::find_if(united.anyOf.begin(), united.anyOf.end(), [&](const AnyUse &own) {
            return own.cls == use.cls;
        });
        if (found == united.anyOf.end()) {
            united.anyOf.push_back(use);
        } else {
            found->mode = uniteAccess(found->mode, use.mode);
        }
    }
    std::sort(united.anyOf.begin(), united.anyOf.end(), [](const AnyUse &a, const AnyUse &b) {
        return static_cast<uint8_t>(a.cls) < static_cast<uint8_t>(b.cls);
    });
    // `*` is one entry in each half: the call writes every resource when either half says so, and
    // the wider of the two modes is the one both allow.
    if (left.anyResource.has_value() || right.anyResource.has_value()) {
        if (left.anyResource.has_value() && right.anyResource.has_value()) {
            united.anyResource = uniteAccess(*left.anyResource, *right.anyResource);
        } else {
            united.anyResource =
                left.anyResource.has_value() ? left.anyResource : right.anyResource;
        }
    }
    // The order of `ResourceSignature::params` and its ambient list is part of the signature's
    // identity (what a type's intern key and its mangled form read), so the united signature keeps
    // the one order both halves have.
    std::sort(united.params.begin(), united.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.kind != b.kind) {
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    std::sort(united.ambient.begin(), united.ambient.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    united.external = left.external || right.external;
    united.spelling = left.spelling || right.spelling;
    if (left.onlySet || right.onlySet) {
        united.onlySet = true;
        if (left.onlySet && right.onlySet) {
            // Both halves constrain the call: an access has to satisfy each list, so a selector
            // survives only when both lists contain it.
            for (const resource::Selector &selector : left.onlySelectors) {
                if (std::find(right.onlySelectors.begin(), right.onlySelectors.end(), selector) !=
                    right.onlySelectors.end()) {
                    united.onlySelectors.push_back(selector);
                }
            }
        } else {
            united.onlySelectors = left.onlySet ? left.onlySelectors : right.onlySelectors;
        }
    }
    // A clause that names a type parameter (`uses F`) stays open through the union: the entry is
    // kept so the substitution that binds the parameter can still resolve it, and a half that
    // named a different parameter brings its own. An open half above has already answered the
    // union, so no entry survives a signature that is Generic.
    united.typeUses = left.typeUses;
    for (const ResourceSignature::TypeUse &use : right.typeUses) {
        const auto found =
            std::find_if(united.typeUses.begin(), united.typeUses.end(), [&](const auto &own) {
                return own.name == use.name;
            });
        if (found == united.typeUses.end()) {
            united.typeUses.push_back(use);
        } else {
            found->failed = found->failed || use.failed;
        }
    }
    std::sort(united.typeUses.begin(), united.typeUses.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    return united;
}

bool reachesOutside(ResourceClass cls) {
    switch (cls) {
    case ResourceClass::Variable:
    case ResourceClass::Object:
    case ResourceClass::Handle:
        return false;
    case ResourceClass::Ambient:
    case ResourceClass::Foreign:
    case ResourceClass::Unknown:
        break;
    }
    return true;
}

bool declaresOutside(const ResourceSpec &spec) {
    if (spec.externalEffect) {
        return true;
    }
    // An observed access is the debug channel the observation writes; it says nothing about the
    // program reaching outside, and the semantic layer is nothing (design principles 3.1;
    // docs/design/evaluation/resources.cn.md 3), so it is not an outside declaration.
    return std::any_of(
        spec.accesses.begin(),
        spec.accesses.end(),
        [](const ResourceAccess &access) {
            return !access.modifiers.observed && reachesOutside(access.resource.cls);
        });
}

bool writesForTheRegion(const ResourceSignature &signature) {
    // A declared external effect that itemizes nothing is the write an undeclared operator is read
    // as, and it is a write the region owes: the operator says it reaches outside the program and
    // says nothing about where, so there is no access to place. A write the region does not owe is
    // a write a pass may drop, and an effect that can be dropped is not an effect -- `foreach` on a
    // callback that prints is the case that makes this visible (its result is the null slot, so
    // nothing else keeps the call alive).
    if (signature.external && signature.params.empty() && signature.ambient.empty() &&
        signature.anyOf.empty() && !signature.anyResource.has_value()) {
        return true;
    }
    // `*` names every resource, the console and the file system among them: a write of every one
    // is a write the region owes. A read of every one is none.
    if (signature.anyResource.has_value() && writes(*signature.anyResource)) {
        return true;
    }
    // A write that reaches state outside the program, and a write of a handle: the two questions
    // design principles 3.1 asks of a region's roots. The classes come from `reachesOutside`,
    // which is also what `OperatorSemantics::external` reads, so "outside the program" is one
    // class test for the effect and for the write.
    for (const ResourceSignature::ParamUse &use : signature.params) {
        if (writes(use.mode) && (reachesOutside(use.cls) || use.cls == ResourceClass::Handle)) {
            return true;
        }
    }
    for (const ResourceSignature::AmbientUse &use : signature.ambient) {
        // An ambient resource is state the program does not own, by definition: writing one is a
        // write outside the program whatever its name (`console`, `fs`, a module's own state).
        if (writes(use.mode)) {
            return true;
        }
    }
    for (const AnyUse &use : signature.anyOf) {
        // A write through a class the walk could not name, to a class outside the program: it is
        // a write the region owes. A read of any one of the class leaves nothing to wait on.
        if (writes(use.mode) && reachesOutside(use.cls)) {
            return true;
        }
    }
    return false;
}

std::string resourceDisplayName(std::string_view key) {
    const size_t colon = key.find(':');
    if (colon == std::string_view::npos || (colon + 1 < key.size() && key[colon + 1] == ':')) {
        return std::string(key);
    }
    return std::string(key.substr(0, colon)) + "::" + std::string(key.substr(colon + 1));
}

std::span<const std::string_view> standardResourceNames() {
    // Design principles 3.3: the state the language gives every program, with the names a
    // declaration uses for it. The console is one resource whose three channels (standard output,
    // standard error, standard input) reach the same person; the heap is the process-wide memory
    // the data-block counters read and a collection writes; `rng`, `tensor:generator` and the
    // other module resources are declared by their modules, not here.
    static constexpr std::array<std::string_view, 5> names{"console", "clock", "env", "fs", "heap"};
    return names;
}

bool isStandardResource(std::string_view name) {
    const std::span<const std::string_view> names = standardResourceNames();
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool isHandleType(const type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    // A handle type is a reference type: `type X& = T` (state in the program) or `type X&`
    // (state outside it), whose values are references and one resource per value (design
    // principles 3.3, 3.5). The reference type answers whether it is a handle and what the
    // handle is named.
    return type->isOtherType() && static_cast<const type::OtherType *>(type)->isResourceHandle();
}

std::string handleResourceName(const type::Type *type) {
    if (!isHandleType(type)) {
        return {};
    }
    return static_cast<const type::OtherType *>(type)->resourceHandleName();
}

namespace {

/// Whether a value of `type` carries an identity -- a reference, a handle, an object, a stream, a
/// function value -- or is a value without one: a scalar, a bool, a string, or a tuple/struct made
/// of those alone (`ResultAlias::Kind::Fresh`). Visited types are remembered so a type that
/// reaches itself ends there.
bool typeCarriesIdentity(const type::Type *type, std::unordered_set<const type::Type *> &seen) {
    if (type == nullptr || !seen.insert(type).second) {
        return false;
    }
    if (isHandleType(type)) {
        return true;
    }
    switch (type->code()) {
    case type::TypeCode::String:
    case type::TypeCode::Bool:
    case type::TypeCode::Complex64:
    case type::TypeCode::Complex128:
    case type::TypeCode::BFloat16:
    case type::TypeCode::Float16:
        return false;
    case type::TypeCode::Tuple: {
        const auto *tuple = static_cast<const type::TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (typeCarriesIdentity(tuple->typeAt(i), seen)) {
                return true;
            }
        }
        return false;
    }
    case type::TypeCode::Struct: {
        const auto *record = static_cast<const type::StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (typeCarriesIdentity(record->typeAt(i), seen)) {
                return true;
            }
        }
        return false;
    }
    default:
        break;
    }
    if (type->isPrimitive()) {
        // The numeric scalars (`int`, the narrow integers, the floats): values without identity.
        return false;
    }
    return true;
}

} // namespace

ResultAlias resultAliasOfBody(const type::Type *returnType, ResultAlias measured) {
    // A body that returns no value (`void`, `never`) has no result to place: `Fresh` would name a
    // value that does not exist, and `GraphFootprint::result` reads `Unknown` where there is no
    // return value. A `nullptr` type is a graph whose owner stated no type at all.
    if (returnType == nullptr || returnType->code() == type::TypeCode::Void ||
        returnType->code() == type::TypeCode::Never) {
        return measured;
    }
    std::unordered_set<const type::Type *> seen;
    if (typeCarriesIdentity(returnType, seen)) {
        return measured;
    }
    return ResultAlias{.kind = ResultAlias::Kind::Fresh};
}

std::string toString(const ResourceSignature &signature, const SignatureText &text) {
    if (signature.mode == ResourceSignature::Mode::Generic) {
        return text.genericAsNothing ? "nothing about its resources" : std::string();
    }
    std::string out;
    if (text.spelling && signature.spelling) {
        out = "spelling";
    }
    if (signature.pure()) {
        return out.empty() ? std::string("pure") : out;
    }
    if (signature.onlySet) {
        // `uses only [...]` keeps the source form; the actual set it constrains is measured from
        // the body and is what a caller counts, so it is not printed in the type.
        out += out.empty() ? "uses only [" : " uses only [";
        for (size_t i = 0; i < signature.onlySelectors.size(); ++i) {
            out += (i > 0 ? ", " : "") + signature.onlySelectors[i].toString();
        }
        out += "]";
        return out;
    }
    out += out.empty() ? "uses " : " uses ";
    std::vector<std::string> entries;
    // An entry is named the way it is written (design principles 3.3): a resource the call writes
    // carries `var`, and one it only reads does not, so a reader of the signature can tell the
    // two promises apart. A parameter that carries more than one resource -- a `var` parameter is
    // read both as its cell and as what the cell holds -- would print as one entry twice, so the
    // entries of such a parameter print the class each of them names. A function slot is the
    // function parameter's own name (`uses f`), never `var`: its resources are its argument's.
    const auto repeated = [&](uint8_t index) {
        size_t count = 0;
        for (const auto &use : signature.params) {
            count += use.index == index ? 1 : 0;
        }
        return count > 1;
    };
    const auto add = [&](bool writes, const std::string &name) {
        entries.push_back(std::string(writes ? "var " : "") + name);
    };
    // A read and a write of one resource are two promises and print as two entries: `uses [c, var
    // c]` is the one access that both reads and writes (design principles 3.3). Printing a
    // read-modify-write as `var c` alone would say the call only writes, which is the promise
    // `covers` now refuses a read against.
    const auto addMode = [&](AccessMode mode, const std::string &name) {
        if (mode != AccessMode::Write) {
            add(false, name);
        }
        if (writes(mode)) {
            add(true, name);
        }
    };
    for (const auto &use : signature.params) {
        if (use.cls == ResourceClass::Variable) {
            // A `var` parameter hands back the value it was given, and that is a value moving, not
            // a resource the call touches: `var` is not a resource (design principles 3.3), and a
            // signature lists no cell of a parameter's own. The entry stays in the signature the
            // check reads -- a body's reach has to be covered -- but it is not printed.
            continue;
        }
        const bool function = use.kind == ResourceSignature::ParamKind::Function;
        std::string name;
        if (use.index < text.argNames.size() && !text.argNames[use.index].empty()) {
            name = std::string(text.argNames[use.index]);
        } else {
            name = std::format("#{}", use.index);
        }
        if (!function && repeated(use.index)) {
            name += std::format(" {}", resourceClassName(use.cls));
            if (!use.name.empty()) {
                name += " " + resourceDisplayName(use.name);
            }
        }
        if (function) {
            add(false, name);
        } else {
            addMode(use.mode, name);
        }
    }
    for (const auto &use : signature.ambient) {
        addMode(use.mode, resourceDisplayName(use.name));
    }
    // A type parameter the clause names (`uses F`) prints as the name it wrote, never as a write:
    // its resources are those of the function type the parameter stands for, and those are read
    // where the parameter is substituted.
    for (const auto &use : signature.typeUses) {
        add(false, use.name);
    }
    // `*` is every resource, and the two promises are written as two entries: `uses *` reads every
    // resource, `uses var *` writes every one, and a call that does both lists both
    // (docs/reference/evaluation.cn.md 6.6).
    if (signature.anyResource.has_value()) {
        addMode(*signature.anyResource, "*");
    }
    for (const AnyUse &use : signature.anyOf) {
        addMode(use.mode, std::format("any {}", resourceClassName(use.cls)));
    }
    if (text.external && signature.external) {
        add(false, "external");
    }
    for (uint8_t capture : signature.captures) {
        add(false, std::format("capture {}", capture));
    }
    out += usesList(entries);
    return out;
}

std::string toString(const ResourceSignature &signature) {
    return toString(signature, SignatureText{});
}

std::string usesList(std::span<const std::string> entries) {
    if (entries.empty()) {
        return {};
    }
    if (entries.size() == 1) {
        return entries.front();
    }
    std::string out = "[";
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += entries[i];
    }
    out += "]";
    return out;
}

} // namespace camel::core::sem
