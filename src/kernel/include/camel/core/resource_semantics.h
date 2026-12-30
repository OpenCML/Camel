// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources of an operator (docs/design/operators/record.cn.md, section 1): what an operator
 * reads and writes besides its operands' values, declared as data so that a scheduler can tell two
 * effects that touch the same thing from two that do not.
 *
 * Only some things have an identity a program can observe (design principles 3.3): a `var`
 * cell, an object changed in place through a `var` parameter or an in-place form, an object a
 * module wraps (Tiles' device memory, a Python object). Every other value can be copied or
 * shared at will and is not a resource. Besides those, some state is named by no value at all:
 * the file system, the console, the random generator of a module. A declaration says, per
 * access:
 *
 *   resource   the class of the thing (ResourceClass) and, for a module's object or for state
 *              no value names, which one (`tiles:device`, `fs`, `rng`)
 *   binding    which operand names it (an ordinary or a with operand; a capture in the
 *              footprint of a graph), or none for ambient state
 *   region     which part of it: the whole, or the elements an access map of the node's index
 *              instance reaches (camel/core/index_semantics.h); unknown reads as whole
 *   mode       read, write or read-modify-write
 *
 * and, for the operator as a whole, how its result relates to the resources (a new object,
 * one of its operands, a view of one, possibly shared with one), whether the result is a new
 * resource (`tiles:upload` makes device memory), and whether running it is
 * visible outside the program (I/O, the clock, the generators: externalEffect).
 *
 * Three relations are kept apart (design 8.2): computation dependence is the graph's data
 * edges; a resource conflict is two accesses to overlapping parts of one resource, at least one
 * of them a write, which the queries of camel/runtime/resources.h find; asynchronous
 * completion is not the core's concern (a node's result is there when it has run). `sync` keeps
 * its meaning: a sync body is how the front end orders conflicting effects in the graph
 * (control edges), never a synchronisation primitive of a device.
 *
 * An operator that declares nothing is read conservatively (conservativeResources): a pure one
 * writes nothing and returns a new value (design principles 3.3: `pure` promises no write, and a
 * read is a dependence rather than an effect); any other reads, writes and may return every
 * operand, and has an external effect when its traits say so.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/resource_set.h"

namespace camel::core::type {
class Type;
}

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

std::string_view resourceClassName(ResourceClass cls);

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

std::string_view accessModeName(AccessMode mode);

/// True for Write, ReadModifyWrite and AtomicUpdate.
inline bool writes(AccessMode mode) { return mode != AccessMode::Read; }

/// The access two uses of one resource amount to: the wider one. The same access stays itself, and
/// Read with Write is covered by no single access but ReadModifyWrite. Two writes are one write:
/// widening them into a read-modify-write would make the reading harder to cover than the uses it
/// stands for. Every place that unites two uses of one resource reads this one rule.
AccessMode uniteAccess(AccessMode left, AccessMode right);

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

/// The conflict the words hold, or `None` when they agree. The one place the answer is computed:
/// the declaration builder reports what this returns, and no reader decides for itself which
/// combinations are impossible.
ResourceModifierConflict conflictOf(const ResourceModifiers &modifiers);

/// The two words a conflict is about, for a report ("unordered" and "overwriting", or "readonly"
/// and the write word the statement wrote); both empty for `None`.
struct ResourceModifierConflictWords {
    std::string_view first;
    std::string_view second;
};
ResourceModifierConflictWords
conflictWords(const ResourceModifiers &modifiers, ResourceModifierConflict conflict);

/// The text a declaration writes, in one canonical order (the order `camel inspect --resources`
/// lists them): " unordered", " idempotent overwriting" and so on, each word preceded by a space,
/// empty for no modifiers. A canonical order is what makes two entries comparable as text.
std::string toString(const ResourceModifiers &modifiers);

/// The union of two statements about one resource: a word holds if either statement says it.
/// Written once so that a reader uniting a call's ambient use with a declaration's record cannot
/// invent a different rule.
ResourceModifiers uniteModifiers(const ResourceModifiers &left, const ResourceModifiers &right);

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

/// The equalities of one access. A read satisfies discard, copy and commute and never erases; a
/// write satisfies none of them except what the resource's words grant, which is what makes "a read
/// is a dependency, a write is an effect" (design principles 3.3) one statement.
ResourceEqualities equalitiesOf(const ResourceModifiers &modifiers, AccessMode mode);

