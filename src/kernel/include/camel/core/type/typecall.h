// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Types computed from types at compile time (design principles 7.6): a type function is
 * written with `type` and called with `F<...>` in a type position, and its body is a type
 * expression, a `match type` among them.
 *
 *   - `TypeCallType` is a type function application whose evaluation is deferred: a primitive
 *     such as `PayloadOf<T>`, `KeyOf<T>` or `ValueOf<T>` (the library declares those without a
 *     body), or a source type function applied to an argument that is still a type variable. The
 *     latter keeps its declaration as the first, internal parameter until the argument's type is
 *     known.
 *   - `MatchTypeType` is a `match type` in a type position: the subject, and for each case the
 *     shapes and identities it selects and the type it gives.
 *
 * While an argument or the subject is still a type variable, the application stays a type of its
 * own, and the type-variable algebra descends through it like any other type application. When
 * everything is concrete, which is when the variables of a generic instance are bound, the front
 * end replaces it by the type it computes. One that stays unevaluated with
 * concrete arguments (`ElementOf<int>`, a `match type` no case selects) is reported where the
 * type is used.
 */

#pragma once

#include "camel/core/type/other.h"
#include "camel/core/type/typevalue.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::type {

class TypeFunctionType;

class TypeCallType final : public OtherType {
  public:
    static TypeCode typeCode();
    static TypeCallType *create(
        std::string_view name, std::span<Type *const> arguments,
        std::span<const TypeValue> values = {});
    /// A source type function kept with its arguments until they are concrete, and with the
    /// compile-time values the use gives (`Pair<typeof e, const true>`): a value a deferred
    /// application keeps is part of what it says, so two applications that differ only in a value
    /// are two types.
    static TypeCallType *makeTypeFunctionCall(
        TypeFunctionType *function, std::span<Type *const> arguments,
        std::span<const TypeValue> values = {});
    /// A type function application whose function is still a type variable (`type Map<F, T> =
    /// F<T>`): the substitution that binds `F` to the type function evaluates it (design principles
    /// 7.6).
    static TypeCallType *makeVariableApplication(Type *function, std::span<Type *const> arguments);

    /// A type function a module computes: given the concrete argument types it answers the type, or
    /// nullptr with `error` set when it does not accept them.
    using TypeFunctionEvaluator =
        std::function<Type *(std::span<Type *const> arguments, std::string &error)>;
    /// Files the evaluator of the type function `name`, beside the primitive ones. The module that
    /// can answer the type (the transforms module answers `Jvp<F>` and `Vmap<F>`) registers it when
    /// it is loaded, so the type a program writes and the type the transform builds are one
    /// definition. A name registered twice keeps the latest evaluator.
    static void registerTypeFunction(std::string_view name, TypeFunctionEvaluator evaluator);
    /// A type function that reads compile-time values as well as types (`Match<[rules]>`): given
    /// the concrete type arguments and the values in the order the declaration writes them, it
    /// answers the type, or nullptr with `error` set. `context` is the context the type is
    /// evaluated in; a record the value names (`Match`) belongs to that context's table, so the
    /// evaluator is handed the context instead of reading one out of the value's key. Registered
    /// beside the type-only evaluators; a type function whose application keeps values reaches
    /// this one through `evaluateWithValues`.
    using ValueTypeFunctionEvaluator = std::function<Type *(
        std::span<Type *const> arguments, std::span<const TypeValue> values,
        camel::core::context::Context *context, std::string &error)>;
    static void
    registerValueTypeFunction(std::string_view name, ValueTypeFunctionEvaluator evaluator);
    /// The type a registered value function computes from concrete arguments and values in
    /// `context`; nullptr with `error` set when no such function is registered or it does not
    /// accept them.
    static Type *evaluateWithValues(
        std::string_view name, std::span<Type *const> arguments, std::span<const TypeValue> values,
        std::string &error, camel::core::context::Context *context = nullptr);
    /// Whether a module registered a value evaluator under `name`. A declaration without a body
    /// that leaves value parameters to a module (`Jvp<F, m>`) is answered only where that module
    /// is loaded; both the declaration's use and its application ask this one question.
    static bool hasValueTypeFunction(std::string_view name);
    /// The type the function computes from concrete arguments; nullptr with `error` set when it
    /// does not accept them.
    static Type *
    evaluate(std::string_view name, std::span<Type *const> arguments, std::string &error);

    const std::string &name() const { return *name_; }

