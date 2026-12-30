// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The semantics of an operator: the versioned record that every pass and back end reads to
 * understand an operator it does not know by name (docs/design/operators/record.cn.md, sections 1,
 * 4 and 6; design principles 8).
 *
 * It sits beside the operator table's traits (camel/core/operator_table.h): the traits are the
 * five bits a hot path tests, the semantics are the richer facts a pass or a back end asks for
 * when it compiles. A module declares the semantics of its operators when it is loaded
 * (OperatorTable::declareSemantics); the record is then immutable and read without a lock.
 * Every part may be missing, and a missing part reads as the conservative answer.
 *
 * What is here (phase 1 of the design, section 12):
 *
 *   OperatorKey        the operator's identity outside the process, "tensor:matmul@1.0"
 *   NumericSemantics   what the operator itself computes: exact, correctly rounded by a
 *                      canonical algorithm, within a declared error bound, or not declared;
 *                      the special values; which program-granted permissions can change it
 *   FaultSpec          the faults it can raise (optional)
 *   Permission         the relaxations a program grants with the standard permission tags,
 *                      `finite_math` split into its four assumptions: one mask
 *
 * Phase 2 adds the index semantics (docs/design/operators/properties.cn.md 5,
 * camel/core/index_semantics.h):
 *
 *   indexing           the instantiation function: for the facts known at one call, the
 *                      iteration domain, the access map of every operand and the write map
 *   laws               the reduction laws (section 7) its instances combine contributions by
 *
 * Phase 4 adds the resources (docs/design/evaluation/resources.cn.md,
 * camel/core/resource_semantics.h):
 *
 *   resources          what the operator reads and writes besides its operands' values: which
 *                      operand names which resource, which part of it, how it is accessed, how
 *                      the result relates to it, and whether running it is visible outside
 *                      the program
 *   definition         a Camel function, exported by a library module, that is the operator's
 *                      normative definition (docs/internals/operators.cn.md 4,
 * camel/runtime/definitions.h)
 *
 * An operator's declaration says only what the operator does. Permissions are never part of
 * it: they are written by the program on its own code and stored on the graph, one mask per
 * node (camel/runtime/graph.h, the permission column). A module cannot widen them.
 */

#pragma once

#include "camel/core/index_semantics.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/symbol.h"
#include "camel/core/type/base.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace camel::core::sem {

// ---- Identity ----------------------------------------------------------------------------

/**
 * The identity of an operator's semantics outside the process. `protocol` and `name` are the
 * two halves of the operator's URI at its first ':' ("std:op/add_d" has an empty protocol and the
 * name "op/add_d"); the text form is "protocol:name@major.minor".
 *
 * The major version changes when the results, the faults, the accesses or the effects change;
 * the minor version when facts are added that are true of every earlier minor version. A
 * result computed from a declaration and kept outside the process (a cache) records the key;
 * OperatorTable::bind accepts it only while the major versions are equal and this process's
 * minor version is not lower.
 */
struct OperatorKey {
    SymId protocol = kEmptySym;
    SymId name     = kEmptySym;
    uint16_t major = 1;
    uint16_t minor = 0;

    /// The operator's URI, "protocol:name".
    std::string uri() const;
    /// "protocol:name@major.minor".
    std::string toString() const;
    /// The key of `uri` at the given version.
    static OperatorKey of(std::string_view uri, uint16_t major = 1, uint16_t minor = 0);
    /// Parses "protocol:name@major.minor"; nullopt when the text is not of that form.
    static std::optional<OperatorKey> parse(std::string_view text);

    bool operator==(const OperatorKey &) const = default;
};

// ---- Permissions (design principles 8.5) --------------------------------------------------

/**
 * One relaxation of the canonical algorithm, granted by the program with a tag on a function
 * or a block (`#[approx_math]`). The permissions do not imply each other. `finite_math` in the
 * source is the four assumptions kNoNans | kNoInfs | kNoSignedZeros | kFlushSubnormals
 * together.
 */