/// Whether two accesses to one resource may be ordered either way: a read commutes with a read; a
/// write commutes with a write only on an `unordered` resource; a read and a write never commute
/// (`unordered` lets writes swap, not a read and a write -- a read must see the writes before it).
/// An atomic update whose answer is read commutes with nothing: its answer is the state before
/// the update, so a reader can tell which of two updates ran first (evaluation 6.9, 9).
/// `leftResultUsed` is that answer for the left access; a caller that cannot tell reads the answer
/// as used.
bool commute(
    const ResourceModifiers &modifiers, AccessMode left, AccessMode right,
    bool leftResultUsed = true);

/// Whether two accesses to one resource must keep the order they were written in: the pair may not
/// be swapped, which is one side's declaration read with the other side as "the other access"
/// (`commute`, asked once per side). Stated as the pair it refuses: a read against a read is never
/// such a pair, a write against a write is one unless the resource is `unordered`, and a read
/// against a write is one always.
///
/// **The one place "these two conflict" is answered.** A caller that finds two accesses under one
/// key -- the builder ordering a sync block, the runtime reading a commit, a pass asking whether
/// two effects may be reordered, an EACH asking whether its rounds may go at once -- asks this and
/// does not ask `commute` twice and combine the answers itself.
///
/// Each side's answer to whether the program reads its answer is the caller's: an atomic update's
/// answer is the state before it, so an answer that is read conflicts with anything that writes
/// (evaluation 6.9, 9). The four-argument form takes both answers as used; a caller that knows an
/// answer is unread (the graph's uses are in front of it) says so.
///
/// It answers the resource half alone. That the two accesses meet on one resource is the caller's
/// (the key it found them under), and whether a *computation* may be moved at all also asks that
/// it cannot fail and that it terminates (design principles 3.3); neither is part of this answer.
bool accessesConflict(
    const ResourceModifiers &left, AccessMode leftMode, bool leftResultUsed,
    const ResourceModifiers &right, AccessMode rightMode, bool rightResultUsed);

/// The pair read with both answers taken as used: the conservative reading for a caller that has
/// no answer for them (the builder ordering the accesses of a body by its written order, the
/// footprint of a function value, which does not say whether an update's answer inside it is
/// read).
bool accessesConflict(
    const ResourceModifiers &left, AccessMode leftMode, const ResourceModifiers &right,
    AccessMode rightMode);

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

/// The result alias a body with return type `returnType` publishes: `ResultAlias::Fresh` when the
/// type carries no identity -- a scalar, a bool, a string, or a tuple/struct made of those alone:
/// where such a value came from is not a fact a caller's write can depend on, and `Fresh` is the
/// reading for "a value without identity". A reference (`T&`), a handle, an object (an array, a
/// graph, a stream, a foreign value) or a tuple/struct holding one keeps `measured` -- there the
/// alias says what the caller's write through the result may reach. Settled where a body's facts
/// are produced (`runtime::footprintOf`), so a body walked from source and a record read back
/// (written from those facts) answer the same.
ResultAlias resultAliasOfBody(const type::Type *returnType, ResultAlias measured);

std::string_view resultAliasName(ResultAlias::Kind kind);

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
    /// Classes the call may touch without naming a value (`anyValue`).
    std::vector<ResourceClass> anyOf;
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
               ambient.empty() && anyOf.empty() && !anyResource.has_value() && !external;
    }
    bool operator==(const ResourceSignature &) const = default;
};

/// The signature a declared spec publishes, in the parameter numbering of a function with
/// `withCount` with parameters (with parameters first, ordinary ones after them). The result's
/// origin and the resource the operator allocates stay with the operator's declaration; they are
/// not part of the published signature.
ResourceSignature signatureOf(const ResourceSpec &spec, size_t withCount);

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

/// Whether a call that touches `source` may stand where `target` is promised: one signature
/// covers another when it allows no less, so the caller is told at least what it gets.
///
/// This is the whole of the resource half of function assignability
/// (docs/design/evaluation/resources.cn.md 4, design principles 3.3), and it is what "the resources
/// the argument infers are within the resources the parameter asks for" means at a call. A
/// `Generic` target promises nothing and covers anything; a `Generic` source cannot be proved to
/// fit a `Concrete` target, so it does not cover it; a `pure` target covers a source that writes
/// nothing (`writesSomething`), because a read is a dependency and not an effect.
bool covers(const ResourceSignature &target, const ResourceSignature &source);

/// Whether one access falls under a selector of `target`'s `uses only` list. The question the
/// report of `UsesOnlyViolated` asks to name the first access left out; `covers` is the whole-set
/// question.
bool onlyAllowsAccess(
    const ResourceSignature &target, bool write, ResourceClass cls, std::string_view name);

/// Whether one promised access allows another: a read-modify-write at the target allows either
/// mode at the source, and otherwise the two must be the same. `uses [X, var X]` is the one entry
/// promised as a read-modify-write. This is the mode comparison `covers` makes, for a report that
/// has to name the resource a promise left out.
bool coversAccess(AccessMode targetMode, AccessMode sourceMode);

