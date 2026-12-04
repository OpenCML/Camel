// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Derivative metadata of operators and types.
 *
 * Differentiation is not part of the core: an autodiff engine is an ordinary
 * package operator that rewrites graphs (see modules/autodiff). What the core
 * provides is the neutral place where the owners of operators and types
 * publish how they differentiate, so that any engine can use them and no
 * engine has to know the modules:
 *
 *   - a reverse-mode rule (vector-Jacobian product) per operator URI, written
 *     against the abstract VjpBuilder the engine implements;
 *   - a tangent space per type code: the tangent type of a value, how two
 *     tangents add, and what the zero tangent is.
 *
 * Composite types (structs, tuples, arrays) have no entry: the two questions
 * below derive their answers from their element types. Which of the two a
 * caller asks is decided by *who the answer is for*, not by the aggregate's
 * shape:
 *
 *   - `gradientTypeOf` answers for the user: the gradient type of the
 *     parameter `P` a `grad`/`with_grad` call differentiates, which is what the
 *     call hands back and what `grad of P` names. A number and a boolean are
 *     their own gradient (the value zero), a `string` and a function have none,
 *     and a struct or a tuple has one exactly when every member has, the
 *     member's gradient standing in its place -- a discrete member (`i64[..]`,
 *     an integer scalar) is kept at its own type and its gradient is the zero
 *     of that shape and element type, so the parameter tree and the gradient
 *     tree pair structurally. A struct and a tuple answer by the same rule.
 *   - `machineryTangentTypeOf` answers for the machinery: the tangent of a
 *     value the transform itself carries (a loop's state, a captured tuple, an
 *     aggregate on the reverse tape). The user never sees those, and only the
 *     members that need a gradient are kept, a discrete member and a function
 *     member being dropped. That is an implementation choice, not a language
 *     rule; see `keepsInTangent` in src/core/derivative.cpp.
 *
 * The builtin scalar
 * operators and types register here from the builtin module; tensor, nn and
 * math register their own when loaded.
 */

#pragma once

#include "camel/core/index_semantics.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"
#include "camel/runtime/node_kind.h"

#include <deque>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace camel::core {

using vjp_node_t = camel::runtime::gc_node_ref_t;

/// The graph a rule emits its backward computation into. Node handles name values of that graph:
/// primal values (a call's inputs and output) as well as nodes the rule added.
class VjpBuilder {
  public:
    virtual ~VjpBuilder() = default;