    /// The compile-time values this application keeps, in the order the declaration writes them;
    /// empty when it was applied to types only (`f32[3]` is an array, not an application).
    std::span<const TypeValue> valuesSpan() const {
        return values_ != nullptr ? std::span<const TypeValue>(values_, valueCount_)
                                  : std::span<const TypeValue>();
    }

    /// The type a deferred application computes once the values it waits for are known: the
    /// declaration it holds (`makeTypeFunctionCall`) applied to the type arguments it keeps and to
    /// `values`, in the order the declaration writes its value parameters. A number reaches the
    /// body where an extent stands; a bool reaches it as the answer of a case's guard, which the
    /// build gives while the case is selected (`typevar.h`, `typeCaseGuardEvaluator`). `context`
    /// is the context the type is evaluated in (see `ValueTypeFunctionEvaluator`). Null when this
    /// is not a deferred application, or when the declaration does not accept the arguments.
    Type *evaluateWithValues(
        std::span<const TypeValue> values, camel::core::context::Context *context = nullptr) const;

    /// Type packs (design principles 7.6, program transforms): a pack is the application
    /// `$pack<T1, T2, ...>` of its members, what `ParamsOf<F>` and `WithOf<F>` compute and what a
    /// pack variable (`A` of `::<..A>`) is bound to; `..E` written in a type is the application
    /// `$expand<E>`, which becomes one member per element of the packs `E` uses when they are
    /// bound (substituteTypeVars). `$lengths:...` is what an expansion becomes when the packs it
    /// uses have different lengths, and stays so to be reported where the type is used.
    static TypeCallType *makePack(std::span<Type *const> members);
    static TypeCallType *makeExpand(Type *pattern);
    static TypeCallType *makeLengthMismatch(const std::string &description);
    static bool isPack(const Type *type);
    static bool isExpand(const Type *type);
    /// The members of a pack, or of nothing when `type` is not one.
    static std::span<Type *const> packMembers(const Type *type);

    bool typeArguments() const override { return true; }
    std::string toString() const override;
    /// `toString` with every type argument named by its identity text (`typeIdentityText`): a
    /// pack or an application whose member is a named type of one module does not read like the
    /// same name of another module.
    std::string identityText() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    bool equals(Type *type) const override;
    bool assignableFrom(Type *sourceType) const override;
    CastSafety castSafetyFrom(Type *sourceType) const override;
    OtherType *cloneWithParams(std::span<Type *const> params) const override;

  private:
    TypeCallType(
        const std::string *name, size_t paramCount, Type **params, size_t valueCount,
        TypeValue *values)
        : OtherType(typeCode(), paramCount, params), name_(name), valueCount_(valueCount),
          values_(values) {}

    /// A copy of `values` in the space a type lives in, like `OtherType::copyParams`.
    static TypeValue *copyValues(std::span<const TypeValue> values);

    const std::string *name_;
    size_t valueCount_ = 0;
    TypeValue *values_ = nullptr;
};

/// The guard of a `match type` case (`case pattern when predicate => ...`), as the type layer
/// holds it: what the predicate says, and the two handles the build that answers it reads. The
/// type system reads the first two fields only, and answers the predicate through the evaluator
/// the build installs (`typevar.h`, `typeCaseGuardEvaluator`), because a predicate is an ordinary
/// Camel function and running one is the compiler's business, not the type layer's (design
/// principles 7.5).
struct TypeCaseGuard {
    /// Where the condition is written: the module whose names the predicate may call. Part of the
    /// guard's identity, because the same words in two modules may name two different functions.
    std::string module;
    /// The condition as written: part of the guard's identity, and what `toString` prints.
    std::string text;
    /// The compiler's tree of the condition, and the compiler's module it was read from. `void`
    /// and not owning, so that this header stays a type header: they point into the build that
    /// wrote the case, and only the evaluator casts them back. They are not identity: a build
    /// that does not hold that tree cannot answer the guard, and says so rather than read it.
    const void *condition = nullptr;
    const void *context   = nullptr;
};

/// What the type layer identifies a guard by: its content -- the module it is read in and the
/// predicate as written -- interned by value (`TypeTable::internText`), so that two guards that
/// say the same thing have one word and two that say different things never do. Not an address:
/// where a guard happens to live in memory says nothing about what it means, while one address
/// can be handed to a second object and one meaning cannot. This is a word in an intern key and
/// not a type id, so `kNoTypeId` plays no part in it: an interned text is never null for a guard
/// that writes a predicate, and a guard that writes none does not exist (`typeCaseGuardOf`).
uintptr_t typeCaseGuardKey(const TypeCaseGuard &guard);

