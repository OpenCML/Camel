// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Binding a call's arguments before overload selection: names to positions, and declarations'
 * defaults after the candidate is known.
 *
 * The graph builder's bindArguments and bindNamedArgumentsToDeclarations stay the authority for
 * the program's behavior. This file mirrors the same rules for the records the type checker writes:
 * a set of several readable declarations resolves names across the set and fills no ordinary
 * default; one declaration resolves names against its signature and fills ordinary defaults; a
 * `with` gap is allowed only where a declaration has a default. A rule this stage cannot place is
 * left undecided here, never diagnosed: the builder's own report is not changed.
 */

#include "overload_binding.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/type/composite/func.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace camel::compile::typecheck {

using camel::core::type::FunctionType;

namespace {

bool anyName(const std::vector<ArgView> &args) {
    return std::any_of(args.begin(), args.end(), [](const ArgView &arg) {
        return arg.name.has_value();
    });
}

bool positionalAfterNamed(const std::vector<ArgView> &args) {
    bool named = false;
    for (const ArgView &arg : args) {
        if (arg.name.has_value()) {
            named = true;
        } else if (named) {
            return true;
        }
    }
    return false;
}

const std::vector<gct::Tree::ParameterDefault> &
defaultList(const Candidate &candidate, bool isWith) {
    static const std::vector<gct::Tree::ParameterDefault> empty;
    if (candidate.defaults == nullptr) {
        return empty;
    }
    return isWith ? candidate.defaults->with : candidate.defaults->norm;
}

const gct::Tree::ParameterDefault *
defaultAt(const Candidate &candidate, bool isWith, std::size_t position) {
    const auto &list = defaultList(candidate, isWith);
    if (position >= list.size() || list[position].expr == nullptr) {
        return nullptr;
    }
    return &list[position];
}

// The name a declaration marks at `position`, and whether that position is a rest pack (which a
// name cannot mark: the builder's readable set pointer leaves rest signatures unreadable).
struct NamedPosition {
    std::optional<std::size_t> position;
    bool ambiguous = false;
};

NamedPosition positionOfName(const Candidate &candidate, bool isWith, const std::string &name) {
    NamedPosition out;
    const FunctionType *signature = candidate.signature;
    if (signature == nullptr || !signature->hasArgNames()) {
        return out;
    }
    const std::size_t base  = isWith ? 0 : signature->withTypesCount();
    const std::size_t count = isWith ? signature->withTypesCount() : signature->normTypesCount();
    const bool pack         = isWith ? signature->hasWithRest() : signature->hasRest();
    const std::size_t limit = pack && count > 0 ? count - 1 : count;
    for (std::size_t p = 0; p < limit; ++p) {
        if (std::string(signature->argNameAt(base + p)) != name) {
            continue;
        }
        if (out.position.has_value() && *out.position != p) {
            out.ambiguous = true;
            return out;
        }
        out.position = p;
    }
    return out;
}

// The name every declaration that has this position gives it; null when they disagree or none has
// the position. This is the builder's `agreedName`; a gap in a named `with` argument list may be
// left only at a position that has such a name and a default in some declaration.
std::optional<std::string>
agreedNameAt(const std::vector<Candidate> &candidates, bool isWith, std::size_t position) {
    std::optional<std::string> agreed;
    for (const Candidate &candidate : candidates) {
        const FunctionType *signature = candidate.signature;
        if (signature == nullptr || !signature->hasArgNames()) {
            continue;
        }
        const std::size_t base = isWith ? 0 : signature->withTypesCount();
        const std::size_t count =
            isWith ? signature->withTypesCount() : signature->normTypesCount();
        if (position >= count) {
            continue;
        }
        const std::string name(signature->argNameAt(base + position));
        if (name.empty()) {
            continue;
        }
        if (!agreed.has_value()) {
            agreed = name;
        } else if (*agreed != name) {
            return std::nullopt;
        }
    }
    return agreed;
}

bool anyDefaultAt(const std::vector<Candidate> &candidates, bool isWith, std::size_t position) {
    for (const Candidate &candidate : candidates) {
        const FunctionType *signature = candidate.signature;
        if (signature == nullptr) {
            continue;
        }
        const std::size_t count =
            isWith ? signature->withTypesCount() : signature->normTypesCount();
        if (position >= count) {
            continue;
        }
        if (defaultAt(candidate, isWith, position) != nullptr) {
            return true;
        }
    }
    return false;
}

ArgView defaultArgument(
    const Candidate &candidate, bool isWith, std::size_t position,
    const gct::Tree::ParameterDefault &value) {
    const FunctionType *signature = candidate.signature;
    ArgView arg;
    arg.node = value.expr;
    arg.type = signature != nullptr
                   ? (isWith ? signature->withTypeAt(position) : signature->normTypeAt(position))
                   : nullptr;
    arg.literalData = value.expr != nullptr && value.expr->type() == gct::NodeKind::DATA;
    arg.value.known = arg.literalData;
    arg.value.data  = arg.literalData ? value.expr : nullptr;
    arg.value.value = arg.literalData ? value.expr->data() : nullptr;
    arg.missing     = false;
    arg.left        = false;
    arg.fromDefault = true;
    return arg;
}

struct ListBinding {
    std::vector<BindingPlan::Slot> slots;
    bool named      = false;
    bool setPath    = false;
    bool unresolved = false;
};

ListBinding bindList(
    const std::vector<ArgView> &args, bool isWith, const std::vector<Candidate> &candidates,
    bool readableSet) {
    ListBinding out;
    out.named = anyName(args);
    if (!out.named) {
        out.slots.resize(args.size());
        for (std::size_t i = 0; i < args.size(); ++i) {
            out.slots[i].source = static_cast<int>(i);
        }
        return out;
    }
    if (positionalAfterNamed(args)) {
        out.unresolved = true;
        return out;
    }
    if (candidates.empty()) {
        out.unresolved = true;
        return out;
    }
    if (candidates.size() >= 2) {
        // A named call of several declarations reads the set path only when every declaration
        // names every parameter; a rest signature or a decorated declaration is not readable, and
        // the builder refuses the name rather than guessing a position.
        if (!readableSet) {
            out.unresolved = true;
            return out;
        }
        out.setPath = true;
        std::vector<std::optional<std::size_t>> position(args.size());
        std::size_t slots = args.size();
        for (std::size_t at = 0; at < args.size(); ++at) {
            if (!args[at].name.has_value()) {
                position[at] = at;
                continue;
            }
            NamedPosition found;
            for (const Candidate &candidate : candidates) {
                const NamedPosition one = positionOfName(candidate, isWith, *args[at].name);
                if (one.ambiguous) {
                    out.unresolved = true;
                    return out;
                }
                if (!one.position.has_value()) {
                    continue;
                }
                if (found.position.has_value() && *found.position != *one.position) {
                    out.unresolved = true;
                    return out;
                }
                found.position = one.position;
            }
            if (!found.position.has_value()) {
                out.unresolved = true;
                return out;
            }
            const std::optional<std::string> agreed =
                agreedNameAt(candidates, isWith, *found.position);
            if (!agreed.has_value() || *agreed != *args[at].name) {
                out.unresolved = true;
                return out;
            }
            position[at] = *found.position;
            slots        = std::max(slots, *found.position + 1);
        }
        out.slots.assign(slots, BindingPlan::Slot{});
        for (std::size_t at = 0; at < args.size(); ++at) {
            if (!position[at].has_value()) {
                continue;
            }
            BindingPlan::Slot &slot = out.slots[*position[at]];
            if (slot.source >= 0) {
                out.unresolved = true;
                return out;
            }
            slot.source = static_cast<int>(at);
        }
        for (std::size_t p = 0; p < slots; ++p) {
            if (out.slots[p].source >= 0) {
                continue;
            }
            if (!isWith) {
                // An ordinary position omitted from a named call of a set has no default that
                // belongs to one declaration; the builder reports it.
                out.unresolved = true;
                return out;
            }
            if (!agreedNameAt(candidates, true, p).has_value()) {
                out.unresolved = true;
                return out;
            }
            if (!anyDefaultAt(candidates, true, p)) {
                out.unresolved = true;
                return out;
            }
        }
        return out;
    }

    // One declaration: read its signature (the builder's signature path). A name that is not one
    // of its parameters, or a name for a rest pack, cannot be placed.
    const Candidate &candidate    = candidates.front();
    const FunctionType *signature = candidate.signature;
    if (signature == nullptr) {
        out.unresolved = true;
        return out;
    }
    if (!isWith && signature->hasRest()) {
        // Ordinary rest calls bind by position; a name is not a pack position.
        out.unresolved = true;
        return out;
    }
    std::vector<std::optional<std::size_t>> position(args.size());
    std::size_t slots = args.size();
    for (std::size_t at = 0; at < args.size(); ++at) {
        if (!args[at].name.has_value()) {
            position[at] = at;
            continue;
        }
        const NamedPosition found = positionOfName(candidate, isWith, *args[at].name);
        if (found.ambiguous || !found.position.has_value()) {
            out.unresolved = true;
            return out;
        }
        position[at] = *found.position;
        slots        = std::max(slots, *found.position + 1);
    }
    out.slots.assign(slots, BindingPlan::Slot{});
    for (std::size_t at = 0; at < args.size(); ++at) {
        if (!position[at].has_value()) {
            continue;
        }
        BindingPlan::Slot &slot = out.slots[*position[at]];
        if (slot.source >= 0) {
            out.unresolved = true;
            return out;
        }
        slot.source = static_cast<int>(at);
    }
    return out;
}

} // namespace

