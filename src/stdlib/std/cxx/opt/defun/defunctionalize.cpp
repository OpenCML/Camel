// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * std::defunctionalize: a function value is a tag with the environment it captured.
 *
 * The design gives a function value one form: a value of an `enum` type, one variant per function
 * the program takes as a value, and the values that function captured as that variant's data --
 * the tag is in the value's type, not beside it. This pass makes that form:
 *
 *  - every value node of a function type becomes a `:enum/make` of its family's enum: the tag of
 *    the function it names and the values the closure captured, in capture order;
 *  - every call through such a value becomes a direct call (a `FUNC` node) of that function. A
 *    closure's environment travels as the function's trailing arguments, so after the pass the
 *    captures of a function are its ordinary parameters and no closure is left in the program;
 *  - the tag is known at build time when the callee is a value this graph builds: the value it
 *    holds is that one function, so no match is built -- `:enum/field` takes the captures out of
 *    the value where the callee is a parameter and the family has one variant, and nothing is
 *    taken where the variant has no data;
 *  - a tag only known at run time is a match on it: `:enum/tag` reads the tag, one arm of a
 *    `PICK` per variant the call may reach takes that variant's captures out of the value and
 *    calls the function, and the `merge` hands back what the taken arm returned. The arms exclude
 *    each other, so the value is still the one the program wrote, and no call through a value is
 *    left.
 *
 * A *family* is one value's type: the signatures with the same parameters and the same result,
 * with the effect qualifiers left out (design principles 7.2: an effect qualifier is a subtype
 * relation, not another type, so `(x: int) => int pure` and `(x: int) => int` are one family).
 * One family is one enum with one variant per function; the effect information is not lost, it is
 * what each variant (the concrete function) is. A call through a value carries the effect its own
 * signature declares, and reaches the union of the effects of the variants that can actually flow
 * into it -- the variants the callee's declared effect allows. An arm for any other variant would
 * make the rewritten graph touch an effect its type does not declare; the check that reads the
 * graph's effects after the rewrite (`PassEffectBeyondType`) is right to refuse it. The wrapper of
 * a widening declares the union of the effects of the variants it can reach, and dispatches over
 * exactly those.
 *
 * It refuses what it cannot see whole, and says how many families it refused, with the reason for
 * each:
 *
 *  - a value read by a node that is not a call: a higher-order operator such as `map` calls the
 *    value inside the operator, where this pass cannot see the call, and the enum would be handed
 *    to something that expects a function;
 *  - a function that is called directly somewhere: its captures are not arguments of that call, so
 *    turning them into parameters would break it;
 *  - a call through a value that no variant of the family fits the effect its callee declares: a
 *    dispatch with no arm has nothing to lower to;
 *  - a call whose callee waits on something, a callee that is neither a value nor a parameter, a
 *    value handed to a parameter declared as another function type (a lambda that returns its write
 *    where the parameter says `void`, say), a type that is an argument of the entry function, or a
 *    type that holds another family left as written: the pass refuses what it cannot see rather
 *    than leaving half the program on the old type;
 *  - a type the program gives no value to: there is nothing to build.
 *
 * A family that is no value's business is left out of the count rather than refused: the entry
 * function's own value is the shell's, which builds it and calls it, so no program gets its entry
 * point re-encoded, and a type that only a parameter carries -- no value built, no call through
 * it, such as a `with` parameter of a function type in a declared function nothing calls -- has
 * nothing to lower and is no family the pass gave up on.
 *
 * The rewrite is one session, and a session whose commit would break an invariant leaves the
 * program as it was: a lowering step that cannot lower a program must not break it. Those are the
 * programs where a call the pass made direct meets an order edge the graph keeps on an effectful
 * node, and the rewritten node carries the enum, which has no resources, so the graph would be one
 * no scheduler may run (`test/cases/modules/autodiff` has two of them). That is a defect of this
 * pass and not of the program: the fix is to keep the effect on the node, not to catch it here.
 *
 * The type substitution and the node rewrite are one commit. `retype.h` says why: after the
 * rebuild the graph says the value is the enum while the static area still holds the function
 * object, so the graph would not run until the nodes that build and call the value are rewritten.
 * The other order is worse: between the two halves the graph hands an enum value to a parameter
 * that still says function, which is not a program.
 *
 * One thing the substitution must not do is retype a graph's own signature, because a graph is a
 * function: a function taken as a value has one type object for the value and for the signature,
 * and `GraphRetypeOptions::leaveSignatures` keeps the signature a function while its parameters
 * follow the substitution. Without it the graph `inc` becomes a value of the enum and every pass
 * that hands the graph somewhere as a function (`std::opt` hands it to `rules::simplify`) has no
 * instance for it.
 */

#include "defunctionalize.h"

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/other.h"
#include "camel/core/type/text.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/pass/warnings.h"
#include "camel/execute/shaped_operators.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/retype.h"

#include "camel/core/operator_names.h"
#include "camel/runtime/env_table.h"
#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sem = camel::core::sem;

namespace {

using namespace camel::runtime;
namespace ty = camel::core::type;

using ty::TypeCode;
using ty::TypeId;

/// Whether a call position whose declared effect is `position` may reach a value whose own type
/// declares `effect`. A value whose type writes no clause is open (design principles 3.3): the
/// instance it takes at a position carries that position's clause, so nothing rules it out.
bool fitsEffect(const sem::ResourceSignature &position, const sem::ResourceSignature &effect) {
    return sem::covers(position, effect) || effect.mode == sem::ResourceSignature::Mode::Generic;
}

/// One function the program takes as a value: the enum variant that stands for it, its tag in that
/// enum, and the values the function captured -- the variant's fields, in capture order.
struct Variant {
    GraphId graph = GraphId::Invalid;
    std::string name;
    std::vector<ty::Type *> captures;
    size_t tag = 0;
    // The effect a call of this variant reaches: the clause of the value's own type (design
    // principles 7.2: the effect is kept on the variant and the family stays one enum). A wrapper's
    // is the union of the effects of the variants it can reach.
    sem::ResourceSignature effect;
};

/// One function type the program gives a value, and what the program does with it.
struct TypePlan {
    ty::Type *type = nullptr;
    size_t order   = 0; // the order the scan declared it, not the type table's order
    std::string refuse;
    size_t values = 0;
    size_t calls  = 0;
    std::map<GraphId, Variant> variants;
};

/// The signatures one value is: the members have the same parameters and result, so one function
/// value is written as any of them and the run time holds one thing. Effects are left out of that
/// comparison (design principles 7.2), so a member may promise `pure` where another promises
/// nothing -- and, being the same type, they are one family whichever direction a value flows.
struct Family {
    std::vector<TypePlan *> members;
    std::vector<Variant> variants;
    std::string refuse;
    size_t values = 0;
    size_t calls  = 0;
};

/// The type a family is shown with: the same parameters and result, with the effect its variants
/// together reach. Effects do not split a family, and a call through one takes the union of its
/// variants' effects (design principles 7.2). A family with no variant keeps a declared type.
const ty::Type *shownFamilyType(const Family &family) {
    const TypePlan *textBase = nullptr;
    const TypePlan *first    = nullptr;
    for (const TypePlan *member : family.members) {
        if (member == nullptr || member->type == nullptr) {
            continue;
        }
        // Members have the same signature with the resources left out; picking the spelling by its
        // text keeps the shown parameter names independent of the order the type table made them
        // in.
        if (textBase == nullptr || member->type->toString() < textBase->type->toString()) {
            textBase = member;
        }
        if (first == nullptr || member->order < first->order) {
            first = member;
        }
    }
    const TypePlan *refused    = nullptr;
    const TypePlan *anyRefused = nullptr;
    for (const TypePlan *member : family.members) {
        if (member == nullptr || member->type == nullptr || member->refuse.empty()) {
            continue;
        }
        if (anyRefused == nullptr || member->order < anyRefused->order) {
            anyRefused = member;
        }
        if (member->refuse == family.refuse &&
            (refused == nullptr || member->order < refused->order)) {
            refused = member;
        }
    }
    if (!family.refuse.empty() && refused == nullptr) {
        // A refusal the family carries is normally copied from a member; if it was set on the
        // family itself, the first refused member still names it.
        refused = anyRefused;
    }
    const TypePlan *shown = textBase;
    if (!family.refuse.empty() && refused != nullptr) {
        // A refused family is named by the declaration whose read met the refusal, not by the
        // member the type table happened to put first.
        shown = refused;
    } else if (family.variants.empty()) {
        // No variant has an effect to union; keep the first declaration the scan met.
        shown = first;
    }
    const ty::Type *base = shown != nullptr ? shown->type : nullptr;
    if (family.variants.empty()) {
        return base;
    }
    if (base == nullptr || base->code() != TypeCode::Function) {
        return base;
    }
    sem::ResourceSignature effect;
    effect.mode = sem::ResourceSignature::Mode::Concrete;
    for (const Variant &variant : family.variants) {
        effect = sem::both(effect, variant.effect);
    }
    return static_cast<const ty::FunctionType *>(base)->withResources(effect);
}

/// One call through a value of a family: the node, and the function it reaches --
/// `GraphId::Invalid` when only the run time knows it.
struct CallSite {
    gc_node_ref_t ref = kInvalidNodeRef;
    GraphId variant   = GraphId::Invalid;
    bool known        = false;
    // The type the value the call dispatches on is written with, and the effect that type declares:
    // a call through a parameter reaches only the variants that fit that effect (design principles
    // 7.2: the union of the variants that actually flow there).
    const ty::Type *callee = nullptr;
    sem::ResourceSignature calleeClause;
};

/// A value of one function type handed to a parameter of another where both types build values of
/// their own: the two stay two families and the value is wrapped in a variant of the parameter's
/// family, whose one field is the value family's enum and whose function is the wrapper.
struct WrapEdge {
    gc_node_ref_t node  = kInvalidNodeRef; // the node the value is handed to
    gc_node_ref_t value = kInvalidNodeRef; // the value, as it was written
    ty::Type *into      = nullptr;         // the parameter's declared type
    ty::Type *from      = nullptr;         // the value's type
};

/// The wrapper a widening is written with: the family it is a variant of, the family it dispatches
/// over, the graph that does the dispatch, and the variant's tag in the parameter's enum.
struct Wrapper {
    Family *into       = nullptr;
    const Family *from = nullptr;
    GraphId graph      = GraphId::Invalid;
    size_t tag         = 0;
    // The parameter's type at the widening this wrapper is for, and the effect the wrapper's own
    // type declares: the union of the effects of the wrapped family's variants that fit it.
    const ty::FunctionType *type = nullptr;
    sem::ResourceSignature effect;
};

/// The function a static slot of `graph` holds, or nullptr when the node is not a value of a
/// function type or the slot holds no function.
///
/// Only a value of a function type can be a boxed function: a static area holds whatever the node
/// that names it put there, in the order the graph declared it. `main` in
/// `test/cases/opt/e9/rc00_seed27.cml` holds the argument `3` of the call beside the closure, and
/// read as a function pointer that slot is `0x3`: `Function::graph()` then reads the graph table
/// of address 11, which is the SIGSEGV `std::opt` took on that program (measured: the trace of this
/// function printed `graph='main' kind=Data typecode=Int64 slot=0x3`). The callers already have the
/// answer for a value that is not a function of the program -- they refuse that family by name and
/// say why -- so the question this function asks is the node's type, and the answer is nullptr.
::Function *staticFunctionOf(const GCGraph &graph, const GCNode &node) {
    if (node.dataIndex >= 0 || !graph.staticArea()) {
        return nullptr;
    }
    if (node.dataType() == nullptr || node.dataType()->code() != TypeCode::Function) {
        return nullptr;
    }
    const size_t index = size_t(-node.dataIndex);
    if (index >= graph.staticSlots().size()) {
        return nullptr;
    }
    const slot_t slot = graph.staticArea()->get<slot_t>(index);
    if (slot == NullSlot) {
        return nullptr;
    }
    auto *function = camel::core::rtdata::fromSlot<::Function *>(slot);
    return function != nullptr && function->graph() != nullptr ? function : nullptr;
}

/// Whether replacing the function types in `targets` would change `type`, by the same traversal
/// the type-replacement step uses (`GraphTypeSubstitution::apply`): the targets are mapped to
/// `void` in a table, and the answer is whether the type that table gives is another object. The
/// traversal reaches a component wherever the replacement reaches it -- tuples, arrays, streams,
/// function signatures, anonymous struct fields and the arguments of struct and enum instances --
/// and does not stop at a depth. A type the replacement would leave as written is not mentioned:
/// this is the question a signature that is about to be retyped has to answer, not whether some
/// declaration names the function type somewhere.
bool mentions(const ty::Type *type, const std::vector<const ty::Type *> &targets) {
    if (type == nullptr || targets.empty()) {
        return false;
    }
    GraphTypeSubstitution probe;
    for (const ty::Type *target : targets) {
        if (target != nullptr) {
            probe.replaceFamily(const_cast<ty::Type *>(target), ty::Type::Void());
        }
    }
    return !probe.empty() && probe.apply(const_cast<ty::Type *>(type)) != type;
}

std::string identifierOf(std::string_view name, std::string_view fallback) {
    std::string out;
    for (char c : name) {
        out.push_back(std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '_');
    }
    if (out.empty()) {
        out = std::string(fallback);
    }
    if (std::isdigit(static_cast<unsigned char>(out.front())) != 0) {
        out.insert(out.begin(), '_');
    }
    return out;
}

std::span<const std::byte> payloadOf(const void *body, size_t size) {
    return std::span<const std::byte>(static_cast<const std::byte *>(body), size);
}

/// Whether two signatures are **one family**, not one type: the same parameters and the same
/// result in structure, with the resource clauses left out. A resource clause is part of the
/// function type (design principles 7.2), so two signatures that differ in one are two types; what
/// this asks is only which of them a single `enum` may stand for. Defunctionalization families by
/// structure, and a family does not split on resources (5.2), so the clause is left out here and
/// every other question about identity reads `typeEquals`.
bool sameFamily(ty::Type *left, ty::Type *right) {
    return left != nullptr && right != nullptr && left->code() == TypeCode::Function &&
           right->code() == TypeCode::Function && ty::typeEqualsIgnoringResources(left, right);
}

/// The plan entry of one function type, made once.
TypePlan &planOf(std::map<TypeId, TypePlan> &plans, ty::Type *type, size_t &nextOrder) {
    auto [found, inserted] = plans.try_emplace(type->typeId());
    TypePlan &plan         = found->second;
    if (inserted) {
        plan.order = nextOrder++;
    }
    plan.type = type;
    return plan;
}

void refuseIfUnsaid(TypePlan &plan, std::string why) {
    if (plan.refuse.empty()) {
        plan.refuse = std::move(why);
    }
}

/// The variant of `target` in `plan`, made once with the values the function captures: a function
/// the program takes as a value is one variant of the family's enum, however many closure sites
/// build a value of it.
Variant &variantOf(TypePlan &plan, const GCGraph &target) {
    auto found = plan.variants.find(target.id());
    if (found != plan.variants.end()) {
        return found->second;
    }
    Variant variant;
    variant.graph = target.id();
    variant.name  = identifierOf(target.name(), "f");
    if (plan.type != nullptr && plan.type->code() == TypeCode::Function) {
        variant.effect = static_cast<const ty::FunctionType *>(plan.type)->resources();
    }
    for (gc_node_ref_t capture : target.closureNodes()) {
        const GCNode *port = target.node(capture);
        if (port != nullptr && port->dataType() != nullptr) {
            variant.captures.push_back(port->dataType());
        }
    }
    return plan.variants.emplace(target.id(), std::move(variant)).first->second;
}

/// Whether the pass rewrites the signature of `graph`: a variant with captures gains them as
/// trailing parameters, and a signature with a parameter or result that mentions a family's
/// function type is retyped by the substitution. A signature that is itself a family member is
/// left a function (`leaveSignatures`); only what it mentions changes.
bool signatureMentionsPlanned(const GCGraph &graph, const std::map<TypeId, TypePlan> &plans) {
    if (plans.empty()) {
        return false;
    }
    const auto *signature = graph.funcType();
    if (signature == nullptr) {
        return false;
    }
    std::vector<const ty::Type *> targets;
    for (const auto &[id, plan] : plans) {
        (void)id;
        // A type with no value the program builds is no family: its argument positions keep their
        // function type, so a function taking it is not one whose signature the lowering changes.
        if (!plan.variants.empty()) {
            targets.push_back(plan.type);
        }
    }
    if (targets.empty()) {
        return false;
    }
    for (ty::Type *param : signature->withTypesSpan()) {
        if (mentions(param, targets)) {
            return true;
        }
    }
    for (ty::Type *param : signature->normTypesSpan()) {
        if (mentions(param, targets)) {
            return true;
        }
    }
    return signature->hasExitType() && mentions(signature->exitType(), targets);
}

/// Whether `graph` directly names a function whose signature the pass rewrites: a call or a
/// function value names the graph it calls or holds, and a static function constant names the
/// graph it points at. A graph outside the walk from the entry that names one of these is lowered
/// with it; leaving it alone would leave a call or a value on the old signature aimed at a
/// function that now has the new one.
bool referencesRewrittenFunction(
    const GCGraph &graph, const Program &program, const std::set<GraphId> &rewritten) {
    if (rewritten.empty()) {
        return false;
    }
    const EnvTable *table = program.enclosingTable(graph);
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const GCNode &node    = **it;
        const GCGraph *target = nullptr;
        if (node.kind == GCNodeKind::Func || node.kind == GCNodeKind::Bind) {
            target = program.calleeOf(table, graph, it.ref());
        } else if (node.kind == GCNodeKind::Data && node.dataIndex < 0) {
            if (const ::Function *function = staticFunctionOf(graph, node)) {
                target = function->graph();
            }
        }
        if (target != nullptr && rewritten.contains(target->id())) {
            return true;
        }
    }
    return false;
}