/// The signature that allows both of two `Concrete` signatures: what a call carries once a position
/// written `uses S` -- at least S (principles 3.3) -- is handed a value whose own type
/// names resources as well. The call is the position's and the value's at once, so the answer is
/// the union of the two sets: a parameter use is united by (parameter, class, resource) with the
/// wider access mode, ambient uses by name, captures and classes by membership. What the two
/// disagree about is read the wider way a caller can trust: `external` and `spelling` hold if
/// either says so. A `Generic` half means nothing is known of it, and uniting it with anything is
/// still an open signature.
ResourceSignature both(const ResourceSignature &left, const ResourceSignature &right);

/// Whether what a signature describes writes anything at all (design principles 3.3, "效应就是写"):
/// an access whose mode writes, a capture (recorded where it is written), a cell the call lets
/// escape, and an effect that reaches outside the program without naming a resource -- the write an
/// undeclared operator is read as.
///
/// This is the question a `pure` promise asks, and it is `writesForTheRegion` narrowed from "the
/// writes a region owes" to "any write": a read of an ambient resource carries `external` with it
/// (`ambientCarriesExternal`) and still writes nothing, while a signature that is external with no
/// ambient resource names has nothing that could explain it but a write.
bool writesSomething(const ResourceSignature &signature);

/// Whether a resource of this class is state outside the program (design principles 3.3):
/// the console, the file system, a module's own state, a resource nobody itemized. A variable or
/// an object is the program's own; a handle is a value the program owns -- but its reader may
/// stand in a graph this one cannot see, which is why a *write* of one is asked separately (see
/// `writesForTheRegion`).
bool reachesOutside(ResourceClass cls);

/// Whether the declaration itself says the operator reaches outside the program: an
/// `externalEffect` that itemizes nothing, or an access whose resource class is outside it. This is
/// the half of a node's effect that belongs to the declaration; the other half is the function
/// slots' values (`ResourceSpec::functionSlots`), and a node's effect is the union of the two
/// (design principles 3.3). Asked wherever a reader must not mistake "the operator states no
/// external effect" for "the operator has none".
bool declaresOutside(const ResourceSpec &spec);

/// Whether what a signature describes writes a resource the region that runs it owes (design
/// principles 3.1, "对外部资源与句柄的写由所在区域用到"): a write of state outside the program --
/// the console, the file system, a module's own state, a resource nobody itemized -- or a write of
/// a handle, whose reader may stand in a graph this one cannot see (3.3). A read is not one: a read
/// is a dependency like a read of a variable and runs only when something needs its value.
///
/// **The one answer to "is this a write the region owes".** It is asked of the runtime measurement
/// (`runtime::footprintOf`) writing the classes it reached into a signature, rather than of an
/// operator's name, so a call, a branch and a loop are answered by what they reach exactly as an
/// operator is; `OperatorSemantics::writesForTheRegion` states a declared spec as the same
/// signature (`signatureOf`) and calls this, so a declaration and a measured body cannot disagree
/// about what a write is.
///
/// What a node touches is stated once, by `conservativeResources` below. Reaching it is one walk,
/// `runtime::footprintOf`, over a frozen graph or a draft view; a builder's per-node queries read
/// that same walk through `runtime::resourcesOf`. Both accumulate only through this file's
/// readings.
bool writesForTheRegion(const ResourceSignature &signature);

/// The ambient resources the language gives every program (design principles 3.3): `console` --
/// one resource, whose three channels (standard output, standard error, standard input) reach the
/// same person -- `clock`, `env` and `fs`. They need no declaration and every module sees them; a
/// module may still write `resource fs` to say it uses it, and a group may name them.
std::span<const std::string_view> standardResourceNames();

/// The name of a resource as source text and reports write it: a resource of a module is shown
/// with the module's own name (`tiles::driver`, `counter::cnt`), though the key it is stored
/// under has one colon (`tiles:driver`). A name without a module is shown as it is.
std::string resourceDisplayName(std::string_view key);
bool isStandardResource(std::string_view name);

/// Whether values of `type` are handles (docs/design/evaluation/resources.cn.md 4): the type is a
/// nominal type declaration written as a named reference type (`type Stream& = ...`). A handle is
/// one resource per value; two values of the type are two resources.
bool isHandleType(const type::Type *type);
/// The resource name a handle of `type` carries: the declaration's qualified name
/// (`module::Type`), empty when `type` is not a handle type.
std::string handleResourceName(const type::Type *type);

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
std::string toString(const ResourceSignature &signature, const SignatureText &text);