enum Permission : uint16_t {
    kReassociate      = 1 << 0, // reassociate:      reorder or regroup a reduction
    kContract         = 1 << 1, // contract:         a multiply and an add as one fused multiply-add
    kApproxMath       = 1 << 2, // approx_math:      approximate math functions
    kChangePrecision  = 1 << 3, // change_precision: lower or raise input or accumulation precision
    kNoNans           = 1 << 4, // finite_math:      assume no NaN
    kNoInfs           = 1 << 5, //                   assume no infinity
    kNoSignedZeros    = 1 << 6, //                   the sign of a zero does not matter
    kFlushSubnormals  = 1 << 7, //                   subnormal inputs and results may become zero
    kNonDeterministic = 1 << 8, // nondeterministic: the result may change with the schedule
    kRefineAccuracy   = 1 << 9, // refine_accuracy:  replace a form with one whose error is not
                                //                   larger; the bits may change (rewrite 8.10).
                                //                   Default not granted; #strict revokes it.
};

/// A set of permissions: 0 when none is granted. Two bytes: the mask grows with
/// `nondeterministic`, and there is no second column.
using PermissionMask = uint16_t;

inline constexpr PermissionMask kNoPermissions = 0;
inline constexpr PermissionMask kFiniteMath = kNoNans | kNoInfs | kNoSignedZeros | kFlushSubnormals;
inline constexpr PermissionMask kAllPermissions = 0xFFFF;

/// The source name of a single permission bit ("reassociate", ..., "no_nans", ...).
std::string_view permissionName(Permission permission);

/// The permissions a source name grants: one bit, or the four of "finite_math"; nullopt for a
/// name that is not a permission.
std::optional<PermissionMask> parsePermission(std::string_view name);

/// The names of a set, in bit order, separated by ", "; "finite_math" stands for its four
/// bits when all four are present. Empty for the empty set.
std::string permissionsText(PermissionMask mask);

// ---- Numeric semantics (docs/design/operators/properties.cn.md 2)
// -----------------------------------------------

enum class NumericClass : uint8_t {
    /// Nothing declared: every permission is assumed to matter and nothing is known about
    /// rounding. The reading of an operator without a declaration.
    Opaque = 0,
    /// No rounding at all: moves, selections, sign operations, integer arithmetic (wrapping),
    /// IEEE maximum and minimum.
    Exact,
    /// A fixed sequence of correctly rounded IEEE steps: the canonical algorithm, the same
    /// bits on every back end and every device.
    CorrectlyRounded,
    /// A math function (exp, log, ...): within `ulpBound` units in the last place of the exact
    /// result; the special values are exact.
    Bounded,
};

/// The text form: "opaque", "exact", "correctly_rounded", "bounded".
std::string_view numericClassName(NumericClass cls);

/// How the operator treats special values (when it computes in floating point). `true` is the
/// IEEE behaviour; a false member says where the operator itself departs from it.
struct SpecialValues {
    bool nans        = true; // a NaN operand gives NaN
    bool infinities  = true; // infinities come in and go out as IEEE says
    bool signedZeros = true; // the sign of a zero result is IEEE's
    bool subnormals  = true; // subnormal inputs and results are kept, not flushed to zero
};

struct NumericSemantics {
    NumericClass cls = NumericClass::Opaque;
    /// Bounded only: the largest error, in ulps of the exact result.
    float ulpBound = 0;
    /// The floating-point type in which the steps are rounded (Float32, Float64); Void when the
    /// operator does no floating-point arithmetic. For an operator over several element types
    /// (the tensor operators), the type of its float case: on integer and bool elements every
    /// tensor operator is exact.
    type::TypeCode compute = type::TypeCode::Void;
    SpecialValues specials;
    /// The permissions that can change this operator's result. A consumer need not look for
    /// any other: e.g. an integer sum is exactly associative, so `reassociate` is not in it.
    PermissionMask sensitiveTo = kAllPermissions;
    /// The canonical algorithm, in words, for the reference and for diagnostics.
    std::string algorithm;
};