// The draft's own type is not named here: the editable graph is going away. Every helper below
// reads the draft it is handed, whatever the session hands out.
/// The node a draft holds for a node of the frozen graph the session decoded it from.
template <class Draft> gc_node_ref_t draftIdOf(const Draft &draft, gc_node_ref_t sourceRef) {
    return draft.draftIdOfSourceRef(sourceRef);
}

/// A snapshot of every list a rewrite keeps: `rewriteNode` replaces the input lists it is given,
/// and a statement whose chains are dropped loses its place in the block.
template <class Draft> DraftNodeInit snapshotOf(const Draft &draft, gc_node_ref_t id) {
    return draft.nodeInitOf(id);
}

/// The clause a function publishes once its captures are its parameters: every `uses capture N` the
/// type wrote has to be said again as a use of the parameter the N-th capture is now.
///
/// A signature names its resources in the callee's own numbering (`resource_semantics.h`, the note
/// on `ResourceSignature`: with parameters first, then ordinary ones), and a capture is a position
/// of the graph's own closure -- "only an inferred closure type has them". The pass hands the
/// captured values to the function as trailing ordinary parameters and removes the closure, so
/// after the rewrite there is no capture N to name: the value the body reaches is the parameter at
/// the position this pass put it in. Leaving the clause at `capture N` while the body reads
/// `parameter P` is a declaration of one thing and a body of another, and the effect-containment
/// check (analysis 4.1, at each call site the footprint must not exceed what the type declares)
/// refuses the program for it -- rightly, because the promise a caller reads would be about a slot
/// the callee no longer has.
///
/// What the moved use says -- its class, its name and its mode -- is what the body reaches through
/// that capture, read from the footprint of the graph *before* the rewrite (which binds those
/// accesses to the capture; the rewritten body binds the same accesses to the parameter). This
/// moves a use; it does not widen one.
sem::ResourceSignature capturesAsParameters(
    const sem::ResourceSignature &declared, const camel::runtime::GraphFootprint &footprint,
    const std::map<size_t, size_t> &moved) {
    if (declared.mode != sem::ResourceSignature::Mode::Concrete) {
        // A type that promises nothing covers whatever the body does; there is no clause to move.
        return declared;
    }
    sem::ResourceSignature clause = declared;
    const auto say = [&clause](size_t index, const sem::Resource &resource, sem::AccessMode mode) {
        const auto found =
            std::find_if(clause.params.begin(), clause.params.end(), [&](const auto &use) {
                return use.index == static_cast<uint8_t>(index) && use.cls == resource.cls &&
                       use.name == resource.name;
            });
        if (found == clause.params.end()) {
            clause.params.push_back(
                sem::ResourceSignature::ParamUse{
                    .index = static_cast<uint8_t>(index),
                    .cls   = resource.cls,
                    .name  = resource.name,
                    .mode  = mode});
            return;
        }
        // One resource, one use: two uses of the same class and name are one use, with the wider
        // mode (the same joining the builder does when it writes a clause). Another resource of the
        // same parameter -- the place it names and what the place holds -- is another entry, as it
        // is in the builder.
        found->mode = sem::uniteAccess(found->mode, mode);
    };
    for (const sem::ResourceAccess &access : footprint.accesses) {
        if (access.binding.kind != sem::ResourceBinding::Kind::Capture) {
            continue;
        }
        const auto to = moved.find(access.binding.index);
        if (to == moved.end()) {
            continue; // a capture that did not become a parameter stays one
        }
        if (to->second > 0xFF) {
            // A signature numbers a use in one byte, so a use of the 256th parameter cannot be
            // written down. Nothing is said rather than something wrong: the check then reports
            // this call site, which is the honest reading of a clause that cannot name it.
            continue;
        }
        say(to->second, access.resource, access.mode);
    }
    for (const auto &position : moved) {
        const uint8_t was = static_cast<uint8_t>(position.first);
        clause.captures.erase(
            std::remove(clause.captures.begin(), clause.captures.end(), was),
            clause.captures.end());
    }
    // One clause has one sequence: the order `ResourceSignature::params` documents -- index, then
    // class, then name -- because the clause is compared memberwise and its mangled form reads the
    // entries in order. A parameter whose place and whose handle both moved here is two entries of
    // one index, and the sort has to tell them apart.
    std::sort(clause.params.begin(), clause.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    return clause;
}

/// A function's captures become its trailing ordinary parameters: the pass calls such a function
/// with the values the closure captured, so the body reads them where it read its ports. The
/// clause comes with them (`capturesAsParameters`): the type says the functions' captures, so a
/// capture moved into the parameter list is a use the type has to state in its new place.
template <class Draft>
void parameterizeCaptures(Draft &draft, const camel::runtime::GraphFootprint &footprint) {
    const std::vector<gc_node_ref_t> captures(
        draft.closureNodes().begin(),
        draft.closureNodes().end());
    if (captures.empty()) {
        return;
    }
    ty::FunctionType *type = draft.funcType();
    if (type == nullptr) {
        return;
    }
    // The signature is rebuilt rather than replaced so that it keeps what a signature means: the
    // names of its parameters, their kinds, and the effects it publishes.
    ty::FunctionTypeFactory factory;
    const bool named = type->hasArgNames();
    factory.setHasCompileInfo(named);
    factory.setResources(type->resources());
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        const std::string name = named ? std::string(type->argNameAt(i)) : std::string();
        if (type->hasWithRest() && i + 1 == type->withTypesCount()) {
            factory.addWithRest(name, type->withTypeAt(i));
        } else if (type->withIsConstasAt(i)) {
            factory.addWithConstasArg(name, type->withTypeAt(i));
        } else {
            factory.addWithArg(
                name,
                type->withTypeAt(i),
                type->withIsVarAt(i),
                type->withNeedsCompileTimeAt(i));
        }
    }
    const size_t withCount = type->withTypesCount();
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        const std::string name =
            named ? std::string(type->argNameAt(withCount + i)) : std::string();
        if (type->hasRest() && i + 1 == type->normTypesCount()) {
            ty::Type *pack =
                type->normTypeAt(i) != nullptr && type->normTypeAt(i)->code() == TypeCode::TypeVar
                    ? type->normTypeAt(i)
                    : nullptr;
            factory.addRestArg(name, pack);
        } else if (type->normIsConstasAt(i)) {
            factory.addConstasArg(name, type->normTypeAt(i));
        } else {
            factory.addNormArg(name, type->normTypeAt(i), type->normIsVarAt(i));
        }
    }
    // Where each capture lands: the captures come after every parameter the function already
    // has, in the order the graph holds them, and one whose type the draft cannot state is left
    // where it is -- so the number a capture becomes is counted, not assumed to be its own
    // position.
    std::map<size_t, size_t> moved;
    for (size_t position = 0; position < captures.size(); ++position) {
        const gc_node_ref_t capture   = captures[position];
        const DraftNodeHeader *header = draft.header(capture);
        if (header == nullptr || header->dataType == nullptr) {
            continue;
        }
        const size_t landsAt = withCount + type->normTypesCount() + moved.size();
        moved.emplace(position, landsAt);
        draft.removeClosureNode(capture);
        draft.appendNormPort(capture);
        factory.addNormArg(std::string(), header->dataType, false);
    }
    factory.setResources(capturesAsParameters(type->resources(), footprint, moved));
    factory.setExitType(type->hasExitType() ? type->exitType() : ty::Type::Void());
    draft.setFuncType(factory.build());
}