bool signatureNamesReadable(const FunctionType *signature) {
    if (signature == nullptr || signature->hasRest() || !signature->hasArgNames()) {
        return false;
    }
    if (signature->hasWithRest() && signature->withTypesCount() == 0) {
        return false;
    }
    const std::size_t parameters = signature->withTypesCount() + signature->normTypesCount();
    for (std::size_t i = 0; i < parameters; ++i) {
        if (signature->argNameAt(i).empty()) {
            return false;
        }
    }
    return true;
}

BindingPlan planBinding(const UseSite &site, const std::vector<Candidate> &candidates) {
    BindingPlan plan;
    plan.applies = site.kind == UseSiteKind::Call || site.kind == UseSiteKind::Operator;
    if (!plan.applies) {
        return plan;
    }
    plan.named       = anyName(site.withArgs) || anyName(site.normArgs);
    bool readableSet = true;
    for (const Candidate &candidate : candidates) {
        if (candidate.decorated || !signatureNamesReadable(candidate.signature)) {
            readableSet = false;
            break;
        }
    }
    ListBinding with      = bindList(site.withArgs, true, candidates, readableSet);
    ListBinding norm      = bindList(site.normArgs, false, candidates, readableSet);
    plan.unresolved       = with.unresolved || norm.unresolved;
    plan.setPath          = with.setPath || norm.setPath;
    plan.withSlots        = std::move(with.slots);
    plan.normSlots        = std::move(norm.slots);
    plan.ordinaryDefaults = candidates.size() <= 1;
    for (const Candidate &candidate : candidates) {
        if (candidate.signature != nullptr &&
            (candidate.signature->hasRest() || candidate.signature->hasWithRest())) {
            plan.hasRest = true;
            break;
        }
    }
    if (!plan.unresolved) {
        // The counters describe a binding that could be planned. Probing the candidates here
        // records whether completion actually takes a default; the fit does the same completion
        // again with the stage's own argument types.
        for (const Candidate &candidate : candidates) {
            BoundArguments probe;
            completeForCandidate(plan, site, candidate, probe);
            plan.hadOrdinaryDefaultFill =
                plan.hadOrdinaryDefaultFill || probe.filledOrdinaryDefault;
            plan.hadWithDefaultFill = plan.hadWithDefaultFill || probe.filledWithDefault;
        }
    }
    return plan;
}