// ---- Numeric policy (design principles 8.3) -----------------------------------------

/**
 * Which relaxations a consumer applies on top of what the program grants. The permissions of a
 * node are the program's own (permission tags); a policy is the consumer's: the algebra pass of
 * 7.3 relaxes by default and takes `safe_fp=true` to be strict, a back end relaxes
 * the accumulation order by default and has a safe mode. They are the same question, so the
 * code asks it here: a rewrite or a schedule asks `permits(nodePermissions, required)`, and
 * reorderFreedom (camel/core/index_semantics.h) takes the policy with the node's permissions.
 */
struct NumericPolicy {
    /// Permissions every node has under this policy, with or without a tag: the defaults of
    /// 7.3, `reassociate` and `contract`.
    PermissionMask defaultGrants = static_cast<PermissionMask>(kReassociate | kContract);
    /// Whether the permissions a node carries count. A strict policy ignores them: even a node
    /// with wider permissions keeps its canonical rounding path (7.4, safe mode).
    bool nodeGrants = true;

    /// Nothing but what the program writes (what the node's own permissions give).
    static constexpr NumericPolicy explicitOnly() { return {kNoPermissions, true}; }
    /// The default of 7.3: the order and grouping of a sum or product may change
    /// (kReassociate), and a multiply and an add may fuse (kContract), nothing else is assumed.
    /// Precision, approximate math and the special values still need their permission.
    static constexpr NumericPolicy relaxed() {
        return {static_cast<PermissionMask>(kReassociate | kContract), true};
    }
    /// The safe mode (`safe_fp=true`): only what is exactly equivalent.
    static constexpr NumericPolicy strict() { return {kNoPermissions, false}; }

    /// The permissions a node with `node` has under this policy.
    constexpr PermissionMask effective(PermissionMask node) const {
        return static_cast<PermissionMask>(defaultGrants | (nodeGrants ? node : 0));
    }
    constexpr bool permits(PermissionMask node, PermissionMask required) const {
        return (effective(node) & required) == required;
    }
    bool operator==(const NumericPolicy &) const = default;
};

// ---- The numeric contract of a rewrite -----------------------------------------------------

/**
 * The error a rewrite may introduce, from the numeric contract of the operators it uses
 * (design principles 8.2-8.4; rewrite design 4, `check`). `declaredUlps` is the sum of the
 * declarations of the operators the rule's two sides use: none for an exact operator, one ulp
 * for a correctly rounded step, the declared `ulpBound` of a bounded math function, and one for
 * an operator that declares nothing. `steps` is the number of the rule's rounding steps.
 *
 * A rule that needs no permission must agree bit for bit. The permissions do not share one
 * uniform rounding bound:
 *   reassociate        moving the grouping may move each rounding: `steps + 1` ulps on top of
 *                      the declarations;
 *   contract           a fused multiply-add rounds once where the two sides round twice: no
 *                      extra ulps (the declarations already cover one rounding per step);
 *   approx_math        the bounded operator's declared `ulpBound` is in `declaredUlps`;
 *   change_precision   each step may round in bf16, the least precision 7.3 allows: 2^-8
 *                      relative per step;
 *   finite_math        the check excludes the NaN, infinity, signed zero and subnormal samples
 *                      the assumptions rule out; the finite values keep the rounding bound;
 *   nondeterministic   no numeric bound exists, so the check cannot certify
 *   refine_accuracy    the two sides are compared by their error against a higher-precision
 *                      reference, not by bits: the rewrite holds when its error is not larger
 *                      on every sample (rewrite 8.10).
 */
