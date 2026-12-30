// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The checker's readings of a call's written arguments at their parameter positions: which
 * candidates state a call's positions and which signature states them, the slot a written name
 * fills, the declared type a slot's position states, the signature deferred argument lambdas take
 * their position from, and the arguments standing at `var` positions. They hold no checker state.
 */

#pragma once

#include "overload.h"
#include "overload_binding.h"

#include "camel/compile/gct/node.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/typevar.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::FunctionType;
using camel::core::type::Type;

/// The slot a written argument name fills in its list (`with` or ordinary), where the signature
/// names its parameters; none when the name is not a parameter of that list.
inline std::optional<std::size_t>
namedArgumentSlot(const FunctionType &signature, const std::string &name, bool with) {
    if (!signature.hasArgNames()) {
        return std::nullopt;
    }
    const std::size_t count = with ? signature.withTypesCount() : signature.normTypesCount();
    const std::size_t base  = with ? 0 : signature.withTypesCount();
    for (std::size_t i = 0; i < count; ++i) {
        if (base + i < signature.argNamesCount() && name == signature.argNameAt(base + i)) {
            return i;
        }
    }
    return std::nullopt;
}

/// The type a signature's parameter at a written argument slot declares. A rest (or `with` pack)
/// parameter states no position for the arguments past the fixed ones; a trailing `constas`
/// parameter of an ordinary list states its declared type at its own slot.
inline Type *argumentPositionAt(const FunctionType &signature, std::size_t slot, bool with) {
    const std::size_t count = with ? signature.withTypesCount() : signature.normTypesCount();
    const bool packed       = with ? signature.hasWithRest() : signature.hasRest();
    if (packed) {
        const std::size_t fixed =
            count > 0 ? count - 1 - (with ? 0 : signature.normConstasCount()) : 0;
        if (slot < fixed) {
            return with ? signature.withTypeAt(slot) : signature.normTypeAt(slot);
        }
        if (!with && slot < count && signature.normIsConstasAt(slot)) {
            return signature.normTypeAt(slot);
        }
        return nullptr;
    }
    return slot < count ? (with ? signature.withTypeAt(slot) : signature.normTypeAt(slot))
                        : nullptr;
}

/// What states a call's argument positions: the candidates whose parameters the position is held
/// to, and whether the positions come from the callee value's function type instead of declared
/// candidates.
struct ArgumentPositionSource {
    std::vector<const Candidate *> holders;
    /// The chosen candidate's call, or the one declaration a refused call fills its positions from.
    bool chosen = false;
    /// The positions are recorded only to fill a declaration's defaults or state its refusal.
    bool fillsOnly = false;
    /// The positions are read from the callee value's function type rather than from candidates.
    bool valueStated = false;
};

/// The candidates whose parameters state a call's argument positions: the chosen candidate of a
/// call, the one declaration whose refused call fills its positions, or every candidate the choice
/// still waits on (an operator site's too). A call through a value or a computed function has none
/// and states its positions by the value's function type.
inline ArgumentPositionSource
argumentPositionSource(const UseSite &site, const Resolution &resolution) {
    ArgumentPositionSource out;
    out.chosen           = resolution.status == Resolution::Status::Selected;
    const bool call      = site.kind == UseSiteKind::Call;
    const bool refused   = !out.chosen && resolution.status == Resolution::Status::NoMatch && call;
    const bool fillOnly  = refused && resolution.candidates.size() == 1;
    const bool valueFill = refused && resolution.candidates.empty();
    if (out.chosen) {
        if (!call) {
            return out;
        }
        if (const Candidate *candidate = resolution.selectedCandidate(); candidate != nullptr) {
            out.holders.push_back(candidate);
        }
        return out;
    }
    if (fillOnly) {
        out.holders.push_back(&resolution.candidates.front());
        out.fillsOnly = true;
        return out;
    }
    if (valueFill) {
        out.fillsOnly   = true;
        out.valueStated = true;
        return out;
    }
    if (resolution.status == Resolution::Status::Undecided &&
        (call || site.kind == UseSiteKind::Operator)) {
        if (!resolution.undecided.empty()) {
            for (const std::size_t index : resolution.undecided) {
                if (index < resolution.candidates.size()) {
                    out.holders.push_back(&resolution.candidates[index]);
                }
            }
        } else {
            // A choice the resolver left to a later stage as a whole (`undecidedResolution`):
            // every candidate it gathered is one the choice waits on.
            for (const Candidate &candidate : resolution.candidates) {
                out.holders.push_back(&candidate);
            }
        }
        if (out.holders.empty()) {
            out.valueStated = true;
        }
    }
    return out;
}