    /// Static type of a node.
    virtual type::Type *nodeType(vjp_node_t node) const = 0;
    /// The value of a node that is a compile-time constant.
    virtual std::optional<slot_t> staticValueOf(vjp_node_t node) const = 0;
    /// A constant node.
    virtual vjp_node_t addStatic(slot_t value, type::Type *type) = 0;
    /// An operator node with the given norm inputs. The operator is resolved by URI when the
    /// graph runs.
    virtual vjp_node_t
    addOper(type::Type *type, std::string_view uri, std::span<const vjp_node_t> normInputs) = 0;
    /// The same, carrying `attrs` (for example the forward node's `tensor.kernel` choice) to the
    /// emitted node. The default keeps the attributes away, so a rule that has none behaves as
    /// before; an engine that stores attributes overrides it.
    virtual vjp_node_t addOper(
        type::Type *type, std::string_view uri, std::span<const vjp_node_t> normInputs,
        camel::core::attr::AttrSetId attrs) {
        (void)attrs;
        return addOper(type, uri, normInputs);
    }
    /// Marks `members` as one fusion group named `name` under the library's attribute `key`
    /// (design principles 9.6: the group is an attribute of the nodes, the operators stay the
    /// program's). A rule calls it after it emitted a chain of operators that one kernel can run
    /// in a single pass, so the graph records the chain where it was built. The default does
    /// nothing: an engine without a place for groups still differentiates, and the nodes run one
    /// by one.
    virtual void markFusionGroup(
        camel::core::attr::AttrKey key, std::string_view name,
        std::span<const vjp_node_t> members) {
        (void)key;
        (void)name;
        (void)members;
    }
    /// Element `index` of an aggregate (tuple or struct) node. Rules for operators returning
    /// several values use it to read the gradient of one result and to hand one gradient of a
    /// multi-result gradient operator to each input.
    virtual vjp_node_t addAccess(vjp_node_t aggregate, size_t index);
    /// A branch whose value is the arm `condition` selects: `condition` is a boolean node,
    /// `armCount` the number of arms, and `armValue` is called once per arm with the arm's index
    /// and answers that arm's result. The nodes it adds belong to the arm it was called for.
    ///
    /// The node kind is the one the graph already has -- a branch of arms, which a program writes
    /// as `if` (design principles 3) -- so a rule that must choose between two values, such as
    /// which of two operands a maximum took, states the choice instead of approximating it with
    /// arithmetic: no operator is added for it, and no arm runs before the condition picks it.
    ///
    /// The default answers `kInvalidNodeRef`: an engine with no branch to emit still
    /// differentiates every rule that does not need one.
    virtual vjp_node_t addBranch(
        type::Type *type, vjp_node_t condition, size_t armCount,
        const std::function<vjp_node_t(size_t arm)> &armValue) {
        (void)type;
        (void)condition;
        (void)armCount;
        (void)armValue;
        return camel::runtime::kInvalidNodeRef;
    }
    /// Gradient accumulated so far for a node, if any.
    virtual std::optional<vjp_node_t> gradientOf(vjp_node_t primal) const = 0;
    /// Adds `gradient` to the gradient of `primal`. Ignored for values without a tangent space.
    virtual void accumulateGradient(vjp_node_t primal, vjp_node_t gradient) = 0;
    /// Adds `gradient` to the gradient of member `index` of the aggregate `primal`, without
    /// forming the aggregate's whole gradient: the members nobody wrote stay the zero the
    /// accumulator produces when the whole gradient is read. A rule that knows which member of an
    /// aggregate it contributes to asks for this first, so that reading one member does not build
    /// the gradient of every other one; `false` says the builder keeps no member-wise gradient,
    /// and the caller then hands the whole aggregate over -- the same sum, written out.
    virtual bool accumulateMemberGradient(vjp_node_t primal, size_t index, vjp_node_t gradient) {
        (void)primal;
        (void)index;
        (void)gradient;
        return false;
    }
    /// True when a differentiated input flows into `node`, so a gradient reaching it must be
    /// carried back. False for a compile-time constant and for anything computed from data
    /// alone. A rule uses it to tell an input whose contribution has to be returned from one
    /// that is a constant: the two have the same type and the same shape.
    virtual bool isActive(vjp_node_t node) const = 0;

    vjp_node_t addStaticFloat(double value);
};

using tangent_node_t = camel::runtime::gc_node_ref_t;

/// The graph a forward rule emits its tangent computation into, the forward-side counterpart of
/// `VjpBuilder`: the same three things are asked of it, and a rule written against one reads the
/// same way as a rule written against the other.
///
///   - construction: `addStatic`, `addOper`, `addAccess` build the nodes a rule's answer is made
///   of;
///   - accumulation: `accumulateTangent` adds a contribution to a value's tangent, which is what
///     every rule does to its inputs' tangents and what a rule that shares a node does to one node
///     twice;
///   - the common operations: `tangentOf` reads a value's tangent so far, `zeroTangentOf` the zero
///     of its tangent space, and `isActive` tells a value a differentiated input flows into from a
///     constant of the same type.
///
/// A forward rule computes the tangent of its call's result from the call's inputs and their
/// tangents; nothing here reads a gradient, because there is none to read.
class TangentBuilder {
  public:
    virtual ~TangentBuilder() = default;

    /// Static type of a node.
    virtual type::Type *nodeType(tangent_node_t node) const = 0;
    /// The value of a node that is a compile-time constant.
    virtual std::optional<slot_t> staticValueOf(tangent_node_t node) const = 0;
    /// A constant node.
    virtual tangent_node_t addStatic(slot_t value, type::Type *type) = 0;
    /// An operator node with the given inputs. The operator is resolved by URI when the graph runs.
    virtual tangent_node_t
    addOper(type::Type *type, std::string_view uri, std::span<const tangent_node_t> normInputs) = 0;
    /// Element `index` of an aggregate (tuple or struct) node.
    virtual tangent_node_t addAccess(tangent_node_t aggregate, size_t index);
    /// Adds `tangent` to the tangent of `primal`. Ignored for values without a tangent space.
    virtual void accumulateTangent(tangent_node_t primal, tangent_node_t tangent) = 0;
    /// The tangent `primal` carries so far, if any: a value a differentiated input flows into has
    /// one, a constant does not.
    virtual std::optional<tangent_node_t> tangentOf(tangent_node_t primal) const = 0;
    /// The zero tangent of `primal`'s tangent space, as a node a rule can use as a value.
    virtual tangent_node_t zeroTangentOf(tangent_node_t primal) = 0;
    /// True when a differentiated input flows into `node`, so its tangent is worth carrying. False
    /// for a compile-time constant and for anything computed from data alone.
    virtual bool isActive(tangent_node_t node) const = 0;