struct RewriteErrorBound {
    /// False when the permissions have no numeric contract (`nondeterministic`): the check can
    /// compare nothing and reports the rule as unchecked.
    bool checkable = true;
    /// The allowed difference, in units of the element epsilon and of the magnitude.
    double ulps = 0.0;
    /// The allowed difference relative to the magnitude, independent of the element epsilon.
    double relative = 0.0;
};

/**
 * The element epsilon of a floating element type: its machine epsilon, the relative spacing
 * between adjacent values of that type, 2^(1-p) (design principles 8.3; reference/types.cn.md
 * 2.3). It is the unit a rule's error bound is measured in (`RewriteErrorBound.ulps`) and the
 * tolerance every floating comparison in the rule checker uses (`agreeFloat` and
 * `refScalarsAgree` in modules/rewrite/module.cpp); an instance is measured at its own element
 * type.
 *
 * Every element type has its own:
 *
 *   bf16   2^-7    8 significand bits (1 sign, 8 exponent, 7 stored)
 *   f16    2^-10   11 significand bits
 *   f32    2^-23   24 significand bits
 *   f64    2^-52   53 significand bits
 *
 * A type that is not one of these four has no element epsilon and reads as 0: a caller that asks
 * about an integer or a boolean is asking the wrong question, and a silent f32 answer would be
 * the one thing this table exists to prevent.
 *
 * This is not the one-rounding relative error bound of `change_precision` (bf16 2^-8 per step,
 * `rewriteErrorBound`): one rounding may land half the spacing away, so that bound is half the
 * machine epsilon for the same type.
 */
double elementEpsilon(type::TypeCode element);

/// The error one operator node may add, in ulps of its element type, from its declaration.
double stepUlps(const NumericSemantics &numeric);

/// The bound of a rule that needs `needs`, has `steps` rounding steps and whose operators
/// declare `declaredUlps` between them (see RewriteErrorBound).
RewriteErrorBound rewriteErrorBound(PermissionMask needs, size_t steps, double declaredUlps);

// ---- Binary algebra (docs/design/operators/properties.cn.md 3)
// -----------------------------------------------------

/**
 * What a binary operator satisfies over one element type, declared beside the reduction laws
 * so that an algebraic rewrite selects operators by these properties and not by name. The
 * properties are about the exact operation: whether regrouping also keeps the bits is
 * `exactAssociative` (wrapping integers) and otherwise needs the policy's reassociate.
 */
struct BinaryLaw {
    /// The element type the law holds for (the scalar itself, or the element of a tensor).
    type::TypeCode element = type::TypeCode::Void;
    bool commutative       = false;
    bool exactAssociative  = false;
    /// The bit pattern, in `element`, of x with `x op neutral == x`; none when there is none.
    std::optional<uint64_t> neutralBits;
    /// The URI of the operator this one distributes over (a multiplication: the addition).
    std::string distributesOver;
    /// The URI of the operator that `x op y` is `x that (-y)` for (a subtraction: the
    /// addition). Empty for the others.
    std::string subtractionOf;

    bool operator==(const BinaryLaw &) const = default;
};

/// The laws of a binary operator, per element type, and how its operands and result map to the
/// element type they are laws about.
struct BinaryAlgebra {
    std::vector<BinaryLaw> laws;
    /// The element type of a value of this type, nullopt when the laws do not speak of it. An
    /// empty function reads a scalar number as its own element type. An elementwise operator over
    /// a tensor says so here: the laws then hold element by element, and a rewrite may only
    /// combine operands of the type of the result (no broadcasting).
    std::function<std::optional<type::TypeCode>(const type::Type *)> elementOf;
    /// The operator is elementwise over aggregates (tensors): a coefficient is a scalar constant.
    bool elementwise = false;
};

/// The arithmetic a range analysis reads off an operator's declaration instead of matching its
/// name or URI. `None` is every operator whose transfer across an interval is not declared.
enum class RangeTransfer : uint8_t {
    None = 0,
    Add,
    Sub,
    Mul,
    Neg,
    Abs,
    Min,
    Max,
    Div,
    Mod,
    FloorDiv,
    FloorMod,
    BitAnd,
    BitOr,
    BitXor,
    Shl,
    Shr,
    Cast,
};

