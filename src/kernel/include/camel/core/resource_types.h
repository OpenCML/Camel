// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The types an operator's resource declaration is written in, with the two small inline readings
 * over them. The queries, builders and text over these types stay in resource_semantics.h.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/resource_set.h"

namespace camel::core::sem {

/// The class of a resource (design principles 3.3).
enum class ResourceClass : uint8_t {
    /// Any of the others: what an undeclared operator may touch.
    Unknown = 0,
    /// A `var` cell: var parameters and captured variables pass it on.
    Variable,
    /// An object changed in place: the array an in-place form (OperatorTable::setInPlaceForm)
    /// changes.
    Object,
    /// An object a module wraps; the resource's name says whose (`tiles:device`).
    Foreign,
    /// State no value names; the resource's name says which (`fs`, `console`, `rng`). Two ambient
    /// resources are the same exactly when their names are.
    Ambient,
    /// A value with identity a handle type declares (`type Stream& = ...`); the resource's
    /// name is the declaring type's qualified name, and the value node tells one handle from
    /// another (docs/design/evaluation/resources.cn.md 1). Two handles of one declaration are two
    /// resources.
    Handle,
};

/// A resource as a declaration names it: its class, and the name a Foreign or an Ambient
/// resource has (empty for the others).
struct Resource {
    ResourceClass cls = ResourceClass::Unknown;
    std::string name;

    bool operator==(const Resource &) const = default;
};

/// The handle resource a graph's draft is: every operator that opens, changes or commits a graph
/// says so by writing this resource of class `Handle`. The graph module declares those accesses
/// and the compiler reads them from the records, so both sides share this one name.
inline constexpr char kGraphDraftResourceName[] = "graph::draft";

/// Which value names the resource an access is to.
struct ResourceBinding {
    enum class Kind : uint8_t {
        Norm,    // the ordinary operand `index`
        With,    // the with operand `index`
        Capture, // the capture `index` of a graph (a graph's footprint, camel/runtime/resources.h)
        Ambient, // no value: the resource is named by its name (ResourceClass::Ambient)
    };
    Kind kind     = Kind::Norm;
    uint8_t index = 0;

    bool operator==(const ResourceBinding &) const = default;
};

/// Which part of the resource an access reaches.
struct ResourceRegion {
    enum class Kind : uint8_t {
        Whole,   // all of it
        Mapped,  // the elements that one map of the node's index instance reaches over its domain
        Unknown, // not declared: read as Whole
    };
    /// Mapped: the access map of the norm or with operand `operand`, or the write map.
    enum class Map : uint8_t { Norm, With, Write };

    Kind kind       = Kind::Whole;
    Map map         = Map::Write;
    uint8_t operand = 0;

    bool operator==(const ResourceRegion &) const = default;
};

/// `AtomicUpdate` is a read and a write made as one indivisible access that takes only values
/// (`fetch_add`, `set_if_null`, `compare_and_set`). Its answer is the state before it: an update
/// whose answer the program does not read may cross another update on an `unordered` resource,
/// while one whose answer is read keeps its order like any two conflicting writes (`commute`).
/// Against a plain read or write of the resource it conflicts like a read-modify-write.
enum class AccessMode : uint8_t { Read, Write, ReadModifyWrite, AtomicUpdate };

/// True for Write, ReadModifyWrite and AtomicUpdate.
inline bool writes(AccessMode mode) { return mode != AccessMode::Read; }

/// An access to any one resource of a class, with the access the declaration or the reading gave
/// it (effect-facts.cn.md 1: "说不出" is the top element of a class, "any one of this class").
/// The class says which resources it may be; the mode says whether it reads or writes them. A
/// class of Unknown is the top of every class: it is the reading of what names no resource at all.
struct AnyUse {
    ResourceClass cls = ResourceClass::Unknown;
    AccessMode mode   = AccessMode::ReadModifyWrite;

    bool operator==(const AnyUse &) const = default;
};

/// The modifiers a resource declaration writes (design principles 3.3, "资源修饰词说明写满足哪些
/// 等式"; the framework is docs/design/evaluation/resources.cn.md). They say which of the four
/// equalities an access to the resource satisfies, so a pass can decide what it may do with the
/// access without knowing the operator: `unordered` (a write commutes with a write), `idempotent`
/// (the same write twice is one), `overwriting` (a later write replaces an earlier one), `readonly`
/// (no access ever writes it), `observed` (only written, and in the semantics writing it is nothing
/// at all) and `exclusive` (its accesses may not interleave between the rounds of an `each`-family
/// body: they are made inside an `atomic` block). `exclusive` says nothing about equalities: it is
/// a promise about concurrency, not about what a pass may do with an access.
///
/// **One record per resource, whichever entry states it.** A module's `resource` declaration and
/// the C++ side that registers the resource fill the same struct, and `resourceIdentities` compares
/// the two as text, so an entry that says `unordered` where the other says nothing is a mismatch
/// rather than a spelling difference (builder_modules.cpp#resourceIdentities). Anything that needs
/// to know what a resource grants asks `equalitiesOf` or `commute` below rather than reading a
/// word.
struct ResourceModifiers {
    bool unordered   = false;
    bool idempotent  = false;
    bool overwriting = false;
    bool readonly    = false;
    bool observed    = false;