/// One case of a `match type` in a type position.
struct MatchTypeArm {
    /// The shapes the case names, as bits numbered like `TypeCaseKind` (Struct 0, Tuple 1,
    /// Wildcard 3, Func 4, Array 6, Nullable 7, Fallible 8, Map 9, Set 10). Bit 2 is not used:
    /// it belonged to the retired shape word `#leaf`.
    uint16_t shapes = 0;
    /// The types the case names by identity.
    std::vector<Type *> identities;
    /// The tags the case names (`case #leaf`), in the order written after the shapes. A tag is
    /// not a shape -- a mask of bits cannot hold a name -- and whether a type carries one is the
    /// declaration's fact, which the type layer does not read: the build answers it
    /// (`typeCaseTagEvaluator`).
    std::vector<std::string> tags;
    /// The patterns the case writes to take a type pack apart, one for each alternative of `|`
    /// (`case (W, ...Rest)`): a tuple type whose members are the pattern's members and whose last
    /// one is `...Rest` (design principles 7.6, where a type pack takes apart the same way a value
    /// pack does). Such a case selects a pack whose members the pattern fits, and the names it
    /// writes stand for those members. The head of a pack is this pattern in the standard library
    /// and nothing else (`stdlib/types.cml` declares it as a `match type`).
    std::vector<Type *> packPatterns;
    /// The patterns the case writes to take an *array* type apart, one for each alternative of `|`
    /// (`case E[...Dims]`, `case E[...]`): an array type with no extent before its dimensions pack
    /// whose element type is the name the case binds (an array whose first dimension is an array
    /// is still one array, so `E` is that element and `Dims` the dimensions after it).
    ///
    /// The two spellings select the two things a shape states. A *named* pack (`case E[...Dims]`)
    /// binds the dimensions themselves, so it selects an array whose rank is stated: the name
    /// stands for the dimensions as a dimension pack, and, where an extent is written, for how
    /// many there are -- what `ShapeOf<T>` needs (`int[Dims]` is `int[<the rank>]`). An
    /// *anonymous* pack (`case E[...]`) is the open rank: the value's rank is not stated, so there
    /// is nothing to bind and nothing to count. Design principles 7.4: `T[...]` is the type of
    /// every rank, and a dimension pack is the dimensions a type does not name.
    std::vector<Type *> arrayPatterns;
    /// The guard the case writes, or null. A case is selected when its pattern matches *and* its
    /// guard holds; one whose guard does not hold selects nothing and the case after it is tried.
    std::shared_ptr<const TypeCaseGuard> guard;
    /// The type the case gives.
    Type *result = nullptr;
};

/// The shapes a concrete type has, as the bits of `MatchTypeArm::shapes`: Struct or Tuple or
/// Wildcard, and the others it is. A type that is neither a structure nor an ordinary tuple
/// carries no bit of its own: being a leaf is a tag the declaration states, and a case that names
/// it asks the build (design principles 9.2).
uint16_t typeShapeBits(const Type *type);

class MatchTypeType final : public OtherType {
  public:
    static TypeCode typeCode();
    static MatchTypeType *create(
        Type *subject, std::span<const MatchTypeArm> arms,
        std::span<const std::pair<std::string, Type *>> pendingGuardBindings = {});

    Type *subject() const { return params_[0]; }
    size_t armCount() const { return shapes_.size(); }
    uint16_t armShapes(size_t arm) const { return shapes_[arm]; }
    std::span<Type *const> armIdentities(size_t arm) const;
    /// The tags the case names (`case #leaf`); empty when it names none. They are part of what
    /// the case says: two cases alike but for the tag are two cases, in the intern key, in
    /// `toString` and in `mangle`.
    std::span<const std::string> armTags(size_t arm) const;
    /// The patterns the case writes to take a pack apart; empty when it writes none.
    std::span<Type *const> armPackPatterns(size_t arm) const;
    /// The patterns the case writes to take an array type apart; empty when it writes none.
    std::span<Type *const> armArrayPatterns(size_t arm) const;
    Type *armResult(size_t arm) const;
    /// The guard the case writes, or null when it writes none.
    const std::shared_ptr<const TypeCaseGuard> &armGuard(size_t arm) const {
        static const std::shared_ptr<const TypeCaseGuard> kNone;
        return arm < guards_.size() ? guards_[arm] : kNone;
    }
    /// The names one case binds: what its patterns write for the subject's members -- the element
    /// type and the dimensions of an array pattern, the members and the rest of a pack pattern.
    /// They stand for what the case reached and are not type variables of the type the `match
    /// type` is part of (typevar.cpp `collectTypeVars`).
    void armBoundNames(size_t arm, std::vector<std::string> &names) const;