/// How an operator builds a value whose elements are a range of integers from its ordinary
/// operands. `FromBounds` declares the operands are `(start, stop, step)`: the elements are the
/// integers a closed range names, in the direction its step gives. The declaration is what lets a
/// range reader compute the value's element domain without knowing the operator's name.
enum class RangeElements : uint8_t {
    None = 0,
    FromBounds,
};

/// The ordering comparison an operator performs between its two ordinary operands. A range reader
/// states the narrowing a true or false condition gives its operands from this declaration, not
/// from the operator's name. `None` is every operator that is not an ordering comparison.
enum class RangeComparison : uint8_t {
    None = 0,
    Lt,
    Le,
    Gt,
    Ge,
};

// ---- Faults ------------------------------------------------------------------------------

enum class FaultKind : uint8_t {
    DivisionByZero,
    IndexOutOfRange,
    EmptyReduction,
    ConversionRange,
    ShapeMismatch,
    Other,
    /// A draft read or written after its block ended: the draft of an `edit` block is closed at
    /// the block's end, by the commit or by the failure that dropped the draft, and a pass that
    /// moved the handle out of the block reaches a draft that is gone. The storage is not gone --
    /// the recycler owns it -- so the answer a closed draft owes is this fault with the position of
    /// the read or the write, not a dangling read (design page `blocks-as-scopes`, step 2).
    DraftClosed,
};

std::string_view faultKindName(FaultKind kind);

struct FaultSpec {
    FaultKind kind = FaultKind::Other;
    /// The operand whose value triggers the fault (index among the ordinary operands), 0xFF
    /// when none in particular does.
    uint8_t operand = 0xFF;

    bool operator==(const FaultSpec &) const = default;
};

// ---- Definition (docs/internals/operators.cn.md 4)
// ---------------------------------------------------------

/// The value an optional operand has when a call leaves it out (softmax's axis: -1).
using DefinitionDefault = std::variant<int64_t, double, bool>;

/// Where one parameter of a definition function gets its value at a call of the operator.
struct DefinitionParam {
    enum class Kind : uint8_t {
        Norm, // the ordinary operand `operand`
        With, // the with operand `operand`
    };
    Kind kind       = Kind::Norm;
    uint8_t operand = 0;
    /// The value of an optional operand the call leaves out; without one the operand is
    /// required (a call without it is not expanded).
    std::optional<DefinitionDefault> fallback;

    bool operator==(const DefinitionParam &) const = default;
};

/**
 * The definition of an operator (docs/internals/operators.cn.md 4; design principles 8.1: "a
 * definition graph is normative"): a function written in Camel, exported by a library module, that
 * computes exactly what the operator computes: the axis, the numeric stabilization, the accumulator
 * type, every conversion. A kernel, fused or hand-written, must agree with it (bit for bit on
 * the correctly rounded and exact parts; within the declared bound on bounded functions).
 *
 * The library is compiled the first time a definition of it is asked for, in the program's
 * context, and its graphs are kept by the core (camel/runtime/definitions.h). Nothing expands
 * a definition unless a pass or a back end asks to (expandDefinition).
 */
struct Definition {
    /// The library module, by the name a program imports it with ("tensor_definitions"): a
    /// Camel file on the module search path. It imports modules written in C++ only.
    std::string module;
    /// The exported function that is the definition ("softmax").
    std::string function;
    /// One per parameter of the function, in order.
    std::vector<DefinitionParam> params;

    bool operator==(const Definition &) const = default;
};

// ---- Element calls (higher-order operators) ---------------------------------------------------

/// How an operator that calls a function value uses it. The one shape left is the fault boundary:
/// the library's `map`, `filter`, `fold` and `foreach` are written in Camel and are not operators.
enum class ElementShape : uint8_t {
    Isolate, // the function once, with the remaining operands; a fault in it becomes an error
             // value (`attempt`)
};