    /// Whether the field at `index` is set, and setting it: the positions are this record's own
    /// table (`resource_semantics.cpp`), and they are the positions the parse layer's word table
    /// gives the same words. The fields stay named because the equalities' rules below read them by
    /// name; these two functions are how a table-driven reader -- the AST mapping, `any()` and
    /// `toString` -- asks about a word without spelling it.
    bool hasModifier(size_t index) const;
    void setModifier(size_t index, bool written);

    bool any() const;
    bool operator==(const ResourceModifiers &) const = default;
};

/// A combination of modifiers the design page refuses ("组合"): two words that cannot both hold of
/// one resource. `overwriting` with `idempotent` is not one of them: a write that replaces an
/// earlier one satisfies idempotence by construction, so writing both states nothing contradictory.
enum class ResourceModifierConflict : uint8_t {
    None,
    /// `unordered` + `overwriting`: two writes would both be swappable and leave only the later
    /// one, which forces the two writes to be equal -- a promise no resource can keep.
    UnorderedOverwriting,
    /// `readonly` + a word of a write (`unordered`, `idempotent`, `overwriting`): a resource
    /// nothing writes has no write for a write equality to describe.
    ReadonlyWritten,
    /// `observed` + `readonly`: something only read has nothing to observe.
    ObservedReadonly,
};

/// The two words a conflict is about, for a report ("unordered" and "overwriting", or "readonly"
/// and the write word the statement wrote); both empty for `None`.
struct ResourceModifierConflictWords {
    std::string_view first;
    std::string_view second;
};

/// What one access may do, given the resource's words and whether the access writes (design
/// effects README, "四条等式"): `discard` -- its value may go unused, so the access may be deleted;
/// `copy` -- two identical accesses amount to one; `commute` -- it may be ordered either way
/// against another access to this resource; `erase` -- in the semantics it is nothing at all.
///
/// **The one place the four are computed.** A pass that deletes, merges or reorders asks this; it
/// does not read a word and decide for itself (design principles 3.3: 遍问的是资源声明里的等式).
struct ResourceEqualities {
    bool discard = false;
    bool copy    = false;
    bool commute = false;
    bool erase   = false;

    bool operator==(const ResourceEqualities &) const = default;
};

struct ResourceAccess {
    Resource resource;
    ResourceBinding binding;
    ResourceRegion region;
    AccessMode mode = AccessMode::ReadModifyWrite;
    /// What the resource's declaration says about it (ResourceModifiers above); empty for a
    /// resource no declaration names (a handle, a `var` cell, the conservative global reading). How
    /// two effects on it are written follows from this record through `commute`, not from a flag
    /// kept beside it.
    ResourceModifiers modifiers;

    bool operator==(const ResourceAccess &) const = default;
};

/// How the operator's result relates to the resources its operands name.
///
/// For an operator whose `ResourceSpec` touches no resource (`ResourceSpec::none`), `Same` is
/// the value identity: the result is ordinary operand `operand`'s value. The storage may be
/// another block (a transfer between the host and the device is such an identity), and no
/// resource is allocated or owed; a fold may replace a call over a constant by that constant,
/// which keeps the constant on the host where constants live.
struct ResultAlias {
    enum class Kind : uint8_t {
        Fresh,    // a new object that nothing else refers to (or a value without identity)
        Same,     // the norm operand `operand` itself (an in-place form returns its array; a pure
                  // value identity returns the operand's value)
        View,     // a window of the norm operand `operand`, given by the instance's write map
        MayAlias, // possibly the norm operand `operand`, or an object it holds; 0xFF: any operand
        Unknown,  // nothing is known: may be or share anything the operands reach
    };
    Kind kind       = Kind::Fresh;
    uint8_t operand = 0xFF;