    tangent_node_t addStaticFloat(double value);
};

/// One operator call being forwarded: its inputs and their tangents, and the node for its result.
struct TangentCall {
    std::string_view uri;
    /// The call's normal inputs, in order.
    std::span<const tangent_node_t> inputs;
    /// The tangent of each normal input, in the same order; a null node for an input that carries
    /// none (a constant, a discrete value).
    std::span<const tangent_node_t> tangents;
    /// The call's `with` inputs, in order: configuration, through which no tangent flows.
    std::span<const tangent_node_t> withInputs;
    tangent_node_t output;
    uint64_t origin = 0;
};

/// The tangent of `call`'s result. A null node means the result's tangent is zero (the call is
/// locally constant, or none of its inputs carries a tangent).
using TangentRule = tangent_node_t (*)(TangentBuilder &builder, const TangentCall &call);

/// One operator call being differentiated.
struct VjpCall {
    std::string_view uri;
    /// The call's normal inputs, in order.
    std::span<const vjp_node_t> inputs;
    /// The call's `with` inputs, in order. Most operators read these as configuration and no
    /// gradient flows through them, but an operator may take a value this way (`append`).
    std::span<const vjp_node_t> withInputs;
    vjp_node_t output;
    /// Source origin of the operator node, so that a rule which cannot carry this call's
    /// gradient can refuse at the operator instead of at the `grad` call that ran the
    /// transformation (`kInvalidOriginId` when unknown). See `tensor::ops::refuseVjp`.
    uint64_t origin = 0;
    /// The forward node's attributes (camel/core/node_attrs.h), so a rule can carry an
    /// implementation choice (tensor.kernel) to the gradient operators it emits. Zero means the
    /// node had none.
    camel::core::attr::AttrSetId attrs = camel::core::attr::kNoAttrs;
};

/// Emits the backward computation of `call`: reads the gradient of its output and accumulates
/// gradients into its inputs.
using VjpRule = void (*)(VjpBuilder &builder, const VjpCall &call);

/// The rule of operators whose result is locally constant (comparisons, shape queries,
/// constructors, stop_gradient): no gradient flows through them.
void noGradient(VjpBuilder &builder, const VjpCall &call);

struct TangentSpace {
    /// Tangent type of a value of the primal type, or nullptr when that value has no tangent
    /// (e.g. an integer tensor). Null means the tangent type is the primal type itself.
    type::Type *(*tangentType)(type::Type *primal) = nullptr;
    /// The values of the code this space answers for, or null when it answers for all of them.
    /// Two kinds share the array code: a tensor is a numeric array, and an array of structs,
    /// tuples or arrays is an array of values the core holds one slot each. Their tangents are
    /// different things -- a tensor's is the tensor itself, summed and zeroed by `tensor:add`
    /// and `tensor:zeros_like`, an array of values' is the array of its elements' tangents,
    /// summed and zeroed by `:tangent/add_arr` and `:tangent/zeros_arr` -- so a module that
    /// registers for a shared code declares which of its values it owns, and the space it
    /// displaces stays in place for the rest (design principles 9.9, `ArrayType`).
    bool (*owns)(const type::Type *type) = nullptr;
    /// Operator adding two tangents: (a, b) => a + b.
    std::string addUri;
    /// The zero tangent as a constant, for types that have one (scalars).
    std::optional<slot_t> zero;
    /// Otherwise, an operator producing the zero tangent of a primal value: (x) => 0.
    std::string zerosLikeUri;
    /// Operator taking one element's tangent back into a tangent of the whole value:
    /// (acc, index, element) => `acc` with `element` added where `index` puts it. This is the
    /// reverse of taking a value apart along its outermost dimension, which is what a round of a
    /// loop over an array is, and it has to agree with the kind's own reading of that dimension:
    /// an array whose elements the core holds one slot each scatters a slot, a tensor scatters a
    /// row of its own dtype (design principles 9.9).
    std::string scatterUri;
};