/**
 * The declaration of an operator that calls the function value it receives (design principles
 * 4.2), in the way `shape` says. Schedulers choose how to run it from this record, not from the
 * operator's name: the function is the first ordinary operand. The operator must be declared
 * `callsGraphs` in its traits, and every such operator has the native implementation (the
 * function-call service, camel/execute/function_call.h) that a scheduler without a fast path for
 * its shape, or the macro evaluator, runs.
 */
struct ElementCalls {
    ElementShape shape = ElementShape::Isolate;

    bool operator==(const ElementCalls &) const = default;
};

// ---- The record --------------------------------------------------------------------------

/**
 * What the operator does besides compute its result (design principles 3.3), derived from its
 * access list (`resources`) and its fault table (`faults`) and never declared on its own
 * (docs/design/operators/record.cn.md, 1). The `OperatorTraits` effect bits are read
 * from this and are not a second declaration.
 *
 *   Pure        its access list is empty: nothing but its arguments decides its result. A read
 *               of a variable is a dependence and is in the list, so an operator that reads a
 *               cell is not pure (`StateOnly`)
 *   StateOnly   it reaches the program's own variables or objects and nothing outside them
 *   Effectful   it reaches a resource outside the program, or declares an external effect
 *   Undeclared  nobody said; the operator is read as effectful (it reads and writes every
 *               resource, `[*, var *]`), and `find` still reports that nobody declared it
 */
enum class Effect : uint8_t { Undeclared, Pure, StateOnly, Effectful };

/// The four answers as the one word each is printed as: "undeclared", "pure", "state",
/// "effectful". There is one spelling of the effect in the process and this is how it reads, so a
/// listing that prints it and a checker that compares a declaration's `pure`/`uses` clause against
/// it cannot be a second statement of the same fact.
std::string_view effectName(Effect effect);