/// A call through a value of `family` where the variant is not known until the program runs: the
/// tag is read with `:enum/tag`, one arm of a `PICK` per variant takes that variant's values out of
/// the value with `:enum/field` and calls the function the variant names, and the `merge` hands
/// back what the taken arm gave. One variant needs no branch: its values come out of the value and
/// the call names its function.
///
/// `arms` are the variants the call may reach, in tag order: the ones the callee's declared effect
/// allows (design principles 7.2: a call dispatched through the enum takes the union of the
/// variants that actually flow there). A family is one enum for every clause it is written with,
/// so a variant outside the arms is never a value this call can see, and naming it in an arm would
/// make the graph reach an effect its own type does not declare.
///
/// Every call it writes carries `resultType`, so a family whose signature declares `void` drops
/// what its functions give by the call alone (type/composite/func.h, `acceptsAsResult`); that is
/// what "drops the result" means here, and it is also how a wrapper of a `void` parameter passes on
/// a value that returns something.
///
/// `place` is the node the dispatch is written in place of -- the call the program wrote. A caller
/// that has no such node (a graph the pass writes itself) passes `kInvalidNodeRef` and gets the
/// node it made back as the result. The graphs the calls name are the caller's to put in its
/// reference table: this only names them in the payloads.
template <class Draft>
gc_node_ref_t emitCallThroughValue(
    Draft &draft, GraphTransaction &transaction, const Family &family,
    std::span<const Variant *const> arms, std::span<const gc_node_ref_t> arguments,
    std::span<const gc_node_ref_t> withArguments, gc_node_ref_t value, ty::Type *resultType,
    uint32_t region, gc_node_ref_t place, const GraphTypeSubstitution *types = nullptr) {
    // A dispatch written while the program is being retyped hands the call the types the function
    // it reaches has now: the variant's captures and the call's result are members of the old
    // table, and a capture that is a value of another family lowered in the same change is named by
    // that family's enum. Writing the old name here makes the call hand a signature to a parameter
    // that says the enum, which the commit refuses.
    if (types != nullptr && resultType != nullptr) {
        resultType = types->apply(resultType);
    }
    const gc_cnt_t count = static_cast<gc_cnt_t>(arms.size());
    if (count == 0) {
        const ty::Type *shown        = shownFamilyType(family);
        const std::string familyName = shown != nullptr ? shown->toString() : std::string("?");
        throw std::runtime_error(
            std::format(
                "the call through a value of '{}' reaches no variant its callee's declared "
                "effect allows (a defect of the pass, not of the program)",
                familyName));
    }
    // The nodes of the dispatch are written in `region` -- the region the call itself is in, and
    // the one the arms below are regions of -- and not in the region the draft happens to be
    // inserting into. Those are the same for a graph this pass writes itself, but not for a call
    // through a value in a loop body: there the insert point was the form or the root, so the
    // `PICK`, the cases it tests against and the `merge` landed in region 0 while the arms and the
    // call were in the body. The order that came out put the branch before the loop and the loop's
    // own test before the values it reads, so the round never entered -- and a defect that looks
    // like "the loop does not run" is one a program that prints nothing in it never shows.
    //
    // The guard puts the insert point back on every way out, the throw below included. An exit that
    // missed it would leave every node this pass writes afterwards in the wrong region, which is a
    // defect in another graph entirely.
    struct InsertRegionScope {
        Draft &target;
        uint32_t outer;
        ~InsertRegionScope() { target.setInsertRegion(outer); }
    } regionScope{draft, draft.insertRegion()};
    if (draft.insertRegion() != region) {
        draft.setInsertRegion(region);
    }
    // A value this pass dispatches on has to be the enum of its function type, and that is checked
    // here, where the tag is about to be read. `:enum/tag` and `:enum/field` read a tagged pair; a
    // value that is still a plain reference to a function has no tag at those offsets, and reading
    // one out of it is undefined behaviour that shows up as a crash far from here. Such a value
    // means some site that builds it was not lowered -- a family lowered on one site and left
    // written on another -- so it is named and raised: the rule of this pass is that a family is
    // either lowered whole or left whole and named, never half of each
    // (docs/design-principles.cn.md on whole families), and a dispatch on a value of the wrong form
    // is the pass's own defect, not the program's.
    if (const DraftNodeHeader *dispatched = draft.header(value); dispatched != nullptr) {
        ty::Type *dispatchedType = dispatched->dataType;
        if (dispatchedType == nullptr || dispatchedType->code() != ty::EnumType::typeCode()) {
            const ty::Type *shown = shownFamilyType(family);
            const std::string familyName =
                shown != nullptr
                    ? shown->toString()
                    : (!family.variants.empty() ? family.variants.front().name : std::string("?"));
            throw std::runtime_error(
                std::format(
                    "the call through a value of '{}' dispatches on a value of type '{}', which is "
                    "not "
                    "the enum of its function type: the site that builds that value was not "
                    "lowered, so "
                    "it has no tag to read (a defect of the pass, not of the program)",
                    familyName,
                    dispatchedType != nullptr ? dispatchedType->toString()
                                              : std::string("<none>")));
        }
    }
    // The values a variant captured, taken out of the value: the tag and the field's index are
    // what `:enum/field` reads.
    //
    // The field's type is the variant's own capture type, and that is the only source of it: the
    // enum a value of this family is declares its fields from these same captures (the declaration
    // is built from them below), so asking the enum rather than the variant is one more thing that
    // can be out of step with the function the call reaches and with the parameters that function
    // takes. It was: the dispatch asked the *call's* type for the enum, found none (a call's type
    // is its result, not the value it dispatches on), and fell back to `int` for every field -- so
    // a variant whose capture was a struct was called with an `int` where the struct belongs, and
    // the commit refused a call the pass had just written (benchmarks/mlp, `run_training`).
    const auto argumentsOf = [&](const Variant &variant) {
        std::vector<gc_node_ref_t> norm(arguments.begin(), arguments.end());
        for (size_t field = 0; field < variant.captures.size(); ++field) {
            const gc_node_ref_t variantTag = draft.materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                    static_cast<camel::core::rtdata::Int64>(variant.tag)),
                ty::Type::Int64());
            const gc_node_ref_t fieldIndex = draft.materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                    static_cast<camel::core::rtdata::Int64>(field)),
                ty::Type::Int64());
            ASSERT(
                variant.captures[field] != nullptr,
                "A variant of a function family has a capture whose type is not known.");
            ty::Type *taken = variant.captures[field];
            if (types != nullptr) {
                taken = types->apply(taken);
            }
            const gc_node_ref_t take =
                draft.addOperNode(taken, nullptr, camel::core::uri::EnumField);
            const std::vector<gc_node_ref_t> operands{variantTag, fieldIndex, value};
            draft.setNormInputs(take, operands);
            norm.push_back(take);
        }
        return norm;
    };

    if (count == 1) {
        // One variant: there is nothing to branch on. The values come out of the value and the call
        // names its function, as a folded call does when the callee is a value this graph builds.
        const Variant &variant                = *arms.front();
        const std::vector<gc_node_ref_t> norm = argumentsOf(variant);
        if (place == kInvalidNodeRef) {
            const gc_node_ref_t call = draft.addFuncNode(variant.graph, resultType, 0, 0);
            draft.setNormInputs(call, norm);
            draft.setWithInputs(call, withArguments);
            return call;
        }
        GCFuncRef callee{.ref = draft.payloadGraphIndexOf(variant.graph)};
        DraftNodeInit init = snapshotOf(draft, place);
        init.kind          = GCNodeKind::Func;
        init.payload       = payloadOf(&callee, sizeof(callee));
        init.normInputs    = norm;
        init.withInputs    = withArguments;
        draft.rewriteNode(place, init);
        return place;
    }

    // The dispatch is one `pick` of the graph's transaction: the tag is the selector, the case tags
    // are what it compares against, and each arm builds the call it reaches and hands that call
    // back as the arm's value. The cases are made before the pick, in the region the dispatch is
    // in. A caller that already holds the node the call was written into has the pick stand for
    // that node (its origin, labels, permissions and runtime flags are taken from it) and replaces
    // it, so the branch is the same branch and every reader reaches the choice; what anchored the
    // old node -- the graph's exit, output or return -- moves to the pick, and the old node is
    // taken out.
    const gc_node_ref_t tag =
        draft.addOperNode(ty::Type::Int64(), nullptr, camel::core::uri::EnumTag);
    draft.setNormInputs(tag, std::span<const gc_node_ref_t>(&value, 1));
    std::vector<gc_node_ref_t> cases;
    for (size_t k = 0; k + 1 < arms.size(); ++k) {
        // The case is the variant's tag, not its place among the arms: a call that can reach only
        // some of the family's variants tests the tags those variants were written with.
        cases.push_back(draft.materializeStaticValue(
            camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                static_cast<camel::core::rtdata::Int64>(arms[k]->tag)),
            ty::Type::Int64()));
    }
    const gc_node_ref_t dispatch = transaction.pick(
        At{.region = region, .standsFor = place},
        tag,
        arms.size(),
        [&](size_t k, const At &) {
            const Variant &variant                = *arms[k];
            const std::vector<gc_node_ref_t> norm = argumentsOf(variant);
            const gc_node_ref_t call = draft.addFuncNode(variant.graph, resultType, 0, 0);
            draft.setNormInputs(call, norm);
            draft.setWithInputs(call, withArguments);
            return call;
        },
        resultType);
    GUARD(
        dispatch != kInvalidNodeRef,
        "the dispatch of a call through a value was not built (a defect of the pass, not of the "
        "program).");
    draft.setWithInputs(dispatch, cases);
    if (place != kInvalidNodeRef) {
        const uint32_t displayName = draft.nodeName(place);
        GUARD(
            transaction.replace(place, dispatch) == GraphTransaction::Refusal::None,
            "the dispatch of a call through a value could not replace the call it was written into "
            "(a defect of the pass, not of the program).");
        // A region whose result is the call names it the way a reader does, and `replace` hands on
        // the reads of the value rather than the regions: the result moves with the value.
        for (uint32_t r = 1; r < draft.regionCount(); ++r) {
            if (draft.region(r).result == place) {
                draft.setRegionResult(r, dispatch);
            }
        }
        // A node that anchors the graph (its exit, output or return) is not taken out by
        // `replace`: the name it held moved to the dispatch and the old node stays for `erase`.
        (void)transaction.erase(place);
        if (displayName != 0) {
            draft.setNodeName(dispatch, displayName);
        }
    }
    return dispatch;
}

/// The wrapper a widening is written with: a graph of the parameter's type whose last parameter is
/// the enum of the family the value belongs to. Its body dispatches over that enum exactly as a
/// call through a value does, and its own exit type is the parameter's -- so a parameter that says
/// `void` drops what the function it reaches gives, by the call alone.
template <class Draft>
GCGraph *writeWrapperGraph(
    Draft &draft, GraphTransaction &transaction, RuntimeGraphDraftSession &session,
    const Family &from, ty::FunctionType *signature, const std::string &name,
    bool nameComesFromSource, const GraphTypeSubstitution *types = nullptr) {
    draft.setProgram(&session.work());
    std::vector<gc_node_ref_t> ports;
    for (ty::Type *type : signature->normTypesSpan()) {
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        ports.push_back(port);
    }
    // The functions the dispatch calls belong to the value's family: this graph names them, so they
    // are in its reference table as well as in the payloads the dispatch writes.
    for (const Variant &variant : from.variants) {
        draft.addDependency(variant.graph);
    }
    const std::vector<gc_node_ref_t> arguments(ports.begin(), ports.end() - 1);
    const gc_node_ref_t value  = ports.back();
    // The wrapper's own type declares the union of the effects of the wrapped variants it can
    // reach; its body dispatches over exactly those, so the call it writes stays inside that
    // declaration.
    std::vector<const Variant *> arms;
    for (const Variant &variant : from.variants) {
        if (fitsEffect(signature->resources(), variant.effect)) {
            arms.push_back(&variant);
        }
    }
    const gc_node_ref_t result = emitCallThroughValue(
        draft,
        transaction,
        from,
        arms,
        arguments,
        std::span<const gc_node_ref_t>{},
        value,
        signature->exitType(),
        0,
        kInvalidNodeRef,
        types);
    draft.setExitNode(result);
    // The wrapper is named after the family, whose name is made of the variants' names: it comes
    // from the source only when every variant does, since the family reaches all of them.
    draft.setNameComesFromSource(nameComesFromSource);
    auto *encoded = draft.encode(name, name);
    session.adoptGraph(encoded);
    return encoded;
}

} // namespace