/// The text form of a signature: "" for Generic, "pure", "uses fs", "uses [s, fs]".
std::string toString(const ResourceSignature &signature);

/// The text of a `uses` list: one resource is written bare and two or more as one bracket list
/// (`uses [fs, var console]`), an empty list is the empty text. What an entry says (`var`, the
/// name, a class) and the word `uses` stay with the caller; this is the one place the bracket
/// rule is written, and the parser's clause printer, the signature text and the formatter all
/// call it.
std::string usesList(std::span<const std::string> entries);

// ---- Builders for declarations --------------------------------------------------------------

/// An access to the resource named by the ordinary operand `operand`, whole.
ResourceAccess
operandAccess(ResourceClass cls, uint8_t operand, AccessMode mode, std::string name = {});
/// An access to the ambient resource `name`, stating what its declaration says about it.
ResourceAccess ambientAccess(std::string name, AccessMode mode, ResourceModifiers modifiers = {});
/// The spec of an operator whose one touch is the ambient resource `name`, with an effect
/// visible outside the program: a file system call, the console, the clock, a generator.
/// A spec that reaches every resource with this access and nothing else: `process::exit` writes
/// every resource (`uses var *`, design principles 3.3 and docs/design/evaluation/resources.cn.md
/// 7 -- it writes the buffered output and releases the external resources, and it does not read
/// what it does not need: an access that failed before it still ends the program with the given
/// code). The spec states it as the one "global" access (`globalAccess`), the same reading an
/// operator that declares nothing gets, so a caller counts one promise whichever way it came.
ResourceSpec externalGlobal(AccessMode mode);

ResourceSpec externalAmbient(std::string name, AccessMode mode);
/// The same for an ambient resource whose declaration writes modifiers (design principles 3.3):
/// `resource net unordered` in `stdlib/<module>.cml` states the same record the C++ side passes
/// here, and the two have to agree as text (builder_modules.cpp#resourceIdentities). A resource the
/// C++ side registers as `unordered` while its declaration says nothing -- or the reverse -- is a
/// mismatch, which is what makes the two entries one record instead of two opinions.
ResourceSpec externalAmbient(std::string name, AccessMode mode, const ResourceModifiers &modifiers);

/// The conservative reading of an operator that declares no access list (design principles 3.3:
/// an operator that declares nothing is taken to use the "global" resource, which keeps it in
/// order with every other effect). It is a reading, not a declaration: the class is Unknown,
/// which `checkResources` refuses, and the name is written so that a report can show it.
ResourceAccess globalAccess(AccessMode mode = AccessMode::Write);

/**
 * The conservative reading of an operator without a declaration (design 4.2, 8.1): nothing for
 * a pure one; otherwise a read-modify-write of every operand, whole and of unknown class, a
 * result that may alias any operand, and the external effect the traits give.
 */
ResourceSpec
conservativeResources(size_t normCount, size_t withCount, bool pure, bool externalEffect);

/// The problem with a spec in words (design 4.4), nullopt when it is consistent in itself: a
/// Foreign or Ambient resource has a name and the others have none; an ambient access is bound
/// to no operand and every other access is; an Unknown class is not declared (it is the
/// conservative reading, not a declaration); a Same or View result names an operand; and no access
/// is bound to an operand a function slot (`functionSlots`) names, because a function value is not
/// a resource. Stating accesses beside a function slot is allowed and means the union (design
/// principles 3.3).
std::optional<std::string> checkResources(const ResourceSpec &spec);

/// Whether the spec writes the resource that the ordinary (or with) operand `index` names.
bool writesOperand(const ResourceSpec &spec, bool isWith, size_t index);

/// Whether the spec reads or writes a resource of class `cls` at all (`writesOnly`: writes).
bool touchesClass(const ResourceSpec &spec, ResourceClass cls, bool writesOnly = false);

/// The declaration against the `var` parameters of the operator's signature (design principles
/// 3.3: the resource declaration is the truth about effects, the signature is checked against
/// it): nullopt when they agree. A `var` parameter is declared written; a cell (Variable) or an
/// object changed in place (Object) is written only through a `var` parameter; a Foreign
/// resource is a handle a module wraps and may be written through an ordinary operand.
std::optional<std::string> checkVarParameters(
    const ResourceSpec &spec, const std::vector<bool> &withVars, const std::vector<bool> &normVars);

/// The text form, for `camel inspect --ops` and diagnostics: "rmw variable norm 0 whole; result
/// fresh", "read ambient fs; external", "none".
std::string toString(const ResourceSpec &spec);
std::string toString(const ResourceAccess &access);

} // namespace camel::core::sem