struct OperatorSemantics {
    OperatorKey key;
    /// What the declaration said about the effect where no access list itemizes it: `Pure` when
    /// it declared the empty access list in words (`OperatorTraits::pure`), `StateOnly` for an
    /// operator whose only accesses are the program's own variables, `Effectful` for one that
    /// declares an effect it does not itemize (it reads and writes every resource, design
    /// principles 3.3), `Undeclared` when nobody declared it. It never overrides an access list
    /// that says more: `effect()` reads the list first, and `Pure` is not storable as a claim about
    /// an operator whose list has an access in it.
    Effect declaredEffect = Effect::Undeclared;
    /// Output element i depends only on input elements i (after broadcasting). Also derived
    /// from a declared `binary.elementwise` law, so the two cannot disagree.
    bool elementwise = false;
    /// While it runs, the operator calls function values it received as arguments; also true
    /// for every operator with an `elementCalls` declaration.
    bool callsGraphs = false;
    /// It reads the graphs of the function values it receives instead of only calling them.
    bool readsGraphs = false;
    /// The operator is a macro operator (design principles 9.8): `std::macro` may evaluate a call
    /// of it ahead of time when its arguments are constants. `grad` and `with_grad` are the
    /// macro operators of this repository; a declaration tag is not an operator trait.
    bool macro = false;
    /// The macro operator's expansion is written against its function operand's graph as compiled
    /// (see `OperatorTraits::operandAsCompiled`).
    bool operandAsCompiled = false;
    /// The operator's kernel takes the with-arguments of a call after the ordinary ones, as one
    /// list (`kernelArgumentsOf`): a fact about the kernel's argument order, not about the
    /// language, where the graph keeps a with-argument on its own edge. `reshape<shape>(x)` is
    /// the kernel's `(x, shape)`.
    bool withAfterNorm = false;
    /// The index semantics (camel/core/index_semantics.h): the instance of one call. Empty when
    /// not declared: the operator reads its operands whole and writes its result whole, and
    /// nothing is known about which elements depend on which.
    InstantiateFn indexing;
    /// The reduction laws its instances name (IndexedInstance::law indexes this list): one
    /// per element type the operator reduces over, since the same operation is a different law
    /// on another type (docs/design/operators/properties.cn.md 4).
    std::vector<ReductionLaw> laws;
    NumericSemantics numeric;
    /// The binary laws (section 7b); nullopt: not a binary operator the laws speak of.
    std::optional<BinaryAlgebra> binary;
    /// The range transfer a declaration states; None when it declares none.
    RangeTransfer range = RangeTransfer::None;
    /// The ordering comparison a declaration states; None when it is not an ordering comparison.
    RangeComparison comparison = RangeComparison::None;
    /// The element range a declaration states for a value it builds; None when it declares none.
    RangeElements rangeElements = RangeElements::None;
    /// A higher-order operator's use of the function it calls; nullopt: not one.
    std::optional<ElementCalls> elementCalls;
    /// The faults the operator can raise. nullopt: not declared, the operator's mayFault trait
    /// decides ("may fault, anyhow"). An empty list: the operator never decides to fail itself —
    /// together with purity that is what makes a node freely schedulable
    /// (docs/design/evaluation/resources.cn.md docs/design/graph-model/model.cn.md 5.2), so moving
    /// the node past another effect does not reorder a failure. It does not promise that the
    /// process cannot run out of memory: that limit is the host's, reported at the process boundary
    /// as RuntimeDiag::MemoryExhausted, and it belongs to no operator.
    std::optional<std::vector<FaultSpec>> faults;
    /// The resources (camel/core/resource_semantics.h). nullopt: not declared, read
    /// conservatively from the traits (conservativeResources): a pure operator touches none;
    /// any other reads and writes every operand and may return any of them.
    std::optional<ResourceSpec> resources;
    /// The definition graph (docs/internals/operators.cn.md 4), nullopt when the operator has none.
    std::optional<Definition> definition;
    /// Its calls may be evaluated ahead of time and their results kept as values: the compiler
    /// and the passes may fold them, move them, merge them with an identical call and drop them
    /// when nothing uses them. False for an operator that must run where the program writes it,
    /// though running it has no effect: its result holds functions the collector does not trace
    /// (a rule's sides), or installing it is what the declaration means (a `fact`). A
    /// separate fact from the effect, because the two questions are different: whether running
    /// the call changes anything outside the program, and whether a pass may answer it instead.
    bool foldable = true;
    /// Its result is a value it creates and hands to its holder alone, which the program may write
    /// (operator_table.h, OperatorTraits::freshResult): a loop state's private copy is the value
    /// `:struct/copy_arr` exists to make, and the rounds append to it in place. A pass therefore
    /// may not put a constant in the place of a call of it -- a constant is one value every run of
    /// the graph shares, so the write would carry one run's state into the next (design principles
    /// 14.5). Not the same fact as `foldable`, and not "the result allocates": an allocated value
    /// nothing writes in place may be folded like any other.
    bool freshResult = false;
    /// Running a call of it may not end (operator_table.h, OperatorTraits::mayNotTerminate):
    /// a plain operator says nothing and ends; a block over a body with a loop or a recursive call
    /// states it, and the fact layer's termination term reads it instead of a constant.
    bool mayNotTerminate = false;
    /// A call of it does not answer where it is written: the node that holds it registers the wait
    /// with the runtime's table, the walk stops at it, and the node is complete when the arrival
    /// comes (design principles 3.3; docs/reference/evaluation.cn.md 10.2, "the wait belongs to the
    /// runtime"). A walk that can stop (std::prl's linear walkers) treats the node as `Wait`; the
    /// structured path refuses a graph that holds one; the back ends that run a call to its end
    /// (std::nvm, std::fvm, std::jit) still call the kernel, and the node's completion is the
    /// kernel's return. A declaration that says nothing reads as **not** deferred -- the
    /// conservative direction: a plan that stopped at an ordinary operator would cut a graph where
    /// nothing ever arrives.
    bool arrivesLater = false;
    /// Its kernel may run outside the GC region of the thread that calls it: one long native
    /// computation that reads and writes only the bytes of `mm::Block`s -- data the type system
    /// proved holds no reference to a Camel object, and that the block space never moves -- and
    /// that allocates nothing while it runs. A cooperative collection runs only while every
    /// thread is outside its region, so a kernel that holds one for as long as it computes is
    /// what makes a collector give up (mm/native_kernel.h). The kernel still decides, call by
    /// call, whether the values it was handed qualify (an array whose bytes are inline in the
    /// object moves with it and must stay inside); this fact says the declaration allows the
    /// question to be asked. False -- the default -- keeps the call inside the region, which is
    /// what every kernel did before this fact existed.
    bool outsideRegionKernel = false;