class DerivativeRegistry {
  public:
    static DerivativeRegistry &instance();

    /// Registers (or replaces) the reverse-mode rule of the operator `uri` names. The URI is the
    /// name a module writes at load time; the rule is filed under the operator's `OperId`, which
    /// is how it is read back -- the same key every other operator fact has
    /// (camel/ops/operator_record.h: "never the URI text a rule happens to be named after").
    void setRule(std::string_view uri, VjpRule rule);
    /// The rule of the operator `id`, or nullptr. A rule filed before the operator was first
    /// mentioned is filed under the id that mention gave it, so the two always meet.
    VjpRule findRule(OperId id) const;

    /// Registers a tangent space for the values of type code `code`. A space that owns all of
    /// them (no `owns` predicate) is the code's own entry; a space that owns some of them is
    /// added after it, and answers only for the values it owns. A code has one space that owns
    /// all of it and any number that own a subset, in registration order. A registration replaces
    /// the entry with the same `owns` and touches no other: the registry is one per process and a
    /// second `Context` in the same process registers the core's spaces again, which must not
    /// take a module's subset space away -- a module registers its own once (C24, AD/H1).
    void setTangentSpace(type::TypeCode code, TangentSpace space);
    /// The tangent space of `type`: the most recently registered space of its code that owns it,
    /// or nullptr when values of that type have no tangent.
    const TangentSpace *findTangentSpace(const type::Type *type) const;

    /// One line per registered tangent space, sorted: `code=<n> owns=all|subset add=<uri>`. The
    /// reading a diagnostic or a test takes of what the process has registered, the way
    /// `rootSourceDescriptions` answers for the allocator's root sets (C24, AD/H1).
    std::vector<std::string> tangentSpaceDescriptions() const;

    /// Registers a predicate for the values of type code `code` that says they are discrete (an
    /// integer or a boolean held by a module type, such as a tensor of integers): their
    /// derivative is zero by definition (design principles 9.9), even though they have no
    /// tangent space of their own. The builtin scalar codes are recognised without one.
    void setDiscretePredicate(type::TypeCode code, bool (*predicate)(const type::Type *));
    /// True for values whose derivative is zero by definition: integers and booleans, scalar or
    /// held by a module type that registered a predicate. A module type without one (a Map, an
    /// enum) is not discrete, and a value of it computed from a parameter must be refused
    /// rather than silently differentiated to zero.
    bool isDiscrete(const type::Type *type) const;

  private:
    struct StringHash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    mutable std::shared_mutex mutex_;
    /// One rule per operator, by the operator's id: the same key every other operator fact has
    /// (setRule files a module's URI under the id interning it gives the operator).
    std::unordered_map<OperId, VjpRule> rules_;
    std::unordered_map<type::TypeCode, std::deque<TangentSpace>> tangents_;
    std::unordered_map<type::TypeCode, bool (*)(const type::Type *)> discrete_;
};

/// The zero tangent of `type` as the constant its tangent space registers (`TangentSpace::zero`),
/// or nothing when the type has no space or its space states only an operator (`zerosLikeUri`).
///
/// A caller asks this when it needs the zero *itself*: to write it into a graph, or to recognise a
/// tangent as that zero. The answer is the type's -- design principles 9.9, "the tangent space is
/// settled type by type" -- so it is not a list of the widths somebody remembered: `f64`, `f32`,
/// `bf16` and `f16` all answer one today, and a module that registers a width tomorrow answers one
/// without this function changing. A type whose zero is not a constant (an array, whose zero is
/// `:tangent/zeros_arr` of a value) answers nothing, because there is no value here to write.
std::optional<slot_t> zeroTangentConstantOf(const type::Type *type);