/// Whether a candidate's written parameters state a position at all. The chosen candidate (and the
/// one declaration a refused call fills its positions from) must be a plain program function or
/// generic; a candidate the choice still waits on is a written declaration of any form (a native
/// operator rule's `with` clause includes).
inline bool candidateStatesPosition(const Candidate &candidate, bool strict) {
    if (candidate.signature == nullptr || candidate.restParams || candidate.withRest) {
        return false;
    }
    if (strict) {
        return !candidate.native && !candidate.decorated &&
               (candidate.form == Candidate::Form::CamelFunction ||
                candidate.form == Candidate::Form::CamelGeneric);
    }
    return true;
}

/// The signature whose parameters state positions for these holders, or null when they state none:
/// the first holder's, with every holder's a written declaration with no rest pack, and while the
/// choice waits the same parameter counts.
inline const FunctionType *argumentPositionHead(
    const std::vector<const Candidate *> &holders, const Resolution &resolution, bool chosen,
    bool strict) {
    if (holders.empty()) {
        return nullptr;
    }
    const auto signatureOf = [&](const Candidate *candidate) {
        return chosen ? resolution.positionSignature(*candidate) : candidate->signature;
    };
    const FunctionType *head = signatureOf(holders.front());
    if (head == nullptr || head->hasRest() || head->hasWithRest()) {
        return nullptr;
    }
    for (const Candidate *candidate : holders) {
        const FunctionType *signature = signatureOf(candidate);
        if (!candidateStatesPosition(*candidate, strict) || signature == nullptr ||
            signature->hasRest() || signature->hasWithRest()) {
            return nullptr;
        }
        if (!chosen && (signature->withTypesCount() != head->withTypesCount() ||
                        signature->normTypesCount() != head->normTypesCount())) {
            return nullptr;
        }
    }
    return head;
}

/// The type a slot's position states for every holder: the head's declared type at the slot, not
/// a type variable, equal to each other holder's type at the slot. Null when the slot states none,
/// so the argument's position is not recorded.
inline Type *agreedArgumentPosition(
    const std::vector<const Candidate *> &holders, const FunctionType *head,
    const Resolution &resolution, bool chosen, bool with, std::size_t slot) {
    if (head == nullptr) {
        return nullptr;
    }
    const auto signatureOf = [&](const Candidate *candidate) {
        return chosen ? resolution.positionSignature(*candidate) : candidate->signature;
    };
    Type *position = with ? head->withTypeAt(slot) : head->normTypeAt(slot);
    if (position == nullptr || camel::core::type::containsTypeVar(position)) {
        return nullptr;
    }
    for (std::size_t i = 1; i < holders.size(); ++i) {
        const FunctionType *signature = signatureOf(holders[i]);
        Type *other = with ? signature->withTypeAt(slot) : signature->normTypeAt(slot);
        if (other == nullptr || !other->equals(position)) {
            return nullptr;
        }
    }
    return position;
}

/// The signature a call's deferred argument lambdas take their position from, and whether the
/// choice still waits on a later stage (its signature is the one the fit settled, not one the
/// builder's choice will make). Null when no candidate states one.
struct DeferredPosition {
    const FunctionType *signature = nullptr;
    bool fromWaiting              = false;
};