    // ---- The effect, derived (docs/design/operators/record.cn.md 1) ----------------------

    /// The effect, read from the access list and the fault table (see `Effect`). A declared
    /// `Effectful` that the list does not itemize still counts as one: a module that has not
    /// itemized its accesses yet says at least that they exist.
    Effect effect() const;
    /// The fact a debug observation is known by (design principles 3.1;
    /// docs/design/evaluation/resources.cn.md 3): its whole semantic touch is an observed write,
    /// with no other access, allocation, external effect or function operand. Derived from the
    /// declared resources and never declared beside them; the debug channel is readable by nobody
    /// in the language, so the semantic layer has nothing to see. Being passive means the
    /// observation may run only when its value inputs are already computed and the region it stands
    /// in already runs; it never makes a computation run. It is also why a discarded observation is
    /// not an unused pure result and why no pass may recompute it.
    bool passiveObservation() const;
    /// It reaches a resource outside the program: `externalEffect`, an access whose resource is
    /// not one of the program's own variables or objects, or a declaration that says so without
    /// itemizing it. An operator nobody declared is external (the conservative reading).
    bool external() const;
    /// It **writes** a resource a running region owes (design principles 3.1, 3.3): an access whose
    /// mode writes and whose resource is either one that reaches outside the program or a `Handle`
    /// (a `Ref` the program owns -- its reader may stand in a graph this one cannot see, so "no
    /// reader here" proves nothing), or the conservative reading of an operator that declares no
    /// effect at all and of one that says an effect exists without itemizing an access -- 3.3's
    /// "写全局资源", which is a write. `Variable` is not one of them: assigning to a `var` is not
    /// an effect. This is the narrower half of `external()`, and the two are asked by different
    /// readers: "does anything outside see it" (the effect summary) and "does the region that runs
    /// it owe its running" (the region's roots, camel/runtime/region_roots.h). Reading `console` or
    /// `env` is the first without being the second; writing a `Ref` is the second without being the
    /// first.
    ///
    /// The test itself is `sem::writesForTheRegion` (resource_semantics.h): a declaration is
    /// stated as the signature a measured body also gives (`signatureOf`), so a declaration and a
    /// measurement cannot disagree about what a write is.
    bool writesForTheRegion() const;
    /// It can raise a fault. The fault table decides: a declared empty table is an operator with
    /// no fault path at all, and an operator that declares none may fault (design principles
    /// 3.3). It is the one place the fault fact lives: the traits and the may-fault reading of
    /// a node both come here.
    bool mayFault() const { return !faults || !faults->empty(); }
    /// The access list: the accesses the operator declares, or -- for one that declares none --
    /// the conservative reading, a read-modify-write of the global resource (`[*, var *]`, design
    /// principles 3.3). What an effect analysis reads, and what `camel inspect --ops` prints, so a
    /// declaration and its reader cannot mean two different lists.
    std::vector<ResourceAccess> accessList() const;
};

} // namespace camel::core::sem