/// The zero of a **discrete scalar's** gradient, written at its own type: the `0` of an `int`, the
/// `false` of a `bool`. A discrete value's derivative is zero by definition (design principles
/// 9.9), and the user's gradient keeps such a member in its own place, at its own type
/// (`gradientTypeOf` answers the parameter's own type for it) -- so a reader that has to *write*
/// that gradient needs this zero as a constant.
///
/// Nothing for any other type. A type with a tangent space of its own writes its zero from that
/// space (`zeroTangentConstantOf`); a module type that registered a discrete predicate builds its
/// zero with its own operator, of the value's shape (an integer tensor's `tensor:zeros_like`),
/// which is not a constant; and a type with no gradient at all (`string`) has no zero here. Both
/// directions of a transform ask this -- the reverse one for a member of a tape, the forward one
/// for a result the walk could not give a tangent to -- so the answer is filed once.
std::optional<slot_t> discreteZeroSlot(const type::Type *type);

/// The operator that writes the zero gradient of a **discrete array** of the value's shape (an
/// integer tensor's `tensor:zeros_like`), or empty when `type` is not one. `discreteZeroSlot` is
/// the same question for a scalar, whose zero is a constant; the two together say which discrete
/// parameters own a typed member of a pullback's answer that is a zero and takes no port
/// (`isTypedZeroSlot`).
std::string discreteZeroOperatorOf(const type::Type *type);

/// Whether a discrete parameter's place in an answer is a typed zero: its gradient is the zero of
/// its own type (`Tangent<int>` is `int`, design principles 9.9), written as a constant for a
/// scalar and by `discreteZeroOperatorOf` from the value's shape for an array. Such a place is a
/// member of the answer and, where the body does not read the value, not a port. This is the one
/// question the signature of a transposition, its ports and the member it builds all ask.
bool isTypedZeroSlot(const type::Type *type);

/// A tuple or a struct every member of which is a discrete scalar (or itself such an aggregate): a
/// record of integers and booleans. Its gradient is a value of its own type with every member at
/// its zero, written as a constant per member; it is a typed zero slot.
bool isDiscreteScalarAggregate(const type::Type *type);

/// The gradient type of the parameter `P` a user differentiates: what `grad` and `with_grad` hand
/// back, and what `grad of P` names. A number and a boolean are their own gradient, with the value
/// zero; a `string` and a function have none; and a struct or a tuple has one exactly when every
/// member has, the member's gradient standing in its place. The two aggregate shapes answer by the
/// same rule, so a tuple model `with <m: (f32[..], int)>` gets `(f32[..], int)` back with the
/// `int` at zero. Null when the parameter has no gradient at all.
type::Type *gradientTypeOf(type::Type *parameter);

/// Tangent type of a value the *machinery* carries -- a loop's state, a captured tuple, an
/// aggregate on the reverse tape -- or null when the value carries no gradient. Only the members
/// that need a gradient are kept; a discrete member (whose gradient is zero whatever the program
/// does) and a function member are dropped. The user never sees these aggregates: this is the
/// transform's own choice, and `grad`/`with_grad` answer with `gradientTypeOf` instead.
type::Type *machineryTangentTypeOf(type::Type *primal);

/// True for structs and tuples, whose gradients and tangents are handled element by element.
bool isAggregate(const type::Type *t);
size_t aggregateSize(type::Type *aggregate);
type::Type *aggregateElement(type::Type *aggregate, size_t index);
/// Position of element `index` of an aggregate in the gradient `gradientTypeOf` names: the
/// element's own place, or nullopt when the aggregate has no gradient. Every element of an
/// aggregate that has a gradient has one, so this is the element's index (or nothing at all).
std::optional<size_t> gradientElementIndex(type::Type *aggregate, size_t index);
/// Position of element `index` of an aggregate in the tangent the machinery carries
/// (`machineryTangentTypeOf`), or nullopt when that tangent does not keep the element (a discrete
/// member, a function member, a member with no tangent).
std::optional<size_t> machineryTangentElementIndex(type::Type *aggregate, size_t index);

/// Whether a value of this type carries a gradient at all: an array's tangent is the array of its
/// elements' tangents (design principles 9.9), so an array whose element has no tangent has none; an
/// aggregate carries one when any member does; and a scalar carries one exactly when the derivative
/// registry describes its tangent space. This is the question a loop's collection slot asks -- a
/// value the lift gave no tangent slot at all is collected by the forward half alone -- and it is
/// the one `pullback.cpp` used to ask itself, so there is one answer and not two.
bool carriesGradient(type::Type *type);

} // namespace camel::core