inline DeferredPosition deferredArgumentPosition(const Resolution &resolution) {
    DeferredPosition out;
    if (resolution.status == Resolution::Status::Selected) {
        const Candidate *candidate = resolution.selectedCandidate();
        if (candidate != nullptr && candidate->signature != nullptr && !candidate->decorated) {
            out.signature = resolution.positionSignature(*candidate);
        }
        return out;
    }
    if (resolution.status != Resolution::Status::Undecided) {
        return out;
    }
    // The call is still waiting on a type this stage does not have (a name whose recorded type
    // is missing, an argument the fit cannot settle). The builder still chooses the declaration;
    // where the waiting candidates leave one program declaration, or agree on the signature, its
    // parameters are the position the lambda arguments take.
    const Candidate *chosen             = nullptr;
    const FunctionType *chosenSignature = nullptr;
    const Candidate *own                = nullptr;
    const FunctionType *ownSignature    = nullptr;
    std::size_t ownCount                = 0;
    bool agree                          = true;
    for (std::size_t entry = 0; entry < resolution.undecided.size(); ++entry) {
        const std::size_t index = resolution.undecided[entry];
        if (index >= resolution.candidates.size()) {
            continue;
        }
        const Candidate &candidate = resolution.candidates[index];
        if (candidate.signature == nullptr || candidate.decorated) {
            continue;
        }
        const FunctionType *candidateSignature = resolution.positionSignature(candidate, entry);
        if (chosen == nullptr) {
            chosen          = &candidate;
            chosenSignature = candidateSignature;
        } else if (!chosenSignature->equals(const_cast<FunctionType *>(candidateSignature))) {
            agree = false;
        }
        if (candidate.node != nullptr) {
            own          = &candidate;
            ownSignature = candidateSignature;
            ++ownCount;
        }
    }
    if (chosen != nullptr && agree) {
        out.signature   = chosenSignature;
        out.fromWaiting = true;
    } else if (ownCount == 1 && own != nullptr) {
        // The candidates disagree: the module's own declaration is the one the builder's choice
        // reads, and its parameters state the position.
        out.signature   = ownSignature;
        out.fromWaiting = true;
    }
    return out;
}

/// Where each written `with` argument of the call is bound in the declaration: by the name
/// it writes, or the next free parameter when it writes none.
inline std::vector<int> withArgumentPositions(const UseSite &site, const FunctionType *declared) {
    std::vector<int> positions(site.withArgs.size(), -1);
    if (declared == nullptr) {
        return positions;
    }
    const std::size_t declaredWith = declared->withTypesCount();
    std::vector<bool> filled(declaredWith, false);
    std::size_t next = 0;
    for (std::size_t k = 0; k < site.withArgs.size(); ++k) {
        int at = -1;
        if (site.withArgs[k].name.has_value()) {
            for (std::size_t j = 0; j < declaredWith; ++j) {
                if (declared->argNameAt(j) == *site.withArgs[k].name) {
                    at = static_cast<int>(j);
                    break;
                }
            }
        } else {
            while (next < declaredWith && filled[next]) {
                ++next;
            }
            if (next < declaredWith) {
                at = static_cast<int>(next);
            }
        }
        if (at >= 0 && static_cast<std::size_t>(at) < declaredWith && !filled[at]) {
            filled[at]   = true;
            positions[k] = at;
        }
    }
    return positions;
}

/// Whether the signature declares any `var` parameter (ordinary or `with`).
inline bool hasVarParameter(const FunctionType &signature) {
    for (std::size_t i = 0; i < signature.withTypesCount(); ++i) {
        if (signature.withIsVarAt(i)) {
            return true;
        }
    }
    for (std::size_t i = 0; i < signature.normTypesCount(); ++i) {
        if (signature.normIsVarAt(i)) {
            return true;
        }
    }
    return false;
}

/// The arguments that stand at a `var` parameter position of the signature: the fixed arguments
/// of each list (the rest pack excluded), skipping an argument that is missing, defaulted, left
/// (partial application), or not a node.
inline std::vector<gct::node_ptr_t>
varPositionArguments(const FunctionType &signature, const BoundArguments &bound) {
    std::vector<gct::node_ptr_t> out;
    const auto collect = [&](const std::vector<ArgView> &args, std::size_t fixedCount, bool with) {
        const std::size_t count = std::min(fixedCount, args.size());
        for (std::size_t position = 0; position < count; ++position) {
            const bool isVar =
                with ? signature.withIsVarAt(position) : signature.normIsVarAt(position);
            if (!isVar) {
                continue;
            }
            const ArgView &argument = args[position];
            if (argument.node == nullptr || argument.missing || argument.fromDefault ||
                argument.left) {
                continue;
            }
            out.push_back(argument.node);
        }
    };
    const std::size_t fixedNorm =
        signature.hasRest() ? (signature.normTypesCount() > 0 ? signature.normTypesCount() - 1 : 0)
                            : signature.normTypesCount();
    const std::size_t fixedWith =
        signature.hasWithRest()
            ? (signature.withTypesCount() > 0 ? signature.withTypesCount() - 1 : 0)
            : signature.withTypesCount();
    collect(bound.withArgs, fixedWith, true);
    collect(bound.normArgs, fixedNorm, false);
    return out;
}

} // namespace camel::compile::typecheck