    /// The type arguments a case's guard was waiting for. A guard is written in the type function's
    /// own body, so the type it reads is a parameter of that function (`case _ when
    /// is_numeric::<T>` in `ShapeOf<T>`); the substitution that binds the parameter is the one that
    /// would run the predicate, and while no evaluator is installed it cannot. Those bindings are
    /// kept with the match instead of being dropped, and the build that runs the predicate asks the
    /// guard about them (typevar.cpp, `typeCaseGuardEvaluator`).
    std::span<const std::pair<std::string, Type *>> pendingGuardBindings() const {
        return std::span<const std::pair<std::string, Type *>>(
            pendingGuardBindings_.data(),
            pendingGuardBindings_.size());
    }
    /// This match with its params substituted and those bindings merged into the ones it waits for
    /// already: a name it has keeps its type, because a guard's answer is an answer about the
    /// subject, and two matches with one subject mean one thing by one name.
    MatchTypeType *withPendingGuardBindings(
        std::span<Type *const> params,
        std::span<const std::pair<std::string, Type *>> pending) const;

    bool typeArguments() const override { return true; }
    std::string toString() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    bool equals(Type *type) const override;
    bool assignableFrom(Type *sourceType) const override;
    CastSafety castSafetyFrom(Type *sourceType) const override;
    OtherType *cloneWithParams(std::span<Type *const> params) const override;

  private:
    MatchTypeType(
        std::vector<uint16_t> shapes, std::vector<uint32_t> identityCounts,
        std::vector<uint32_t> packCounts, std::vector<uint32_t> arrayCounts,
        std::vector<uint32_t> tagCounts, std::vector<std::string> tags, size_t paramCount,
        Type **params, std::vector<std::shared_ptr<const TypeCaseGuard>> guards = {},
        std::vector<std::pair<std::string, Type *>> pendingGuardBindings = {})
        : OtherType(typeCode(), paramCount, params), shapes_(std::move(shapes)),
          identityCounts_(std::move(identityCounts)), packCounts_(std::move(packCounts)),
          arrayCounts_(std::move(arrayCounts)), tagCounts_(std::move(tagCounts)),
          tags_(std::move(tags)), guards_(std::move(guards)),
          pendingGuardBindings_(std::move(pendingGuardBindings)) {}

    size_t firstParamOf(size_t arm) const;
    /// The position in `tags_` of the first tag of `arm`.
    size_t firstTagOf(size_t arm) const;
    /// The arms, rebuilt from the params at their positions: the params a `cloneWithParams` was
    /// given, or this type's own.
    std::vector<MatchTypeArm> armsFrom(std::span<Type *const> params) const;

    std::vector<uint16_t> shapes_;
    std::vector<uint32_t> identityCounts_;
    std::vector<uint32_t> packCounts_;
    std::vector<uint32_t> arrayCounts_;
    /// One entry per case: how many tags it names, and the names themselves, one case after
    /// another. A tag is a name and not a type, so the params cannot hold it.
    std::vector<uint32_t> tagCounts_;
    std::vector<std::string> tags_;
    /// One entry per case: the guard it writes, or null. Kept beside the params because a guard is
    /// not a type: it is the compiler's tree of a predicate (`TypeCaseGuard`).
    std::vector<std::shared_ptr<const TypeCaseGuard>> guards_;
    /// What a guard waits for when the match could not be settled where its parameters were bound.
    /// Not part of the match's identity: the subject says which application this is, and the
    /// bindings a guard reads come from that application (`create`).
    std::vector<std::pair<std::string, Type *>> pendingGuardBindings_;
};

/// The type a type expression gives where its body fails (`static error "…"` in a type position:
/// design principles 7.6, reference/types.cn.md 8.3): the text the library wrote, and the type
/// functions whose evaluation reached the failure, innermost first. It is the type a body or a
/// case carries while it has not been selected yet; the place a program asks for an application
/// reports it (`SemanticDiag::StaticError`) with that chain. It is the type of no value and admits
/// no cast.
class StaticErrorType final : public OtherType {
  public:
    static TypeCode typeCode();
    /// `functions`: the applications that reached the failure, innermost first, each named the way
    /// the application is written (`Leaf<bool>`).
    static StaticErrorType *
    create(std::string_view message, std::vector<std::string> functions = {});