const Function *
DefunctionalizeRewritePass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;

    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }

    // ---------------------------------------------------------------------------------------
    // (1) What the program holds: values of a function type, and the function each one names.
    // ---------------------------------------------------------------------------------------
    std::map<TypeId, TypePlan> plans;
    size_t nextPlanOrder = 0;
    std::map<uint64_t, std::set<gc_node_ref_t>> valueRefs; // graph id -> the nodes that hold one
    std::map<uint64_t, std::set<gc_node_ref_t>> fillRefs;  // graph id -> the closures built there
    std::map<uint64_t, std::vector<CallSite>> callsites;   // graph id -> its calls through a value
    // The shell's own graph: it builds the entry function's value and calls it, so the value is the
    // run time's and not one the program makes. The pass reads neither it nor the call through it
    // -- read, they would give the entry's signature a family and count a call the program never
    // wrote (step (5) says what a family of that signature means when the program makes values of
    // it).
    const GraphId rootGraphId =
        program->root() != nullptr ? program->root()->id() : GraphId::Invalid;

    // Collect values from the graphs the program reaches from its entry by calls and function
    // values, not through a reference to a rule's side. A rule side (left, right or condition) is
    // not code a call or a function value reaches: a closure written in one is that rule's own
    // shape, and a family that took it in would give every value of the same function type a
    // variant the program never builds. The program's declaration table lists rule sides as
    // callee and static entries too, without the rule role bit, so the reachability walk skips
    // every reference to a `ruleSide() != None` graph, whatever roles the entry carries; the
    // other reference-table entries still lead to the function values they name.
    //
    // One graph outside that walk is lowered all the same: a graph that names a function whose
    // signature the lowering rewrites. A call or a function value left with the old signature
    // aimed at a function that now has the new one is not a program, so such a graph joins the
    // set, and the set is closed again until adding one graph names no more. Every later step
    // that rewrites code reads this one set: the calls and values read in step (3), the type
    // objects collected for retyping, and the graphs committed are the lowered set. The set of
    // functions called directly still reads every graph of the program, because that is a fact
    // about a function's uses anywhere, not about which graph it was reached from.
    std::set<GraphId> loweredIds;
    const auto includeReachable = [&](GCGraph *start) {
        std::vector<const GCGraph *> fresh;
        if (start == nullptr) {
            return fresh;
        }
        for (GCGraph *graph : program->reachableFrom(std::span<GCGraph *>(&start, 1), false)) {
            if (loweredIds.insert(graph->id()).second) {
                fresh.push_back(graph);
            }
        }
        return fresh;
    };

    const auto scanValues = [&](const GCGraph *graph) {
        if (graph->id() == rootGraphId) {
            return;
        }
        const EnvTable *table = program->enclosingTable(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode &node = **it;
            ty::Type *type     = node.dataType();
            if (type == nullptr || type->code() != TypeCode::Function) {
                continue;
            }
            // A parameter of the type is where a value arrives; it is not a value the program
            // builds, and it is rewritten with the signature.
            if (node.kind == GCNodeKind::Port) {
                planOf(plans, type, nextPlanOrder);
                continue;
            }
            TypePlan &plan = planOf(plans, type, nextPlanOrder);
            if (node.kind == GCNodeKind::Bind) {
                const auto *target = program->calleeOf(table, *graph, it.ref());
                if (target == nullptr) {
                    refuseIfUnsaid(plan, "a value holds a function the program does not have");
                    continue;
                }
                const auto withs = graph->withInputsOf(it.ref());
                if (target->closureNodes().size() != withs.size()) {
                    refuseIfUnsaid(
                        plan,
                        "the closure does not fill every value the function captures");
                    continue;
                }
                variantOf(plan, *target);
                valueRefs[toValue(graph->id())].insert(it.ref());
                fillRefs[toValue(graph->id())].insert(it.ref());
                ++plan.values;
                continue;
            }
            if (node.kind == GCNodeKind::Data && node.dataIndex < 0) {
                ::Function *function = staticFunctionOf(*graph, node);
                if (function == nullptr) {
                    refuseIfUnsaid(
                        plan,
                        "a value holds something that is not a function of the program");
                    continue;
                }
                const auto *target = function->graph();
                if (!target->closureNodes().empty()) {
                    refuseIfUnsaid(
                        plan,
                        "the value does not carry the values the function captures");
                    continue;
                }
                variantOf(plan, *target);
                valueRefs[toValue(graph->id())].insert(it.ref());
                ++plan.values;
                continue;
            }
            // A function the program names as a value is a `FUNC` node: it calls nothing, it *is*
            // the value. Without captures it is the function itself, which is one of the variants;
            // with captures there is nothing here to carry them, and that is another shape (a
            // closure written as a direct reference), not this pass's to guess at.
            if (node.kind == GCNodeKind::Func) {
                const auto *target = program->calleeOf(table, *graph, it.ref());
                if (target == nullptr) {
                    refuseIfUnsaid(plan, "a value holds a function the program does not have");
                    continue;
                }
                if (!target->closureNodes().empty()) {
                    refuseIfUnsaid(
                        plan,
                        "unresolved capture, not this pass's shape: the value is a direct "
                        "reference to a function that captures");
                    continue;
                }
                variantOf(plan, *target);
                valueRefs[toValue(graph->id())].insert(it.ref());
                fillRefs[toValue(graph->id())].insert(it.ref()); // rewritten as a Fill of the tag
                ++plan.values;
                continue;
            }
            refuseIfUnsaid(plan, "a value is not a plain reference to a function");
        }
    };

    for (const GCGraph *graph : includeReachable(program->root())) {
        scanValues(graph);
    }
    for (;;) {
        bool added = false;
        // A function the scan took as a variant is itself part of the lowering: its captures can
        // become trailing parameters and its body is rewritten with the values it builds. The walk
        // from the graph that held it should already have brought it in; this closes the set even
        // if a value names a function by a reference the walk did not take.
        std::vector<GraphId> missingVariants;
        for (const auto &[id, plan] : plans) {
            (void)id;
            for (const auto &[graphId, variant] : plan.variants) {
                (void)variant;
                if (!loweredIds.contains(graphId)) {
                    missingVariants.push_back(graphId);
                }
            }
        }
        for (GraphId graphId : missingVariants) {
            if (GCGraph *graph = program->graph(graphId)) {
                for (const GCGraph *fresh : includeReachable(graph)) {
                    scanValues(fresh);
                }
                added = true;
            }
        }
        // The functions whose signatures the lowering rewrites, among the graphs it lowers: a
        // variant whose captures become trailing parameters, and a graph whose signature mentions
        // a planned function type. A rule body outside the set is not rewritten, so a function
        // only it names is not reported as rewritten here.
        std::set<GraphId> rewritten;
        for (const auto &[id, plan] : plans) {
            (void)id;
            for (const auto &[graphId, variant] : plan.variants) {
                if (!variant.captures.empty() && loweredIds.contains(graphId)) {
                    rewritten.insert(graphId);
                }
            }
        }
        for (const auto *graph : program->graphs()) {
            if (loweredIds.contains(graph->id()) && signatureMentionsPlanned(*graph, plans)) {
                rewritten.insert(graph->id());
            }
        }
        for (const auto *graph : program->graphs()) {
            if (loweredIds.contains(graph->id()) ||
                !referencesRewrittenFunction(*graph, *program, rewritten)) {
                continue;
            }
            GCGraph *start = const_cast<GCGraph *>(graph);
            for (const GCGraph *fresh : includeReachable(start)) {
                scanValues(fresh);
            }
            added = true;
        }
        if (!added) {
            break;
        }
    }
    std::vector<const GCGraph *> lowered;
    for (const auto *graph : program->graphs()) {
        if (loweredIds.contains(graph->id())) {
            lowered.push_back(graph);
        }
    }

    if (plans.empty()) {
        if (report_) {
            os << "DEFUNCTIONALIZE types=0 values=0 calls=0 refused=0\n";
        }
        return passResultFunction(program);
    }

    // ---------------------------------------------------------------------------------------
    // (3) What else reads a value, and every call through the type.
    // ---------------------------------------------------------------------------------------
    // A value handed to a parameter of another function type widens at the call: the two are one
    // family and one enum, so the parameter's type joins the family the value belongs to and is
    // substituted with its enum like any other member. Keyed by the widened type's id, naming the
    // type of the value that flows into it.
    std::map<TypeId, TypeId> mergedInto; // widened parameter type id -> the value's type id
    // A widening that is written as a wrapper instead: the parameter's type id -> the types of the
    // values handed to it. Both types stay families, so the value keeps its enum and the
    // parameter's family gains a variant that holds it.
    std::map<TypeId, std::set<TypeId>> wrapsInto;
    // The edges that carry such a value, per graph, to be wrapped once the enums exist.
    std::map<uint64_t, std::vector<WrapEdge>> wrapEdges;
    // The same graphs step (1) collected: what reads a value and every call through its type are
    // lowered together. A graph outside the set -- a derivative rule no lowered graph reaches --
    // is not rewritten, so its calls are neither counted nor widened here; counting them is what
    // let a rule body's closure into a family the program never builds.
    for (const auto *graph : lowered) {
        // The shell's own graph, as in step (1): the call it makes through the entry value is the
        // run time's, and counting it would put a call on a family the program's values make.
        if (graph->id() == rootGraphId) {
            continue;
        }
        // One graph, one table: every node read in this loop resolves its call in the same one.
        const EnvTable *table = program->enclosingTable(*graph);
        // The static function a closure is built on is not a value: the closure packs it into a
        // tag, and the node is dropped with the closure.
        std::map<gc_node_ref_t, const GCNode *> nodes;
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            nodes.emplace(it.ref(), *it);
        }
        const auto typeOf = [&](gc_node_ref_t ref) -> ty::Type * {
            const auto found = nodes.find(ref);
            return found == nodes.end() ? nullptr : found->second->dataType();
        };
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode &node      = **it;
            const gc_node_ref_t ref = it.ref();
            if (node.kind == GCNodeKind::Call) {
                const auto withs = graph->withInputsOf(ref);
                if (withs.empty()) {
                    continue;
                }
                ty::Type *calleeType = typeOf(withs.front());
                if (calleeType == nullptr || calleeType->code() != TypeCode::Function) {
                    continue;
                }
                TypePlan &plan = planOf(plans, calleeType, nextPlanOrder);
                ++plan.calls;
                const auto *calleeSignature = static_cast<const ty::FunctionType *>(calleeType);
                const GCNode *callee = nodes.at(withs.front());
                if (!graph->waitInputsOf(withs.front()).empty()) {
                    refuseIfUnsaid(plan, "a call's callee waits on something");
                }
                CallSite site;
                site.ref          = ref;
                site.callee       = calleeSignature;
                site.calleeClause = calleeSignature->resources();
                if (callee->kind == GCNodeKind::Data && callee->dataIndex < 0) {
                    if (::Function *function = staticFunctionOf(*graph, *callee)) {
                        site.variant = function->graph()->id();
                        site.known   = true;
                    }
                } else if (callee->kind == GCNodeKind::Bind) {
                    if (const auto *bound = program->calleeOf(table, *graph, withs.front())) {
                        site.variant = bound->id();
                        site.known   = true;
                    }
                } else if (callee->kind != GCNodeKind::Port) {
                    refuseIfUnsaid(
                        plan,
                        "a call reads a callee that is neither a value nor a parameter");
                }
                callsites[toValue(graph->id())].push_back(site);
            }
            // Nothing else may read a value of the family -- a parameter as much as a value this
            // graph builds: the rewrite changes what the type is, and a reader that does not take
            // the tag (a higher-order operator such as `map`, which calls the value inside the
            // operator) would be handed an enum where it expects a function.
            const auto checkReader = [&](std::span<const gc_node_ref_t> inputs) {
                for (gc_node_ref_t input : inputs) {
                    ty::Type *inputType = typeOf(input);
                    // A value of a stream type is a recipe and holds no function value (design
                    // principles 5.1), so it is no value of any family this pass rewrites: it is
                    // carried as it stands, whatever the graph keeps it in.
                    ty::Type *signature = inputType;
                    if (signature == nullptr || signature->code() != TypeCode::Function) {
                        continue;
                    }
                    const auto planned = plans.find(signature->typeId());
                    if (planned == plans.end()) {
                        continue;
                    }
                    const auto withs = graph->withInputsOf(ref);
                    const bool readsAsCallee =
                        node.kind == GCNodeKind::Call && !withs.empty() && withs.front() == input;
                    // A value handed to another function is read where the callee declares it, and
                    // that declaration is the same type: it is substituted with the value's. A call
                    // writes its arguments in the norm inputs whether the callee is named (a `FUNC`
                    // node) or is a value the graph reads (a `CALL` node, whose callee is its first
                    // with input): both are the callee's own parameters, and a parameter of a
                    // function type is where a value of another family arrives.
                    const auto norms = graph->normInputsOf(ref);
                    const bool callsSomeone =
                        node.kind == GCNodeKind::Func || node.kind == GCNodeKind::Call;
                    bool readsAsArgument =
                        callsSomeone && std::find(norms.begin(), norms.end(), input) != norms.end();
                    if (!readsAsArgument && node.kind == GCNodeKind::Call) {
                        readsAsArgument = std::find(
                                              withs.begin() + (withs.empty() ? 0 : 1),
                                              withs.end(),
                                              input) != withs.end();
                    }
                    if (!readsAsCallee && !readsAsArgument) {
                        // A value the graph puts into a slot of a composite it is building is
                        // carried, not called: a closure's construction keeps what it captures in
                        // the slots its function names, and the family that owns the closure
                        // carries those same slots as the variant's payload, so a captured value
                        // goes in as whatever it becomes.
                        if (node.kind != GCNodeKind::Bind) {
                            refuseIfUnsaid(
                                planned->second,
                                "the value is read by a node that is not a call");
                        }
                    }
                    // A value handed to a parameter declared as another function type is a widening
                    // at the call: a lambda that returns the value of its write is written where
                    // the parameter says `void`, which is a function type of its own. Two ways to
                    // write it, and which one depends on what the parameter's own type is:
                    //
                    // * the parameter's type builds no value: the value flows from its family into
                    //   that type and the two are one family -- the parameter's type becomes the
                    //   enum of the family the value belongs to, so no second form of a function
                    //   value is left;
                    // * the parameter's type builds values of its own: folding the two into one
                    // enum
                    //   would call those values with a tag that is not theirs, so the two stay two
                    //   families and the value is wrapped -- the parameter's family gains a variant
                    //   whose one field is the value family's enum, and the wrapper that variant
                    //   names calls the value and drops what it gives.
                    if (readsAsArgument) {
                        const ty::FunctionType *signature = nullptr;
                        if (node.kind == GCNodeKind::Call && !withs.empty()) {
                            ty::Type *calleeType = typeOf(withs.front());
                            if (calleeType != nullptr && calleeType->code() == TypeCode::Function) {
                                signature = static_cast<const ty::FunctionType *>(calleeType);
                            }
                        } else if (node.kind == GCNodeKind::Func) {
                            if (const auto *callee = program->calleeOf(table, *graph, ref)) {
                                signature = callee->funcType();
                            }
                        }
                        if (signature != nullptr) {
                            bool declared = false;
                            for (const auto &span :
                                 {signature->withTypesSpan(), signature->normTypesSpan()}) {
                                for (const ty::Type *param : span) {
                                    auto *written = const_cast<ty::Type *>(param);
                                    declared      = declared || written->equals(inputType) ||
                                                    sameFamily(written, inputType);
                                }
                            }
                            if (!declared) {
                                for (const auto &span :
                                     {signature->withTypesSpan(), signature->normTypesSpan()}) {
                                    for (const ty::Type *param : span) {
                                        auto *written = const_cast<ty::Type *>(param);
                                        if (written->code() != TypeCode::Function ||
                                            written->equals(inputType) ||
                                            sameFamily(written, inputType)) {
                                            continue;
                                        }
                                        // A function type of the parameter's own kind that
                                        // builds a value somewhere is a family of its own: the
                                        // widening would have to be written as a conversion, and
                                        // that needs a wrapper this pass cannot make. Stopping
                                        // names the program, which is what a defect of the compiler
                                        // owes the reader -- not a half-lowered graph.
                                        bool buildsOwn = false;
                                        for (const auto &[otherId, other] : plans) {
                                            buildsOwn =
                                                buildsOwn || (other.values > 0 &&
                                                              (other.type->equals(written) ||
                                                               sameFamily(other.type, written)));
                                        }
                                        if (buildsOwn) {
                                            // The parameter's own type builds values, so it stays a
                                            // family of its own: folding the two into one enum
                                            // would call those values with a tag that is not
                                            // theirs. The widening is written instead -- the
                                            // parameter's family gains a variant whose one field is
                                            // the value family's enum, and the wrapper that variant
                                            // names calls the value and drops what it gives. This
                                            // edge is the place the value is wrapped, once the
                                            // enums exist.
                                            wrapsInto[written->typeId()].insert(
                                                planned->second.type->typeId());
                                            planOf(plans, written, nextPlanOrder);
                                            wrapEdges[toValue(graph->id())].push_back(
                                                WrapEdge{
                                                    .node  = ref,
                                                    .value = input,
                                                    .into  = written,
                                                    .from  = planned->second.type});
                                            return;
                                        }
                                        mergedInto[written->typeId()] =
                                            planned->second.type->typeId();
                                        // The widened type is a member of the family from here on,
                                        // so it is a plan like any other: its calls are counted
                                        // there, and its objects follow the substitution.
                                        planOf(plans, written, nextPlanOrder);
                                    }
                                }
                            }
                        }
                    }
                }
            };
            checkReader(graph->normInputsOf(ref));
            checkReader(graph->withInputsOf(ref));
        }
    }

    // A function whose captures become parameters cannot also be called directly: that call does
    // not pass them. Every graph of the program is read here, not only the lowered set: a direct
    // call is a fact about the function's uses anywhere, and a caller outside the set is still
    // collected above when the call names a function whose signature is rewritten. The refusal
    // must not depend on which graph the caller was reached from.
    std::set<GraphId> directlyCalled;
    for (const auto *graph : program->graphs()) {
        const EnvTable *table = program->enclosingTable(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if ((**it).kind != GCNodeKind::Func) {
                continue;
            }
            if (const auto *callee = program->calleeOf(table, *graph, it.ref())) {
                directlyCalled.insert(callee->id());
            }
        }
    }

    // ---------------------------------------------------------------------------------------
    // (4) One family per type: the signatures that are one value's type, effect qualifiers aside.
    // ---------------------------------------------------------------------------------------
    std::vector<Family> families;
    std::set<TypeId> assigned;
    for (auto &[id, plan] : plans) {
        // A widened type is not a family of its own: it joins the family the value that flows into
        // it belongs to, and its calls are that family's calls.
        if (assigned.count(id) != 0 || mergedInto.count(id) != 0) {
            continue;
        }
        families.emplace_back();
        Family &family = families.back();
        for (auto &[otherId, other] : plans) {
            if (assigned.count(otherId) != 0) {
                continue;
            }
            // A widened type joins the family of the value that flows into it. The value's own type
            // may be another object of that family, so the relation is to its signature and not to
            // the id the widening was recorded with.
            bool same = sameFamily(plan.type, other.type);
            if (!same) {
                const auto merge = mergedInto.find(otherId);
                const auto target =
                    merge != mergedInto.end() ? plans.find(merge->second) : plans.end();
                same = target != plans.end() && sameFamily(plan.type, target->second.type);
            }
            if (!same) {
                continue;
            }
            assigned.insert(otherId);
            family.members.push_back(&other);
        }
    }
    for (Family &family : families) {
        for (TypePlan *member : family.members) {
            family.values += member->values;
            family.calls += member->calls;
            if (family.refuse.empty()) {
                family.refuse = member->refuse;
            }
            for (const auto &[graphId, variant] : member->variants) {
                const bool known = std::any_of(
                    family.variants.begin(),
                    family.variants.end(),
                    [&](const Variant &seen) { return seen.graph == variant.graph; });
                if (!known) {
                    family.variants.push_back(variant);
                }
            }
        }
        // The tag of a variant is its position, and one enum names each variant once: two
        // functions of one family can be written with no name of their own (two lambdas).
        std::sort(
            family.variants.begin(),
            family.variants.end(),
            [](const Variant &left, const Variant &right) {
                return left.name != right.name ? left.name < right.name : left.graph < right.graph;
            });
        std::set<std::string> used;
        for (Variant &variant : family.variants) {
            std::string name = variant.name;
            size_t suffix    = 2;
            while (used.contains(name)) {
                name = variant.name + "_" + std::to_string(suffix++);
            }
            used.insert(name);
            variant.name = name;
        }
        for (size_t tag = 0; tag < family.variants.size(); ++tag) {
            family.variants[tag].tag = tag;
        }
        if (family.refuse.empty()) {
            for (const Variant &variant : family.variants) {
                if (!variant.captures.empty() && directlyCalled.contains(variant.graph)) {
                    family.refuse = "the function is called directly where its captures are not "
                                    "arguments";
                    break;
                }
            }
        }
        if (family.values == 0 && family.refuse.empty()) {
            family.refuse = "the type has no value the program builds";
        }
    }

    // A family that only a parameter's type brings into being -- no value of it is built and no
    // call goes through it -- is nobody's business: there is nothing for the pass to lower, and
    // leaving it out of the count rather than refusing it is what the entry's own type gets
    // below. A program can have one without writing any function value: a unit's output is all
    // its declared function graphs, whether or not anything calls them, and a `with` parameter of
    // a function type is a Port of that type in the callee's graph. Refusing it would report a
    // family the program never used as one the pass could not see whole. A family the pass met a
    // value of and could not lower keeps its reason and is still reported: only the empty family
    // (and the reason that says it is empty) is left out.
    std::erase_if(families, [](const Family &family) {
        const bool noValueReason =
            family.refuse.empty() || family.refuse == "the type has no value the program builds";
        return family.values == 0 && family.calls == 0 && noValueReason;
    });

    // ---------------------------------------------------------------------------------------
    // (5) The entry function.
    // ---------------------------------------------------------------------------------------
    // The signature the shell calls. The root graph is itself a function of this shape, and the
    // value the shell builds for the entry carries it too; step (1) does not read the root graph,
    // so no family is made from that value, and what is left here is a family of the same signature
    // that the program's own values make.
    ty::Type *entrySignature = nullptr;
    if (const auto *rootFunction = program->root()->funcType()) {
        entrySignature = const_cast<ty::Type *>(static_cast<const ty::Type *>(rootFunction));
        for (const ty::Type *param : rootFunction->normTypesSpan()) {
            for (Family &family : families) {
                if (!family.refuse.empty()) {
                    continue;
                }
                std::vector<const ty::Type *> targets;
                targets.reserve(family.members.size());
                for (const TypePlan *member : family.members) {
                    targets.push_back(member->type);
                }
                if (mentions(param, targets)) {
                    family.refuse = "the type is an argument of the entry function";
                }
            }
        }
        // A family that names the entry's signature and holds no value the program makes is the
        // shell's own: leaving it out of the count rather than refusing it keeps the pass from
        // reporting the program's own entry as something it gave up on. A family of that signature
        // that does hold a value the program makes is not this one -- matching on the signature
        // alone read "the entry's signature" as "the entry's value", and swallowed every family of
        // a signature the entry happened to have as well (a `() => void` value, once the entry
        // stopped declaring a result of its own).
        std::erase_if(families, [&](const Family &family) {
            return family.values == 0 && sameFamily(family.members.front()->type, entrySignature);
        });
    }

    // ---------------------------------------------------------------------------------------
    // (5b) Families that hold one another.
    //
    // A lowered family may not hold, or be held by, a family left as written: its signature would
    // still say the other's function type -- `(int, () => int..)`, say -- while a value of it
    // became a tag, and a graph that carries both forms is one no later pass can type. A family
    // whose signature names another is one value's signature: the inner function type in the outer
    // signature becomes the inner family's enum, which is the same rule as the widening above -- a
    // value flowing from one family into another, one form and one enum for both.
    //
    // The nested lowering is one rewrite: a family is lowered together with every family its
    // signature holds, and every enum is declared before any graph is retyped, so the signature of
    // a function of the outer type says the inner family's enum where it wrote the inner function
    // type, and a call it makes reaches a tag it can dispatch on. So this rule now says one thing
    // only: a family is left as written when a family its signature holds is left as written,
    // because then there is no inner enum to write in its place. It is not an allowance for
    // lowering half a nesting -- that state is the one the rule exists to prevent.
    for (bool changed = true; changed;) {
        changed = false;
        for (Family &family : families) {
            if (!family.refuse.empty()) {
                continue;
            }
            const ty::Type *own = family.members.front()->type;
            for (const Family &other : families) {
                const ty::Type *theirs = other.members.front()->type;
                if (other.refuse.empty() || &other == &family) {
                    continue;
                }
                std::vector<const ty::Type *> ownTargets;
                std::vector<const ty::Type *> otherTargets;
                for (const TypePlan *member : family.members) {
                    ownTargets.push_back(member->type);
                }
                for (const TypePlan *member : other.members) {
                    otherTargets.push_back(member->type);
                }
                if (!(mentions(own, otherTargets) || mentions(theirs, ownTargets))) {
                    continue;
                }
                family.refuse = std::format(
                    "its type and '{}' name one another, and that one is left as written",
                    theirs->toString());
                changed = true;
                break;
            }
        }
    }

    std::vector<Family *> accepted;
    for (Family &family : families) {
        if (family.refuse.empty() && family.values != 0 && !family.variants.empty()) {
            accepted.push_back(&family);
        }
    }
    // The program's order, not the type table's: a family stands at the lowest graph id among its
    // variants. The families were keyed by their member type ids, which is the order the type table
    // gave them, and that order can differ from the order the program writes its functions in.
    const auto familyOrder = [](const Family *family) {
        GraphId first = GraphId::Invalid;
        for (const Variant &variant : family->variants) {
            if (variant.graph != GraphId::Invalid &&
                (first == GraphId::Invalid || variant.graph < first)) {
                first = variant.graph;
            }
        }
        return first;
    };
    std::sort(accepted.begin(), accepted.end(), [&](const Family *left, const Family *right) {
        return familyOrder(left) < familyOrder(right);
    });
    // A pass that silently gives up looks exactly like one that found nothing to do: every family
    // it leaves as written is named with the reason, on the report line and as a warning. The run
    // `std::opt` makes of this step says nothing: its report would be written on the program's own
    // output, and the program did not ask for it.
    const auto reportRefused = [&] {
        if (!report_) {
            return;
        }
        for (Family &family : families) {
            if (family.refuse.empty()) {
                continue;
            }
            const ty::Type *shown  = shownFamilyType(family);
            const std::string type = shown != nullptr ? shown->toString() : std::string("?");
            os << "DEFUNCTIONALIZE refused='" << type << "' reason='" << family.refuse << "'\n";
            if (context_ != nullptr) {
                // The diagnostic's own text is "Defunctionalization left {0} as written.", so the
                // argument is the type and the reason as one clause, not a second sentence.
                raisePassWarning(
                    *context_,
                    camel::core::error::RuntimeDiag::DefunctionalizationIncomplete,
                    camel::source::kInvalidOriginId,
                    std::format("'{}' ({})", type, family.refuse));
            }
        }
    };
    if (accepted.empty()) {
        if (report_) {
            os << "DEFUNCTIONALIZE types=0 values=0 calls=0 refused=" << families.size() << "\n";
        }
        reportRefused();
        return passResultFunction(program);
    }

    // ---------------------------------------------------------------------------------------
    // (5c) The families a widening wraps, and the order their enums are declared in.
    //
    // A wrapper variant holds the enum of the family it wraps, so that enum has to exist first: the
    // relation is acyclic or the widening cannot be written, and a cycle is named rather than half
    // lowered. A value whose family is left as written is refused here too -- an enum cannot hold a
    // function value.
    // ---------------------------------------------------------------------------------------
    std::map<TypeId, Family *> familyOfType; // a member type's id -> its family
    for (Family *family : accepted) {
        for (const TypePlan *member : family->members) {
            familyOfType[member->type->typeId()] = family;
        }
    }
    // The program's order for a wrapper: the first widening edge that asks for it, read by graph
    // id and then by the order of the graph's nodes. A wrapper's variant name, tag and graph are
    // placed by this order, not by the type ids of the two families it joins.
    std::map<std::pair<TypeId, TypeId>, uint64_t> wrapOrder;
    uint64_t nextWrapOrder = 0;
    for (const auto &[graphId, edges] : wrapEdges) {
        (void)graphId;
        for (const WrapEdge &edge : edges) {
            wrapOrder.try_emplace(
                std::pair<TypeId, TypeId>{edge.into->typeId(), edge.from->typeId()},
                nextWrapOrder++);
        }
    }
    // The families a widening wraps, per parameter type: one wrapper variant per (parameter type,
    // value family) pair. Two parameters of one family may declare different effects, and a
    // wrapper's own type declares the union of the effects of the variants it can reach, so each
    // parameter type gets the wrapper that fits it.
    struct WrapTarget {
        TypeId intoId;
        TypeId fromId;
        const Family *from;
    };
    std::map<const Family *, std::vector<WrapTarget>> wraps;
    for (const auto &[intoId, fromIds] : wrapsInto) {
        const auto intoFound = familyOfType.find(intoId);
        if (intoFound == familyOfType.end()) {
            continue;
        }
        const auto writtenFound = plans.find(intoId);
        if (writtenFound == plans.end() || writtenFound->second.type == nullptr ||
            writtenFound->second.type->code() != TypeCode::Function) {
            continue;
        }
        Family *into         = intoFound->second;
        const auto *intoType = static_cast<const ty::FunctionType *>(writtenFound->second.type);
        for (TypeId fromId : fromIds) {
            const auto fromFound = familyOfType.find(fromId);
            if (fromFound == familyOfType.end()) {
                // The value's family is not lowered: a variant cannot hold a function value, so the
                // parameter's family is left as written and named.
                if (into->refuse.empty()) {
                    into->refuse = "its parameter takes a value of a function type that is left as "
                                   "written";
                }
                continue;
            }
            const Family *from = fromFound->second;
            if (from == into) {
                continue; // the two are one family already
            }
            const auto *fromType =
                static_cast<const ty::FunctionType *>(from->members.front()->type);
            // The wrapper is one function of the parameter's type: its with-parameters would have
            // to be handed on to the value, and a graph the pass writes has no with-parameter of
            // its own. A signature that declares one is named instead of written wrongly -- and
            // both sides are named, because leaving only one of them lowered is the half-lowered
            // graph this step exists to remove.
            if (intoType->withTypesCount() != 0 || fromType->withTypesCount() != 0) {
                if (into->refuse.empty()) {
                    into->refuse = "the widening needs a wrapper and the signature declares "
                                   "with-parameters";
                }
                if (from->refuse.empty()) {
                    const_cast<Family *>(from)->refuse =
                        "a value of it is widened into a signature that declares with-parameters";
                }
                continue;
            }
            const auto seen = wraps.find(into);
            const bool known =
                seen != wraps.end() &&
                std::any_of(seen->second.begin(), seen->second.end(), [&](const auto &entry) {
                    return entry.intoId == intoId && entry.from == from;
                });
            if (!known) {
                wraps[into].push_back(WrapTarget{intoId, fromId, from});
            }
        }
    }
    for (auto &[into, entries] : wraps) {
        (void)into;
        std::stable_sort(
            entries.begin(),
            entries.end(),
            [&](const WrapTarget &left, const WrapTarget &right) {
                const auto leftOrder  = wrapOrder.find({left.intoId, left.fromId});
                const auto rightOrder = wrapOrder.find({right.intoId, right.fromId});
                if (leftOrder == wrapOrder.end() || rightOrder == wrapOrder.end()) {
                    return leftOrder != wrapOrder.end() && rightOrder == wrapOrder.end();
                }
                return leftOrder->second < rightOrder->second;
            });
    }
    if (!wraps.empty()) {
        // The enums are declared depth first: a family's wrappers are declared before it.
        std::vector<Family *> ordered;
        std::set<const Family *> done, active;
        const auto visit = [&](Family *family, const auto &self) -> void {
            if (done.contains(family)) {
                return;
            }
            if (active.contains(family)) {
                // Defensive, and not reachable today: an edge of the wrapping relation comes from a
                // value widened into a parameter, which needs the parameter's signature to declare
                // a `void` result and both signatures' parameters to be the same
                // (`acceptsAsResult`, type/composite/func.h). Every family in a would-be cycle
                // therefore has the same parameters and a `void` result -- one family -- and that
                // pair is skipped above before it is recorded (`from == into`), so no cycle is ever
                // built. It is raised as a defect because a cycle would mean the pass wrote a
                // wrapper that calls itself, and a named defect beats a graph nobody can type;
                // there is no test for it because no program could reach it.
                const ty::Type *shown = shownFamilyType(*family);
                throw std::runtime_error(
                    std::format(
                        "the widening of '{}' needs a wrapper that would call itself (a defect of "
                        "the "
                        "pass, not of the program)",
                        shown != nullptr ? shown->toString() : std::string("?")));
            }
            active.insert(family);
            const auto found = wraps.find(family);
            if (found != wraps.end()) {
                for (const auto &entry : found->second) {
                    self(const_cast<Family *>(entry.from), self);
                }
            }
            active.erase(family);
            done.insert(family);
            ordered.push_back(family);
        };
        for (Family *family : accepted) {
            visit(family, visit);
        }
        accepted = std::move(ordered);
        // A family refused while the wrapper relation was read is not lowered after all.
        std::erase_if(accepted, [](const Family *family) { return !family->refuse.empty(); });
        if (accepted.empty()) {
            if (report_) {
                os << "DEFUNCTIONALIZE types=0 values=0 calls=0 refused=" << families.size()
                   << "\n";
            }
            reportRefused();
            return passResultFunction(program);
        }
    }

    // A call through a parameter reaches only the variants the effect its callee's type declares
    // allows (design principles 7.2: the union of the variants that actually flow there). The
    // guard below is what lets every dispatch this pass writes name only those variants; a family
    // with a call through a value that no variant of it can fit is left whole and named here,
    // before any enum exists, like every other family the pass cannot lower.
    //
    // The wrapper each widening adds is a variant of its parameter's family too, and the call that
    // made the widening reachable may be the one that reaches it: its effect is worked out here the
    // way the wrapper graph declares it below (the union of the effects of the wrapped family's
    // variants the parameter's type allows), so that call is not counted as reaching nothing.
    // The effect a wrapper declares is the union of the effects of the wrapped family's variants
    // the parameter's type at this widening allows, and the wrapper graph dispatches over exactly
    // those variants. One place, read twice: here by the guard below (a call the wrapper is the
    // answer to may reach it) and below by the wrapper graph (its type and its arms).
    const auto wrapperEffectOf = [&](const ty::FunctionType *intoType,
                                     const Family *from) -> sem::ResourceSignature {
        sem::ResourceSignature effect;
        effect.mode = sem::ResourceSignature::Mode::Concrete;
        for (const Variant &variant : from->variants) {
            if (fitsEffect(intoType->resources(), variant.effect)) {
                effect = sem::both(effect, variant.effect);
            }
        }
        return effect;
    };
    std::map<const Family *, std::vector<sem::ResourceSignature>> wrapperEffects;
    for (const auto &[into, entries] : wraps) {
        for (const auto &entry : entries) {
            const auto intoId       = entry.intoId;
            const auto from         = entry.from;
            const auto writtenFound = plans.find(intoId);
            if (writtenFound == plans.end() || writtenFound->second.type == nullptr ||
                writtenFound->second.type->code() != TypeCode::Function) {
                continue;
            }
            const auto *intoType = static_cast<const ty::FunctionType *>(writtenFound->second.type);
            wrapperEffects[into].push_back(wrapperEffectOf(intoType, from));
        }
    }
    for (const GCGraph *graph : lowered) {
        const auto found = callsites.find(toValue(graph->id()));
        if (found == callsites.end()) {
            continue;
        }
        for (const CallSite &site : found->second) {
            if (site.known || site.callee == nullptr) {
                continue;
            }
            // A function type is structural: the type a call site names may be an equal object with
            // another id than the member it matches, so the family is found by structure.
            Family *family = nullptr;
            for (Family *candidate : accepted) {
                for (const TypePlan *member : candidate->members) {
                    if (sameFamily(const_cast<ty::Type *>(site.callee), member->type)) {
                        family = candidate;
                        break;
                    }
                }
                if (family != nullptr) {
                    break;
                }
            }
            if (family == nullptr || !family->refuse.empty()) {
                continue;
            }
            const bool fits = std::any_of(
                family->variants.begin(),
                family->variants.end(),
                [&](const Variant &variant) {
                    return fitsEffect(site.calleeClause, variant.effect);
                });
            const auto wrapped        = wrapperEffects.find(family);
            const bool reachesWrapper = wrapped != wrapperEffects.end() &&
                                        std::any_of(
                                            wrapped->second.begin(),
                                            wrapped->second.end(),
                                            [&](const sem::ResourceSignature &effect) {
                                                return fitsEffect(site.calleeClause, effect);
                                            });
            if (!fits && !reachesWrapper) {
                family->refuse =
                    "a call through one of its values reaches no variant the effect its callee "
                    "declares allows";
            }
        }
    }
    std::erase_if(accepted, [](const Family *family) { return !family->refuse.empty(); });
    if (accepted.empty()) {
        if (report_) {
            os << "DEFUNCTIONALIZE types=0 values=0 calls=0 refused=" << families.size() << "\n";
        }
        reportRefused();
        return passResultFunction(program);
    }

    // ---------------------------------------------------------------------------------------
    // (6) The enum per family, and the table that retypes every object equal to a member.
    //
    // A function type is structural: the same signature may be a different object with a different
    // id, one per place it is written. The table names ids, so every object equal to a member goes
    // in it -- from node types and from the signature of every graph. Missing one leaves half the
    // program on the old type, which is the state the rebuild cannot run in.
    // ---------------------------------------------------------------------------------------
    std::map<TypeId, std::set<ty::Type *>> equivalents; // member type id -> equal objects

    const auto noteType = [&](ty::Type *type) {
        if (type == nullptr) {
            return;
        }
        for (Family *family : accepted) {
            for (TypePlan *member : family->members) {
                // A family is its signature with every resource clause it is written with (design
                // principles 7.2), so an object that differs from a member only in the clause is a
                // member too: a call would otherwise hand the tag to a signature that still says
                // the function type.
                const bool memberOf = type->equals(member->type) || sameFamily(type, member->type);
                if (memberOf) {
                    equivalents[member->type->typeId()].insert(type);
                }
            }
        }
    };
    // Only the graphs the lowering rewrites are retyped. A derivative rule left outside the
    // collected set keeps its old function types: retyping it without rewriting the closures in
    // its body would leave its signature and its nodes on two different types. Every object equal
    // to a member inside a lowered graph goes in the table, so no lowered graph keeps half a type.
    for (const auto *graph : lowered) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            noteType((**it).dataType());
        }
        const auto *signature = graph->funcType();
        if (signature != nullptr) {
            for (ty::Type *type : signature->withTypesSpan()) {
                noteType(type);
            }
            for (ty::Type *type : signature->normTypesSpan()) {
                noteType(type);
            }
            noteType(signature->exitType());
        }
    }

    GraphTypeSubstitution types;
    std::map<TypeId, Family *> familyOfEnum;         // enum type id -> the family it stands for
    std::map<GraphId, const Family *> familyOfGraph; // a variant's function -> its family
    std::map<const Family *, ty::EnumType *> enumOfFamily;
    std::vector<Wrapper> wrappers;
    // Every family's enum is declared and named in the table before any variant is typed: a
    // variant's capture may be a value of another family (a closure that captured a function
    // value), and the field it is stored in then names that family's enum -- the value the node
    // holds once the lowering is done. The prototype comes before the definition so a family's own
    // value can be a capture too; nothing reads a prototype's variants before the commit below
    // retypes the graphs.
    std::map<const Family *, ty::EnumDecl *> declOfFamily;
    {
        size_t index = 0;
        for (Family *family : accepted) {
            const std::string name = "FnValue_" + identifierOf(family->variants.front().name, "f") +
                                     "_" + std::to_string(index++);
            ty::EnumDecl *decl     = ty::EnumDecl::create(name, {});
            ty::EnumType *enumType = decl->prototype();
            for (TypePlan *member : family->members) {
                for (ty::Type *type : equivalents[member->type->typeId()]) {
                    types.replace(type, enumType);
                }

                types.replace(member->type, enumType);
                types.replaceFamily(member->type, enumType);
            }
            familyOfEnum.emplace(enumType->typeId(), family);
            enumOfFamily.emplace(family, enumType);
            declOfFamily.emplace(family, decl);
        }
    }
    // A variant's field is typed as the value stored in it after this pass's lowering: the table's
    // answer for the capture, the same answer `argumentsOf` reads a capture out by. A function
    // value therefore stands in the field as its family's enum, and a capture that holds one
    // inside a tuple or struct is the same type the retype gives the node that holds it. A field
    // left as the function type it was written with would have the read side trace a tag as a
    // function (Variant::updateRefs on a published value).
    const auto fieldTypesOf = [&](const Variant &variant) {
        std::vector<ty::Type *> fields;
        fields.reserve(variant.captures.size());
        for (ty::Type *capture : variant.captures) {
            fields.push_back(types.apply(capture));
        }
        return fields;
    };
    for (Family *family : accepted) {
        ty::EnumDecl *decl = declOfFamily.at(family);
        std::vector<ty::EnumVariant> variants;
        for (const Variant &variant : family->variants) {
            ty::EnumVariant declared;
            declared.name = variant.name;
            if (variant.captures.empty()) {
                declared.shape = ty::VariantShape::Unit;
            } else {
                declared.shape      = ty::VariantShape::Tuple;
                declared.fieldTypes = fieldTypesOf(variant);
                declared.fieldOrigins.assign(
                    variant.captures.size(),
                    camel::source::kInvalidOriginId);
            }
            variants.push_back(std::move(declared));
        }
        // One more variant for each widening this family wraps: its one field is the enum of the
        // family the value belongs to, and its function is the wrapper that dispatches over it. The
        // wrapper's graph is written in the commit below, so the variant is added to the family now
        // and names its graph then; until it is named no call can reach it.
        const auto wrappedHere = wraps.find(family);
        if (wrappedHere != wraps.end()) {
            for (const auto &entry : wrappedHere->second) {
                const auto intoId   = entry.intoId;
                const auto from     = entry.from;
                const auto fromEnum = enumOfFamily.find(from);
                if (fromEnum == enumOfFamily.end() || family->refuse.length() != 0) {
                    continue;
                }
                const auto writtenFound = plans.find(intoId);
                if (writtenFound == plans.end() || writtenFound->second.type == nullptr ||
                    writtenFound->second.type->code() != TypeCode::Function) {
                    continue;
                }
                const auto *intoType =
                    static_cast<const ty::FunctionType *>(writtenFound->second.type);
                // The wrapper's own type declares the effect `wrapperEffectOf` reads from the
                // parameter's type at this widening; its body dispatches over exactly the variants
                // that union is taken over.
                const sem::ResourceSignature effect = wrapperEffectOf(intoType, from);
                ty::EnumVariant declared;
                const size_t tag    = variants.size();
                declared.name       = std::format("wrap${}", tag);
                declared.shape      = ty::VariantShape::Tuple;
                declared.fieldTypes = {fromEnum->second};
                declared.fieldOrigins.assign(1, camel::source::kInvalidOriginId);
                variants.push_back(std::move(declared));
                Variant wrapped;
                wrapped.name     = std::format("wrap${}", tag);
                wrapped.tag      = tag;
                wrapped.captures = {fromEnum->second};
                wrapped.effect   = effect;
                family->variants.push_back(wrapped);
                wrappers.push_back(
                    Wrapper{
                        .into   = family,
                        .from   = from,
                        .tag    = tag,
                        .type   = intoType,
                        .effect = effect});
            }
        }
        decl->define(std::move(variants));
        for (const Variant &variant : family->variants) {
            // A wrapper variant names its graph in the commit below; until then it has none.
            if (variant.graph != GraphId::Invalid) {
                familyOfGraph.emplace(variant.graph, family);
            }
        }
    }
    // Every field of a lowered family's enum names what the value stored there is: no field
    // type-names a function type this pass lowered, because those values are tags now. A field
    // that does is this pass's defect (the table answered a capture wrongly), not the program's,
    // and it is caught here, where the declaration is made, rather than at the publish that
    // traces the value.
    {
        std::vector<const ty::Type *> loweredTypes;
        for (const Family *family : accepted) {
            for (const TypePlan *member : family->members) {
                loweredTypes.push_back(member->type);
            }
        }
        for (const Family *family : accepted) {
            const ty::EnumDecl *decl = declOfFamily.at(family);
            for (const ty::EnumVariant &declared : decl->variants()) {
                for (const ty::Type *field : declared.fieldTypes) {
                    GUARD(
                        !mentions(field, loweredTypes),
                        std::format(
                            "A variant field of the function-family enum '{}' still names the "
                            "lowered function type '{}': the value stored there is the tag of "
                            "that type's family, not a function (a defect of the pass)",
                            decl->name(),
                            field != nullptr ? field->toString() : std::string("-")));
                }
            }
        }
    }

    GraphRetypeOptions options;
    options.leaveStaticObjects = true; // the value's object is replaced by the node rewrite below
    // A graph stays a function: the pass replaces the *values* of the function type, and the
    // signature of a function that is one of them keeps its shape.
    options.leaveSignatures = true;
    // The entry function's own value keeps the shape the run time built it in. The substitution
    // names the entry's signature like any other member of a family -- the program's `() => void`
    // values are ones the program makes, this one is the shell's -- so the root graph, which step
    // (1) does not read either, is the one place the table's answer is not the answer. Only a node
    // of the entry's own signature is kept: everything else in that graph follows the substitution
    // as usual.
    const auto keepEntryValue = [signature = entrySignature](
                                    const GraphTransaction &,
                                    gc_node_ref_t,
                                    GCNodeKind,
                                    ty::Type *oldType,
                                    ty::Type *) -> ty::Type * {
        return oldType != nullptr && sameFamily(oldType, signature) ? oldType : nullptr;
    };

    // ---------------------------------------------------------------------------------------
    // (7) One commit: the type of every value, its constructor and its call change together.
    // ---------------------------------------------------------------------------------------
    const auto tagOf = [](const Family &family, GraphId graph) -> const Variant * {
        for (const Variant &variant : family.variants) {
            if (variant.graph == graph) {
                return &variant;
            }
        }
        return nullptr;
    };
    const auto familyAt = [&](ty::Type *type) -> const Family * {
        if (type == nullptr) {
            return nullptr;
        }
        const auto found = familyOfEnum.find(type->typeId());
        return found == familyOfEnum.end() ? nullptr : found->second;
    };

    size_t rewroteValues = 0, rewroteCalls = 0;
    // The rewrite is one session, so nothing of an attempt that cannot be committed reaches the
    // program. What breaks inside it -- a graph the encoder refuses, a signature that does not
    // match its ports -- is the pass's own work and not the program's, so it is raised rather than
    // caught: a pass that throws is reported as `PassInternalError` (execute/pass.cpp), while
    // catching here would turn a defect into a warning and hand the pipeline the program as
    // written, which is the one state this step exists to keep out of a graph.
    {
        RuntimeGraphDraftSession session(context_, program);
        // The wrappers the widenings need, written before anything is rewritten: a variant of the
        // parameter's family names one, and every call through that family reaches it. Each takes
        // the parameter's own parameters and, last, the enum of the family the value belongs to.
        std::set<GraphId> wrappedGraphs;
        for (Wrapper &wrapper : wrappers) {
            const auto fromEnum = enumOfFamily.find(wrapper.from);
            if (fromEnum == enumOfFamily.end() || wrapper.into->members.empty()) {
                continue;
            }
            const auto *intoType = wrapper.type;
            if (intoType == nullptr || intoType->code() != TypeCode::Function) {
                continue;
            }
            // The signature is rebuilt rather than replaced, as the captured parameters are: it
            // keeps the names of the parameters, their kinds and the effect it publishes -- the
            // union of the effects of the wrapped variants it can reach.
            ty::FunctionTypeFactory factory;
            const bool named = intoType->hasArgNames();
            factory.setHasCompileInfo(named);
            factory.setResources(wrapper.effect);
            const size_t withCount = intoType->withTypesCount();
            for (size_t i = 0; i < intoType->normTypesCount(); ++i) {
                const std::string paramName =
                    named ? std::string(intoType->argNameAt(withCount + i)) : std::string();
                factory.addNormArg(paramName, intoType->normTypeAt(i), intoType->normIsVarAt(i));
            }
            factory.addNormArg(std::string(), fromEnum->second, false);
            factory.setExitType(intoType->hasExitType() ? intoType->exitType() : ty::Type::Void());
            ty::FunctionType *signature = factory.build();
            auto transaction =
                GraphTransaction::open(session.context()->graphIds().allocate(), signature);
            // `{family}$wrap` is made of the variants' names, so it is a source name only when
            // every variant's is: the wrapper can reach any of them.
            const bool wrapperNameFromSource =
                std::ranges::all_of(wrapper.into->variants, [&](const Variant &variant) {
                    const GCGraph *const variantGraph = session.work().graph(variant.graph);
                    return variantGraph == nullptr || variantGraph->nameComesFromSource();
                });
            auto *made = writeWrapperGraph(
                transaction->edit(),
                *transaction,
                session,
                *wrapper.from,
                signature,
                std::format("{}$wrap", wrapper.into->variants.front().name),
                wrapperNameFromSource,
                &types);
            wrapper.graph = made->id();
            wrappedGraphs.insert(made->id());
            familyOfGraph.emplace(made->id(), wrapper.into);
            for (Variant &variant : wrapper.into->variants) {
                if (variant.tag == wrapper.tag && variant.graph == GraphId::Invalid) {
                    variant.graph = made->id();
                }
            }
        }
        // Only the graphs the lowering collected are committed: a derivative rule left outside the
        // set keeps its old function values and signature together, and retyping it without
        // rewriting what its body builds would break that. The wrappers written above are already
        // in the lowered form and are skipped with them.
        for (auto *graph : session.program()->graphs()) {
            if (!loweredIds.contains(graph->id()) || wrappedGraphs.contains(graph->id())) {
                continue;
            }
            auto &transaction = session.edit(graph);
            auto &draft       = transaction.edit();
            options.nodeType  = graph->id() == rootGraphId ? std::function<ty::Type *(
                                                                 const GraphTransaction &,
                                                                 gc_node_ref_t,
                                                                 GCNodeKind,
                                                                 ty::Type *,
                                                                 ty::Type *)>(keepEntryValue)
                                                           : nullptr;
            retypeDraft(transaction, types, options);

            const auto known     = familyOfGraph.find(graph->id());
            const Family *family = known != familyOfGraph.end() ? known->second : nullptr;
            // A function the program takes as a value has its captures as trailing parameters from
            // here on: every call the pass writes passes them.
            const bool captured = family != nullptr && [&] {
                for (const Variant &variant : family->variants) {
                    if (variant.graph == graph->id()) {
                        return !variant.captures.empty();
                    }
                }
                return false;
            }();
            if (captured) {
                // The body's resources read before the rewrite: what the closure reaches through
                // each capture is what it will reach through the parameter that capture becomes,
                // and that is what the clause has to say afterwards (`capturesAsParameters`).
                const camel::runtime::ResourceOwner owner =
                    camel::runtime::frozenResourceOwner(*program);
                parameterizeCaptures(draft, camel::runtime::footprintOf(owner, *graph));
            }

            // The values this graph builds, and the calls through them.
            const auto &values = valueRefs[toValue(graph->id())];
            const auto &fills  = fillRefs[toValue(graph->id())];
            const auto &sites  = callsites[toValue(graph->id())];

            // What each call through a value hands to the function it names: the values a closure
            // captured, in capture order. Read before the values are rewritten -- a closure's
            // payload is gone once it is a tag.
            std::map<gc_node_ref_t, std::vector<gc_node_ref_t>> capturesOfCall;
            for (const CallSite &site : sites) {
                if (!site.known) {
                    continue;
                }
                const gc_node_ref_t id = draftIdOf(draft, site.ref);
                if (!draft.alive(id)) {
                    continue;
                }
                const auto withs = draft.withInputsOf(id);
                if (withs.empty()) {
                    continue;
                }
                if (draft.header(withs.front())->kind != GCNodeKind::Bind) {
                    continue;
                }
                const auto values = draft.withInputsOf(withs.front());
                std::vector<gc_node_ref_t> captures(values.begin(), values.end());
                capturesOfCall.emplace(site.ref, std::move(captures));
            }

            const EnvTable *table = program->enclosingTable(*graph);
            for (gc_node_ref_t ref : values) {
                const gc_node_ref_t id = draftIdOf(draft, ref);
                if (!draft.alive(id)) {
                    continue;
                }
                const bool isClosure = fills.contains(ref);
                GraphId variant      = GraphId::Invalid;
                std::vector<gc_node_ref_t> captures;
                if (isClosure) {
                    const auto *bound = program->calleeOf(table, *graph, ref);
                    if (bound == nullptr) {
                        continue;
                    }
                    variant          = bound->id();
                    const auto withs = draft.withInputsOf(id);
                    captures.assign(withs.begin(), withs.end());
                } else {
                    const GCNode *plain = graph->node(ref);
                    // A function the program names as a value: the node *is* the value, and its
                    // graph is the variant. It has no captures, so nothing is taken from the node.
                    if (plain != nullptr && plain->kind == GCNodeKind::Func) {
                        const auto *named = program->calleeOf(table, *graph, ref);
                        if (named == nullptr) {
                            continue;
                        }
                        variant = named->id();
                    } else {
                        ::Function *function =
                            plain != nullptr ? staticFunctionOf(*graph, *plain) : nullptr;
                        if (function == nullptr) {
                            continue;
                        }
                        variant = function->graph()->id();
                    }
                }
                const DraftNodeHeader *header = draft.header(id);
                const Family *owner           = familyAt(header->dataType);
                if (owner == nullptr) {
                    continue;
                }
                const Variant *target = tagOf(*owner, variant);
                if (target == nullptr) {
                    continue;
                }
                const gc_node_ref_t tag = draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                        static_cast<camel::core::rtdata::Int64>(target->tag)),
                    ty::Type::Int64());
                std::vector<gc_node_ref_t> operands{tag};
                operands.insert(operands.end(), captures.begin(), captures.end());
                const auto enumType = enumOfFamily.find(owner);
                if (enumType == enumOfFamily.end()) {
                    continue;
                }
                GCOperBody body;
                body.op            = nullptr;
                body.oper =
                    camel::core::OperatorTable::instance().intern(camel::core::uri::EnumMake);
                DraftNodeInit init = snapshotOf(draft, id);
                init.kind          = GCNodeKind::Oper;
                // The node's type and the slot's type are one answer, and the value being written
                // is the enum: the node's type says what the value is, the slot's says what the
                // frame holds, and the collector traces the frame by the slot. Leaving either at
                // the function type is what made a traced `Variant` be read as a function (the
                // crash at Variant::updateRefs: a value of one form in a slot that declared
                // another).
                init.dataType   = enumType->second;
                init.dataIndex  = draft.header(id)->dataIndex;
                init.payload    = payloadOf(&body, sizeof(body));
                init.normInputs = operands;
                init.withInputs = std::span<const gc_node_ref_t>{};
                draft.rewriteNode(id, init);
                ++rewroteValues;
                // The static function under a closure is not a value: the closure packed
                // it into a tag. It is dropped rather than left holding a type it no longer has.
                if (isClosure) {
                    const auto norms = graph->normInputsOf(ref);
                    if (!norms.empty()) {
                        const gc_node_ref_t base = draftIdOf(draft, norms.front());
                        if (draft.alive(base) && draft.normUsersOf(base).empty() &&
                            draft.withUsersOf(base).empty() && draft.orderUsersOf(base).empty() &&
                            draft.syncUsersOf(base).empty()) {
                            draft.eraseNode(base);
                        }
                    }
                }
            }

            // A value of another family handed to a parameter of this one: the parameter's family
            // takes it wrapped in the variant that names the wrapper. The edge itself changes -- a
            // node inserted beside it would leave the value in two forms in one graph, which no
            // later pass can type. The value is rewritten by now, so what is wrapped is the enum.
            for (const WrapEdge &edge : wrapEdges[toValue(graph->id())]) {
                const auto intoFound = familyOfType.find(edge.into->typeId());
                const auto fromFound = familyOfType.find(edge.from->typeId());
                if (intoFound == familyOfType.end() || fromFound == familyOfType.end()) {
                    continue;
                }
                const Family *into = intoFound->second;
                const Family *from = fromFound->second;
                // A family may have several parameters with different declared effects and so
                // several wrappers into it: the one this edge is for is the one whose type is the
                // parameter's type as written here.
                const auto wrapped =
                    std::find_if(wrappers.begin(), wrappers.end(), [&](const Wrapper &one) {
                        return one.into == into && one.from == from && one.type != nullptr &&
                               one.type->equals(edge.into);
                    });
                const auto intoEnum = enumOfFamily.find(into);
                if (wrapped == wrappers.end() || wrapped->graph == GraphId::Invalid ||
                    intoEnum == enumOfFamily.end()) {
                    continue;
                }
                const gc_node_ref_t node  = draftIdOf(draft, edge.node);
                const gc_node_ref_t value = draftIdOf(draft, edge.value);
                if (!draft.alive(node) || !draft.alive(value)) {
                    continue;
                }
                const gc_node_ref_t tagNode = draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                        static_cast<camel::core::rtdata::Int64>(wrapped->tag)),
                    ty::Type::Int64());
                const uint32_t region   = draft.nodeRegion(node);
                const uint32_t insertAt = draft.insertRegion();
                if (region != insertAt) {
                    draft.setInsertRegion(region);
                }
                const gc_node_ref_t made =
                    draft.addOperNode(intoEnum->second, nullptr, camel::core::uri::EnumMake);
                const std::vector<gc_node_ref_t> operands{tagNode, value};
                draft.setNormInputs(made, operands);
                if (region != insertAt) {
                    draft.setInsertRegion(insertAt);
                }
                std::vector<gc_node_ref_t> norms(
                    draft.normInputsOf(node).begin(),
                    draft.normInputsOf(node).end());
                const auto inNorms = std::find(norms.begin(), norms.end(), value);
                if (inNorms != norms.end()) {
                    *inNorms = made;
                    draft.setNormInputs(node, norms);
                    continue;
                }
                std::vector<gc_node_ref_t> withs(
                    draft.withInputsOf(node).begin(),
                    draft.withInputsOf(node).end());
                const auto inWiths = std::find(withs.begin(), withs.end(), value);
                if (inWiths != withs.end()) {
                    *inWiths = made;
                    draft.setWithInputs(node, withs);
                }
            }

            for (const CallSite &site : sites) {
                const gc_node_ref_t id = draftIdOf(draft, site.ref);
                if (!draft.alive(id)) {
                    continue;
                }
                const DraftNodeHeader *header = draft.header(id);
                if (header == nullptr || header->dataType == nullptr) {
                    continue;
                }
                const auto withs = draft.withInputsOf(id);
                if (withs.empty()) {
                    continue;
                }
                // The family is the type of the value the call dispatches on, not the type of what
                // the call returns.
                const DraftNodeHeader *calleeHeader = draft.header(withs.front());
                const Family *owner =
                    calleeHeader != nullptr ? familyAt(calleeHeader->dataType) : nullptr;
                if (owner == nullptr) {
                    continue;
                }
                const std::vector<gc_node_ref_t> arguments(
                    draft.normInputsOf(id).begin(),
                    draft.normInputsOf(id).end());
                const std::vector<gc_node_ref_t> withArguments(withs.begin() + 1, withs.end());

                if (site.known) {
                    const Variant *target = tagOf(*owner, site.variant);
                    if (target == nullptr) {
                        continue;
                    }
                    std::vector<gc_node_ref_t> norm = arguments;
                    if (!target->captures.empty()) {
                        const auto found = capturesOfCall.find(site.ref);
                        if (found == capturesOfCall.end()) {
                            continue;
                        }
                        norm.insert(norm.end(), found->second.begin(), found->second.end());
                    }
                    GCFuncRef callee{.ref = draft.payloadGraphIndexOf(target->graph)};
                    DraftNodeInit init = snapshotOf(draft, id);
                    init.kind          = GCNodeKind::Func;
                    init.payload       = payloadOf(&callee, sizeof(callee));
                    init.normInputs    = norm;
                    init.withInputs    = withArguments;
                    draft.rewriteNode(id, init);
                    ++rewroteCalls;
                    continue;
                }

                // The variants this call can reach: the ones the effect its callee's type declares
                // allows (design principles 7.2). A variant whose effect the position does not
                // cover is not a value that can flow here, and an arm for it would make the graph
                // reach past its own type.
                std::vector<const Variant *> arms;
                for (const Variant &variant : owner->variants) {
                    if (fitsEffect(site.calleeClause, variant.effect)) {
                        arms.push_back(&variant);
                    }
                }
                // The dispatch the pass is about to lower, member by member and variant by
                // variant: asked for by the parameter `debug`, so a run that does not ask writes
                // nothing here.
                if (debug_) {
                    std::fprintf(
                        stderr,
                        "[defun] dispatch members=%zu variants=%zu args=%zu result=%s\n",
                        owner->members.size(),
                        arms.size(),
                        arguments.size(),
                        header->dataType != nullptr ? header->dataType->toString().c_str()
                                                    : "<null>");
                    for (const Variant *v : arms) {
                        std::string caps;
                        for (ty::Type *c : v->captures) {
                            caps += (caps.empty() ? "" : ",") +
                                    (c ? c->toString() : std::string("<null>"));
                        }
                        std::fprintf(
                            stderr,
                            "[defun]   variant tag=%zu name=%s graph=%llu captures=[%s]\n",
                            v->tag,
                            v->name.c_str(),
                            static_cast<unsigned long long>(camel::runtime::toValue(v->graph)),
                            caps.c_str());
                    }
                }
                // Only the run time knows the tag: `:enum/tag`, one arm per variant it may reach,
                // `merge`.
                emitCallThroughValue(
                    draft,
                    transaction,
                    *owner,
                    arms,
                    arguments,
                    withArguments,
                    withs.front(),
                    header->dataType,
                    draft.nodeRegion(id),
                    id,
                    &types);
                ++rewroteCalls;
            }
        }
        const Program *done = session.commit();
        if (done == nullptr) {
            // The session refuses to commit the rewrite. That is the pass's own work failing, not a
            // shape of the program: it is raised so the pipeline reports it as `PassInternalError`
            // and names the program, instead of running the program as written and leaving the
            // defect for the next reader of a warning to find.
            throw std::runtime_error(
                "the rewritten program does not commit (a defect of the pass, not of the program)");
        }
        if (!report_) {
            return passResultFunction(done);
        }
        os << "DEFUNCTIONALIZE types=" << accepted.size() << " values=" << rewroteValues
           << " calls=" << rewroteCalls << " refused=" << (families.size() - accepted.size())
           << "\n";
        reportRefused();
        for (Family *family : accepted) {
            const ty::Type *shown = shownFamilyType(*family);
            os << "DEFUNCTIONALIZE type='" << shown->toString() << "' ";
            if (family->variants.size() == 1) {
                os << "variant='" << family->variants.front().name << "'";
            } else {
                std::string names;
                for (const Variant &variant : family->variants) {
                    names += names.empty() ? variant.name : "," + variant.name;
                }
                os << "variants='" << names << "'";
            }
            os << " values=" << family->values << " calls=" << family->calls << "\n";
        }
        return passResultFunction(done);
    }
}

/// The lowering step itself. `report` is declared in stdlib/std.cml with a default of true: a
/// program that names the pass is asking what it did, and `std::opt` -- which runs this step first,
/// as part of its own definition -- runs it with the parameter off, so the optimizer's own run
/// writes nothing on the program's own output.
CAMEL_PASS_KERNEL(
    defunctionalizeKernel, "std:defunctionalize",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<DefunctionalizeRewritePass>(
            ctx,
            args.getBool("report"),
            args.getBool("debug"));
    });