bool completeForCandidate(
    const BindingPlan &plan, const UseSite &site, const Candidate &candidate, BoundArguments &out) {
    out = BoundArguments{};
    if (!plan.applies || plan.unresolved || candidate.signature == nullptr) {
        return false;
    }
    const FunctionType *signature = candidate.signature;
    if (!signature->hasExitType()) {
        return false;
    }
    const bool withPack         = signature->hasWithRest();
    const bool hasRest          = signature->hasRest();
    const std::size_t withCount = signature->withTypesCount();
    const std::size_t normCount = signature->normTypesCount();
    if (withPack && withCount == 0) {
        return false;
    }
    if (hasRest && normCount == 0) {
        return false;
    }
    // The rest pack (`..xs: ..A` or `with ..ws: ..A`) is not a fixed parameter: the fixed counts
    // and the pack positions follow builder_rest's inlineRestCall.
    const std::size_t fixedWith     = withPack ? withCount - 1 : withCount;
    const std::size_t fixedNorm     = withPack ? normCount : (hasRest ? normCount - 1 : normCount);
    const std::size_t fixedOrdinary = fixedNorm;
    const bool constasOnly          = hasRest || withPack;

    const auto copyWritten = [](const ArgView &arg, ArgView &copy) {
        copy = arg;
        copy.name.reset();
        copy.missing = false;
        copy.left    = false;
    };

    // Ordinary fixed positions. A default fills a gap or a missing tail only on the signature
    // path; a rest call fills only a constas default here.
    for (std::size_t p = 0; p < fixedOrdinary; ++p) {
        bool written = false;
        if (p < plan.normSlots.size() && plan.normSlots[p].source >= 0) {
            const std::size_t source = static_cast<std::size_t>(plan.normSlots[p].source);
            if (source < site.normArgs.size()) {
                const ArgView &arg = site.normArgs[source];
                if (!arg.left && !arg.missing) {
                    ArgView copy;
                    copyWritten(arg, copy);
                    out.normArgs.push_back(std::move(copy));
                    written = true;
                }
            }
        }
        if (written) {
            continue;
        }
        const gct::Tree::ParameterDefault *def = defaultAt(candidate, false, p);
        const bool allowed =
            def != nullptr && (constasOnly ? signature->normIsConstasAt(p) : plan.ordinaryDefaults);
        if (!allowed) {
            return false;
        }
        out.normArgs.push_back(defaultArgument(candidate, false, p, *def));
        out.filledOrdinaryDefault = true;
    }

    // Ordinary pack arguments beyond the fixed positions. A named argument cannot fill a pack;
    // a pack position with no written argument is not a position at all.
    for (std::size_t p = fixedNorm; p < plan.normSlots.size(); ++p) {
        if (plan.normSlots[p].source < 0) {
            return false;
        }
        if (withPack && hasRest) {
            // A `with` pack takes the variable tail; there are no ordinary pack arguments.
            return false;
        }
        if (!hasRest || withPack) {
            return false;
        }
        const std::size_t source = static_cast<std::size_t>(plan.normSlots[p].source);
        if (source >= site.normArgs.size()) {
            return false;
        }
        const ArgView &arg = site.normArgs[source];
        if (arg.name.has_value() || arg.left || arg.missing) {
            return false;
        }
        ArgView copy;
        copyWritten(arg, copy);
        out.normArgs.push_back(std::move(copy));
    }

    // `with` fixed positions: a gap is a default of this candidate or no fit.
    for (std::size_t p = 0; p < fixedWith; ++p) {
        bool written = false;
        if (p < plan.withSlots.size() && plan.withSlots[p].source >= 0) {
            const std::size_t source = static_cast<std::size_t>(plan.withSlots[p].source);
            if (source < site.withArgs.size()) {
                const ArgView &arg = site.withArgs[source];
                if (!arg.left && !arg.missing) {
                    ArgView copy;
                    copyWritten(arg, copy);
                    out.withArgs.push_back(std::move(copy));
                    written = true;
                }
            }
        }
        if (written) {
            continue;
        }
        const gct::Tree::ParameterDefault *def = defaultAt(candidate, true, p);
        if (def == nullptr) {
            return false;
        }
        out.withArgs.push_back(defaultArgument(candidate, true, p, *def));
        out.filledWithDefault = true;
    }

    // `with` pack arguments beyond the fixed positions.
    for (std::size_t p = fixedWith; p < plan.withSlots.size(); ++p) {
        if (plan.withSlots[p].source < 0 || !withPack) {
            return false;
        }
        const std::size_t source = static_cast<std::size_t>(plan.withSlots[p].source);
        if (source >= site.withArgs.size()) {
            return false;
        }
        const ArgView &arg = site.withArgs[source];
        if (arg.name.has_value() || arg.left || arg.missing) {
            return false;
        }
        ArgView copy;
        copyWritten(arg, copy);
        out.withArgs.push_back(std::move(copy));
    }
    return true;
}

} // namespace camel::compile::typecheck