    bool operator==(const ResultAlias &) const = default;
};

/**
 * The resources of an operator (design 8.1). A spec without access, allocation or external
 * effect is the declaration of an operator that touches no resource.
 */
struct ResourceSpec {
    std::vector<ResourceAccess> accesses;
    ResultAlias result;
    /// The result is a new resource of this class (`tiles:upload` makes a Foreign
    /// `tiles:device`); nullopt when it is not one.
    std::optional<Resource> allocates;
    /// Running the operator is visible outside the program (I/O, clocks, generators, the
    /// process): such operators keep the order the program gives them among themselves.
    bool externalEffect = false;
    /// The operator reads the *spelling* of the program: a name, a source position, the order the
    /// program was written in, the text a node shows (design principles 10.4). It is not a resource
    /// -- nothing orders two of these and nothing outside the program is touched -- so it is a
    /// separate component of the spec rather than an access, and it is declared the same way: by
    /// the operator, once, here.
    bool spelling = false;
    /// The operands that carry a function value whose own resources are part of the operator's
    /// effect (design principles 3.3): what a higher-order operator touches is what the function
    /// the program hands it touches -- `map(f, xs)` over a pure `f` touches nothing, over an `f`
    /// that prints it writes `console` -- so the declaration names the operands and not a
    /// resource. The function is the first `with` operand for the array shapes and the first
    /// ordinary operand for `:mark/isolate` (operator_semantics.h, `ElementCalls`). A reader that
    /// has the value (`Builder::nodeReachOf`, `EffectWalk::ofNodes`, `Resolver::oper`) reads that
    /// value's function type, which is the rule a call through a function value already follows
    /// (`Resolver::call`).
    ///
    /// `accesses` may be stated beside it, and a node's effect is then the union of the two (design
    /// principles 3.3): the driver an operator touches itself, and the accesses of the function it
    /// runs. Neither replaces the other, and `checkResources` refuses only an access bound to an
    /// operand that carries a function value, which names a value and not a resource.
    std::vector<ResourceBinding> functionSlots;

    /// Touches no resource: no access, nothing allocated, no external effect, no function value
    /// to take the accesses from (how the result relates to the operands' resources is not a
    /// touch). Reading the spelling is not a touch of a resource either: `none()` answers what the
    /// order edges ask.
    bool none() const {
        return accesses.empty() && !allocates && !externalEffect && functionSlots.empty();
    }
    bool operator==(const ResourceSpec &) const = default;
};

/**
 * The resources a function type publishes (docs/design/evaluation/resources.cn.md 4): what a call
 * to a function of this type touches, named in the callee's parameter numbering (with parameters
 * first, then ordinary ones, as `varMarks` numbers them).
 *
 * `Generic` is a type without a resource clause: it promises nothing, and a call through it is
 * read conservatively. `Concrete` is what a declaration or an inferred body says; `pure` is the
 * Concrete signature with nothing at all.
 *
 * A parameter use keeps the class and the mode of the declared access (`uses s` will be a
 * Handle; a `var` parameter a Variable), because the runtime maps each use to the call's value
 * and the class decides which values may be the same resource.
 *
 * Where a call's result comes from and whether it allocates a resource are measured facts of the
 * graph, not part of this signature: neither can be written in a clause or printed in a type, and
 * a written `pure` signature and an inferred one of the same shape are one type. The graph's
 * summary (`GraphFootprint` at runtime) carries them to the call sites that can see it; a call
 * through a function value has no graph in hand and keeps the unknown reading.
 */
struct ResourceSignature {
    enum class Mode : uint8_t { Generic, Concrete };

    /// What a parameter carries in the signature: a resource the call touches, or a function
    /// value whose own resources are the call's (`uses f`). The two are different questions about
    /// the same parameter position and never collapse into one reading.
    enum class ParamKind : uint8_t { Value, Function };

    struct ParamUse {
        /// The parameter, with parameters first and ordinary ones after them (0..withCount-1,
        /// then withCount..).
        uint8_t index     = 0;
        ResourceClass cls = ResourceClass::Unknown;
        /// The name a Handle or Foreign resource carries (the declaration's qualified name).
        std::string name;
        AccessMode mode = AccessMode::ReadModifyWrite;
        ParamKind kind  = ParamKind::Value;

        bool operator==(const ParamUse &) const = default;
    };

    struct AmbientUse {
        std::string name;
        AccessMode mode = AccessMode::ReadModifyWrite;
        /// What the resource's declaration says (ResourceAccess::modifiers): how two effects on it
        /// are written follows from this record through `commute`, so no order edge joins two that
        /// commute.
        ResourceModifiers modifiers;

        bool operator==(const AmbientUse &) const = default;
    };

    /// A type parameter the clause names (`uses F`, docs/reference/evaluation.cn.md 6.6): a type
    /// declaration has no parameter names, so it names the function type whose resources the
    /// clause is, and the clause is read where the parameter is substituted. Until then the entry
    /// promises nothing about it, the reading an open clause gets: `covers` proves nothing against
    /// a signature that carries one and `writesSomething` reads a touch, so a signature whose
    /// type parameter is still open stays open. A parameter substituted by another type variable
    /// keeps its entry under the variable it became, waiting for the substitution that binds it;
    /// one bound to a type that is not a function type is a failure of the clause (`failed`), and
    /// the substitution that meets it reports it by name instead of returning the function type.
    struct TypeUse {
        std::string name;
        bool failed = false;