    const std::string &message() const { return message_; }
    /// The applications whose evaluation reached this failure, innermost first.
    const std::vector<std::string> &functions() const { return functions_; }
    /// This failure reached through the application `function`: the same failure with the
    /// application added to the chain. One already reached through that application is itself.
    StaticErrorType *withFunction(std::string_view function) const;

    bool typeArguments() const override { return false; }
    std::string toString() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    bool equals(Type *type) const override;
    bool assignableFrom(Type *sourceType) const override;
    CastSafety castSafetyFrom(Type *sourceType) const override;
    OtherType *cloneWithParams(std::span<Type *const> params) const override;

  private:
    StaticErrorType(std::string message, std::vector<std::string> functions)
        : OtherType(typeCode(), 0, nullptr), message_(std::move(message)),
          functions_(std::move(functions)) {}
    std::string message_;
    std::vector<std::string> functions_;
};

/// The failure `type` is, or the first one inside it: an array's or stream's element, a tuple's
/// members, a named struct's arguments, an unnamed struct's fields, a function type's parameters
/// and result, or an application's arguments. A `match type`'s cases are not searched (the case the
/// subject does not select is not part of the type), nor is a deferred application: its value is
/// the type it computes, which the place that evaluates it reads. Null when `type` holds none.
const StaticErrorType *findStaticErrorType(const Type *type);

/// Whether `type` is a `static error` or holds one, a `match type`'s case results included: a
/// type whose value (or one of whose cases) is a failure, so that an application of it under type
/// variables may reach the failure once they are bound. A deferred application is not looked into:
/// evaluating it is what computes its result. `findStaticErrorType` reports a failure a type is
/// now; this asks whether one may appear.
bool mayYieldStaticError(const Type *type);

/// The failure itself reached through the application `function`: a `static error` type gets the
/// application added to its chain, and any other type is returned unchanged (a failure inside a
/// composite keeps the chain its own evaluation gave it).
Type *annotateStaticErrorApplication(Type *type, std::string_view function);

/// Whether a type computed from types (a primitive application or a `match type`) occurs
/// anywhere in `type`. A failure counts: it is not a type a value can have.
bool containsTypeCall(Type *type);

/// Whether `type` holds a `match type` whose case a guard decides, or one whose tag only a build
/// can answer, so that selecting that case waits for that answer. The module tree builds types
/// before the build that runs Camel predicates and reads declarations' facts, so a type that waits
/// here is settled later by whoever installs the evaluator (`typevar.h`, `typeCaseGuardEvaluator`,
/// `typeCaseTagEvaluator`); a caller must not report it as a type no case takes. The walk is over
/// the type's structure and stops at the first such case: what it answers is the type's own
/// content, so no two builds and no two orders of compiling can answer it differently.
bool containsGuardedTypeMatch(Type *type);

/// What stays unevaluated in `type` although its arguments are concrete, said for a diagnostic:
/// `what` is the application (`ElementOf<int>`, `match type int {...}`) and `why` the reason
/// (`int is neither an array nor a set`, `no case selects int`). False when nothing of the kind is
/// left.
bool describeUnevaluatedTypeCall(Type *type, std::string &what, std::string &why);

/// A type function application as the declaration and every use write it: its name, its type
/// arguments in written order, then its compile-time values in the order of the declaration's value
/// parameters (`Leaf<bool>`, `Buf<f32, const 4>`). A compile-time value is written with `const`, a
/// static value (`Match<[rules]>`) as itself, and a value the application still waits for with the
/// name the use gave (`Buf<T, const n>`). The `static error` chain, the build's report of a
/// concrete application and `describeTypeWithValues` all ask here, so one application has one
/// spelling.
std::string writtenApplicationText(
    std::string_view name, std::span<Type *const> types, std::span<const TypeValue> values);

/// The type as a report names it: an application's values are written the way the source writes
/// them (`Out2<int, const true>`), and a type that keeps none says what `toString` says. The
/// `const` is not in `TypeCallType::toString` -- every other report shares that text -- so a report
/// that shows a reader the type their source wrote asks here rather than changing what everything
/// prints.
std::string describeTypeWithValues(const Type *type);

} // namespace camel::core::type