        bool operator==(const TypeUse &) const = default;
    };

    Mode mode = Mode::Generic; // the default: a type that says nothing
    /// Sorted by parameter index, then class, then name; one use per (parameter, class, name).
    /// A parameter can carry more than one resource: the value handed to it is one place, and a
    /// `var` parameter is read both as the cell it names and as what the cell holds (`var r` handed
    /// to a callee that declares its cell, then used as a handle), so the place and the box are two
    /// entries of one parameter and neither widens the other to Unknown.
    std::vector<ParamUse> params;
    /// The captures used, by capture position (only an inferred closure type has them).
    std::vector<uint8_t> captures;
    /// Sorted by name; at most one use per ambient resource.
    std::vector<AmbientUse> ambient;
    /// Sorted by name; at most one entry per type parameter. Written by a type declaration's
    /// clause (`uses F`) and by the types derived from one; filled in where the parameter is
    /// bound (`rebuildFunctionType`). A clause that names none has the empty list.
    std::vector<TypeUse> typeUses;
    /// Classes the call may touch without naming a value (`anyValue`), with the access each
    /// carries. One entry per class; two accesses to one class unite their modes.
    std::vector<AnyUse> anyOf;
    /// The clause wrote `*`: every resource, with this access. `uses *` reads every resource,
    /// `uses var *` writes every one, and a function that does both lists both entries, which
    /// unites to the read-modify-write. The reading is the one an operator that declares nothing
    /// gets -- the "global" resource of design principles 3.3, an access that meets every resource
    /// whatever its class or name -- so it needs no resource name and takes no part in `anyOf`.
    /// `std::nullopt` when the clause named no `*`.
    std::optional<AccessMode> anyResource;
    /// Running the call is visible outside the program. An ambient resource is the state the
    /// program does not own, so a signature that names one carries this too: writing `console` in a
    /// clause promises the effect that comes with it (design principles 3.3).
    bool external = false;
    /// The body reads the spelling of the program (design principles 10.4): a name, a source
    /// position, the creation order or the creation number of a node, the text a node shows. This
    /// is the capability a declaration writes with the word `spelling` in its clause, the way it
    /// writes `pure` or `uses`; a body whose signature does not carry it is proved by the compiler
    /// never to read any of them. Unlike an access it orders nothing and reaches nothing outside
    /// the program, so it takes no part in `pure()`, in the order edges or in the region roots --
    /// only in `covers` (a body that may read spelling does not fit a signature that does not
    /// promise it) and in the text a type prints.
    bool spelling = false;
    /// `uses only [...]`: selectors every access of an instantiation must match. The set itself is
    /// still carried in the other fields, because `only` is a check and does not change what a
    /// caller counts. `pure` is the shorthand `only [*]` with no write allowed and is represented
    /// by the empty Concrete signature, so `pure()` stays true for it and false here.
    bool onlySet = false;
    std::vector<resource::Selector> onlySelectors;

    /// Concrete and touching nothing: the signature a `pure` declaration publishes. What such a
    /// promise allows is read by `covers` as "no write" (design principles 3.3), so a body that
    /// reads is measured with the reads it makes and still keeps the promise. Reading the spelling
    /// is not a touch either, so a signature that writes `spelling` with no resource is still pure:
    /// `effects` of a graph that names a node is the empty summary.
    bool pure() const {
        return mode == Mode::Concrete && !onlySet && params.empty() && captures.empty() &&
               ambient.empty() && typeUses.empty() && anyOf.empty() && !anyResource.has_value() &&
               !external;
    }
    bool operator==(const ResourceSignature &) const = default;
};

/// What naming a resource in a signature means, beyond the resource itself: an ambient resource is
/// state the program does not own, reached without being handed it, so a signature that names one
/// also runs visibly outside the program (design principles 3.3). A written clause has no word of
/// its own for that component, so the resource has to bring it -- otherwise a clause could never
/// cover the body that reaches the very resource it names. Both the signature a spec publishes and
/// the one a written clause builds end with this, so the two agree.
inline void ambientCarriesExternal(ResourceSignature &signature) {
    if (!signature.ambient.empty() || signature.anyResource.has_value()) {
        signature.external = true;
    }
}

/// The one printing of a signature's human form (type text, diagnostics and `sem::toString`):
/// `argNames` names the parameter positions the caller knows; `external` adds the `external`
/// entry a report prints; `spelling` prints the `spelling` word the written type carries; and
/// `genericAsNothing` turns the empty Generic text into the report's "nothing about its resources".
struct SignatureText {
    std::span<const std::string_view> argNames{};
    bool external         = false;
    bool spelling         = true;
    bool genericAsNothing = false;
};

} // namespace camel::core::sem
