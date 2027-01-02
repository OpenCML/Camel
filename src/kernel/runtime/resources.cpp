// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources of the nodes of a frozen graph (see resources.h).
 *
 * Footprints. The footprint of a graph is collected from its nodes, and a FUNC, LOOP or CALL
 * node's resources come from the footprints of the graphs it runs, so footprints of mutually
 * recursive graphs depend on each other. They are computed as a least fixpoint: a graph met
 * again while its own footprint is being collected contributes what is known of it so far,
 * and the walk is repeated until no footprint grows (each one is a set over a finite domain,
 * so it ends). A footprint that came out of a finished walk may be kept by the caller through the
 * owner's `cachedFootprint`/`cacheFootprint` callbacks (resources.h); the walk itself keeps no
 * result between calls, and in a run the facts store (`core.resources`) is the one that keeps them.
 */

#include "camel/runtime/resources.h"
#include "camel/core/resource_semantics.h"

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/loop_kind.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/members.h"
#include "camel/facts/chain_place.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/reachable.h"
#include "graph/node_kind_table.h"
#include "resource_resolution.h"

#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

namespace core = camel::core;
using resource_detail::staticFunctionOf;
using resource_detail::valueBehindGatesOfView;
using sem::AccessMode;
using sem::ResourceClass;
using sem::ResultAlias;

// ---- Which port of a graph an access came through
// -------------------------------------------------

size_t declaredWithPorts(const camel::graph::Graph &graph) {
    // A graph's context ports are its declared `with` ports; the captures are its capture ports.
    return graph.view().ports(camel::graph::PortGroup::Context).size();
}

std::optional<PortPlacement> portPlacement(const camel::graph::Graph &graph, gc_node_ref_t ref) {
    const camel::graph::GraphView &view = graph.view();
    const auto closure                  = view.ports(camel::graph::PortGroup::Capture);
    for (size_t i = 0; i < closure.size(); ++i) {
        if (closure[i] == ref) {
            return PortPlacement{camel::graph::PortGroup::Capture, i};
        }
    }
    const auto with = view.ports(camel::graph::PortGroup::Context);
    for (size_t i = 0; i < with.size(); ++i) {
        if (with[i] == ref) {
            return PortPlacement{camel::graph::PortGroup::Context, i};
        }
    }
    const auto norm = view.ports(camel::graph::PortGroup::Normal);
    for (size_t i = 0; i < norm.size(); ++i) {
        if (norm[i] == ref) {
            return PortPlacement{camel::graph::PortGroup::Normal, i};
        }
    }
    return std::nullopt;
}

/// One implementation for both entries below: `calleeOf` answers the graph a FUNC node calls, so a
/// caller that holds a program and one that has only the graphs' owner answer the same question.
template <typename CalleeOf>
std::optional<gc_node_ref_t>
handedBackPlaceIn(const camel::graph::Graph &graph, gc_node_ref_t value, const CalleeOf &calleeOf) {
    // A member read of a packed call's value is one part of that pack (node_operator.h,
    // `memberReadOf`). Which part is the `var` argument's place, and which is the result, is the
    // pack's own order: the result first, then the `var` arguments as the declaration writes them,
    // `with` parameters before ordinary ones (`FunctionType::loweredExitType`).
    const camel::graph::GraphView &view = graph.view();
    const auto read                     = camel::runtime::memberReadOf(view, value);
    if (!read.has_value() || read->kind != MemberKind::TupleIndex) {
        return std::nullopt;
    }
    if (view.kindOf(read->value) != camel::graph::NodeKind::Func) {
        // A call through a value is not read here: its place comes out of a closure's type, which
        // says which arguments are `var` only for the `with` ones, and a wrong place would be
        // worse than the conservative reading this leaves in place.
        return std::nullopt;
    }
    const camel::graph::Graph *const callee = calleeOf(graph, read->value);
    const core::type::FunctionType *const type =
        callee != nullptr ? callee->view().funcType() : nullptr;
    if (type == nullptr || type->varParamCount() == 0) {
        return std::nullopt;
    }
    size_t part = read->place;
    if (type->hasExitType() && type->exitType() != nullptr &&
        type->exitType()->code() != core::type::TypeCode::Void) {
        if (part == 0) {
            return std::nullopt; // the result itself, which the callee made
        }
        --part;
    }
    const auto with = view.inputs(read->value, camel::graph::PortGroup::Context);
    const auto norm = view.inputs(read->value, camel::graph::PortGroup::Normal);
    // The argument's position among the ports: `constas` parameters are not runtime values and have
    // no port, so they are counted past here as `Builder::numberBodyPorts` counts them past.
    size_t withAt = 0, normAt = 0;
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        if (type->withIsConstasAt(i)) {
            continue;
        }
        if (type->withIsVarAt(i)) {
            if (part == 0) {
                return withAt < with.size() ? std::optional<gc_node_ref_t>(with[withAt])
                                            : std::nullopt;
            }
            --part;
        }
        ++withAt;
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        if (type->normIsConstasAt(i)) {
            continue;
        }
        if (type->normIsVarAt(i)) {
            if (part == 0) {
                return normAt < norm.size() ? std::optional<gc_node_ref_t>(norm[normAt])
                                            : std::nullopt;
            }
            --part;
        }
        ++normAt;
    }
    return std::nullopt;
}

std::optional<gc_node_ref_t> handedBackPlaceOf(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t value) {
    return handedBackPlaceIn(
        graph,
        value,
        [&owner](const camel::graph::Graph &from, gc_node_ref_t call) {
            return owner.callee ? owner.callee(from, call) : nullptr;
        });
}

std::optional<gc_node_ref_t>
handedBackPlaceOf(const GCGraph &graph, gc_node_ref_t value, const CalleeGraphOf &calleeOf) {
    if (!calleeOf) {
        return std::nullopt;
    }
    return handedBackPlaceIn(
        graph,
        value,
        [&calleeOf](const camel::graph::Graph &from, gc_node_ref_t call) {
            const GCGraph *frozen = dynamic_cast<const GCGraph *>(&from);
            return frozen != nullptr ? calleeOf(*frozen, call) : nullptr;
        });
}

/// The one traversal of a function value's resources; each side's sink writes the reading its
/// representation keeps. The compiler's effect analysis and the runtime's footprint both come
/// through here, so what a value brings when handed to a call is decided once.
void readFunctionArgument(
    const camel::graph::GraphView &graph, gc_node_ref_t operand, FunctionArgumentSink &sink) {
    const auto *function = core::type::asFunctionType(graph.typeOf(operand));
    if (function == nullptr) {
        return;
    }
    const sem::ResourceSignature &signature = function->resources();
    if (signature.mode != sem::ResourceSignature::Mode::Concrete || !signature.captures.empty()) {
        sink.openArgument();
        return;
    }
    for (const auto &use : signature.ambient) {
        if (use.modifiers.observed && sem::writes(use.mode)) {
            continue;
        }
        sink.ambientUse(use);
    }
    for (const auto &use : signature.params) {
        // A function slot belongs to the argument value, which its own call adds; an ambient use
        // was added precisely above. What remains is the callback's use of its own parameter: the
        // class is known, the resource is not.
        if (use.kind != sem::ResourceSignature::ParamKind::Value ||
            use.cls == ResourceClass::Ambient || use.cls == ResourceClass::Unknown) {
            continue;
        }
        sink.parameterUse(use);
    }
    for (const sem::AnyUse &use : signature.anyOf) {
        sink.anyOf(use);
    }
    if (signature.anyResource.has_value()) {
        sink.anyResource(*signature.anyResource);
    }
    sink.external(signature.external);
    sink.spelling(signature.spelling);
}

/// Whether the call hands over a function-typed operand whose clause is still open. This is a
/// question about the operands this function can read, not about where a type leaves a resource
/// open: a callback inside a struct, a tuple, an array or a stream value is carried by that
/// value, and the instance's own type and body name its access. Opening the callback here for a
/// value that is not a direct operand would drop the callee's unknown classes and add nothing in
/// their place, so only a direct function parameter of this call counts.
static bool hasOpenFunctionOperand(const core::type::FunctionType *calleeType) {
    for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
        const auto *function = core::type::asFunctionType(calleeType->withTypeAt(i));
        if (function != nullptr &&
            function->resources().mode == sem::ResourceSignature::Mode::Generic) {
            return true;
        }
    }
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        const auto *function = core::type::asFunctionType(calleeType->normTypeAt(i));
        if (function != nullptr &&
            function->resources().mode == sem::ResourceSignature::Mode::Generic) {
            return true;
        }
    }
    return false;
}

/// The one enumeration of the function-typed operands a call hands its callee. The caller's side
/// writes the operands it receives; the compiler takes them on every call, the runtime only after
/// its sink saw `openCallback`.
void addFunctionCallArguments(
    const camel::graph::GraphView &graph, gc_node_ref_t call,
    const core::type::FunctionType *calleeType, size_t withArgBase,
    FunctionCallArgumentSink &sink) {
    if (calleeType == nullptr) {
        return;
    }
    if (hasOpenFunctionOperand(calleeType)) {
        sink.openCallback();
    }
    const auto with = graph.inputs(call, camel::graph::PortGroup::Context);
    const auto norm = graph.inputs(call, camel::graph::PortGroup::Normal);
    for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
        if (core::type::asFunctionType(calleeType->withTypeAt(i)) == nullptr) {
            continue;
        }
        const size_t at = i + withArgBase;
        sink.argument(at < with.size() ? with[at] : kInvalidNodeRef);
    }
    for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
        if (core::type::asFunctionType(calleeType->normTypeAt(i)) == nullptr) {
            continue;
        }
        sink.argument(i < norm.size() ? norm[i] : kInvalidNodeRef);
    }
}

namespace {

// ---- Small helpers ----------------------------------------------------------------------------

/// The value a GATE forwards is camel::runtime::valueBehindGates: its first normal input, then its
/// first context input, then nothing (design principles 3.1; camel/runtime/graph.h). The
/// statements it waits on are its sync predecessors, which gateWaitsOf answers.
using camel::runtime::valueBehindGates;

/// The union of two modes of access to one resource.
AccessMode unite(AccessMode a, AccessMode b) { return a == b ? a : AccessMode::ReadModifyWrite; }

/// Two declared resources may be the same thing: a class matches itself or Unknown, and a
/// Foreign or Ambient resource only one of the same name.
bool compatible(const sem::Resource &a, const sem::Resource &b) {
    if (a.cls == ResourceClass::Unknown || b.cls == ResourceClass::Unknown) {
        return true;
    }
    return a.cls == b.cls && a.name == b.name;
}

/// The function type of a value, or nullptr when the value has no type or is no function. A call
/// through a function value is read from the type of the value it calls (`declaredClauseAt`,
/// `Resolver::call`): the type is where a function value's effect clause is written, and it is the
/// one thing a call site can read when the callee's body is not statically known.
const core::type::FunctionType *
functionTypeOfValue(const camel::graph::Graph &graph, gc_node_ref_t value) {
    const auto *type = graph.view().typeOf(value);
    if (type == nullptr || type->code() != core::type::TypeCode::Function) {
        return nullptr;
    }
    return static_cast<const core::type::FunctionType *>(type);
}

void addConservativeFunctionArgument(NodeResources &r, bool open = false) {
    for (const ResourceClass cls :
         {ResourceClass::Object,
          ResourceClass::Foreign,
          ResourceClass::Ambient,
          ResourceClass::Handle}) {
        r.accesses.push_back(NodeAccess{.resource = {.cls = cls}, .anyValue = true, .open = open});
    }
    r.external    = true;
    r.declared    = false;
    r.unknownAll  = true;
    r.unknownOpen = r.unknownOpen || open;
}

/// Whether `value` is the caller's: a port of `graph` -- one of its declared `with` parameters, an
/// ordinary parameter, or a capture -- with the gates that only forward it stripped. A function
/// value the graph receives carries the clause the caller's own value states, so a spelling that
/// clause promises is the caller's reach and not this body's; a value the graph writes where it
/// stands (a closure, a call's result) is the body's own.
bool callerSuppliedValue(const camel::graph::Graph &graph, gc_node_ref_t value) {
    if (value == kInvalidNodeRef || !graph.view().contains(value)) {
        return false;
    }
    return portPlacement(graph, valueBehindGatesOfView(graph.view(), value)).has_value();
}

/// The resources a function value brings when it is handed to a call. Its ambient accesses and
/// unknown classes are the caller's count even when the callee never calls it. A use of its own
/// parameter is supplied by the callee at a call this site cannot see: the actual resource is not
/// named here, so the class the signature wrote is left unknown with the mode the signature wrote.
/// A read stays a read. `readFunctionArgument` is the reading shared with the compiler's effect
/// analysis, so a published signature and a footprint measured after a pass agree.
void addFunctionArgumentAccesses(
    NodeResources &r, const camel::graph::Graph &graph, gc_node_ref_t operand) {
    if (operand == kInvalidNodeRef) {
        // A function-typed parameter with no operand names a function value being read, not a call
        // handing it an argument: there is no value here to count, and the open callback's
        // placeholder classes were dropped by `addFunctionCallArguments`.
        return;
    }
    struct Sink final : FunctionArgumentSink {
        Sink(NodeResources &read, bool brought) : r(read), callerValue(brought) {}
        NodeResources &r;
        /// The value handed over is the caller's: the spelling its type states is the caller's
        /// reach, not the reading body's.
        const bool callerValue;
        void openArgument() override {
            addConservativeFunctionArgument(r, /*open=*/true);
            r.unknown.push_back("a function value argument whose resources are open");
        }
        void ambientUse(const sem::ResourceSignature::AmbientUse &use) override {
            r.accesses.push_back(
                NodeAccess{
                    .resource  = {.cls = ResourceClass::Ambient, .name = use.name},
                    .mode      = use.mode,
                    .modifiers = use.modifiers,
                });
        }
        void parameterUse(const sem::ResourceSignature::ParamUse &use) override {
            r.accesses.push_back(
                NodeAccess{.resource = {.cls = use.cls}, .mode = use.mode, .anyValue = true});
        }
        void anyOf(const sem::AnyUse &use) override {
            r.accesses.push_back(
                NodeAccess{.resource = {.cls = use.cls}, .mode = use.mode, .anyValue = true});
        }
        void anyResource(sem::AccessMode mode) override {
            r.accesses.push_back(
                NodeAccess{
                    .resource = {},
                    .mode     = mode,
                    .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                    .anyValue = true,
                    .global   = true,
                });
        }
        void external(bool value) override { r.external = r.external || value; }
        void spelling(bool value) override {
            r.spelling = r.spelling || value;
            if (!callerValue) {
                r.ownSpelling = r.ownSpelling || value;
            }
        }
    };
    Sink sink{r, callerSuppliedValue(graph, operand)};
    readFunctionArgument(graph.view(), operand, sink);
}

/// A call whose callee has an open callback parameter: the callee's unknown classes are what its
/// declaration cannot know about that callback, so they are replaced by the actual argument's
/// resources (the reading the compiler's effect analysis makes), including the classes of the
/// argument's own parameter uses, which `addFunctionArgumentAccesses` leaves unknown in turn. The
/// callee's own named accesses stay; the unknown an open callback contributes is dropped, not left
/// beside the argument's own.
void addFunctionArgumentAccessesForCall(
    NodeResources &r, const camel::graph::Graph &graph, gc_node_ref_t ref,
    const core::type::FunctionType *calleeType, size_t withArgBase) {
    struct Sink final : FunctionCallArgumentSink {
        Sink(NodeResources &read, const camel::graph::Graph &source) : r(read), graph(source) {}
        NodeResources &r;
        const camel::graph::Graph &graph;
        bool open = false;
        void openCallback() override {
            std::erase_if(r.accesses, [](const NodeAccess &access) {
                return access.anyValue && access.resource.name.empty();
            });
            r.external     = false;
            r.openExternal = false;
            r.unknownAll   = false;
            r.unknownOpen  = false;
            r.unknown.clear();
            r.usedOpenCallback = true;
            open               = true;
        }
        void argument(gc_node_ref_t operand) override {
            // A callee with an open slot replaces its unknown classes with the argument's whole
            // reading; a call through a closed slot already carries the argument's resources in
            // its clause, so adding them here would count them twice.
            if (open) {
                addFunctionArgumentAccesses(r, graph, operand);
            }
        }
    };
    Sink sink{r, graph};
    addFunctionCallArguments(graph.view(), ref, calleeType, withArgBase, sink);
}

// ---- Footprints --------------------------------------------------------------------------------

void addAccess(GraphFootprint &fp, sem::ResourceAccess access) {
    access.region = sem::ResourceRegion{};
    for (sem::ResourceAccess &known : fp.accesses) {
        if (known.resource == access.resource && known.binding == access.binding) {
            known.mode = unite(known.mode, access.mode);
            // The words a resource's declaration writes (design principles 3.3): a use united
            // with another use of the same resource cannot lose what one of them promised
            // (`sem::uniteModifiers`), and a changed record is a changed footprint the walk's
            // fixpoint has to see (`merge` compares before and after by equality).
            known.modifiers = sem::uniteModifiers(known.modifiers, access.modifiers);
            return;
        }
    }
    fp.accesses.push_back(std::move(access));
}

void addAnyTo(std::vector<sem::AnyUse> &uses, const sem::AnyUse &use) {
    auto found = std::find_if(uses.begin(), uses.end(), [&](const sem::AnyUse &own) {
        return own.cls == use.cls;
    });
    if (found == uses.end()) {
        uses.push_back(use);
    } else {
        found->mode = sem::uniteAccess(found->mode, use.mode);
    }
}

void addAny(GraphFootprint &fp, const sem::AnyUse &use) { addAnyTo(fp.anyOf, use); }

void addOwnAny(GraphFootprint &fp, const sem::AnyUse &use) {
    addAny(fp, use);
    addAnyTo(fp.ownAnyOf, use);
}

void addOpenAny(GraphFootprint &fp, const sem::AnyUse &use) {
    addAny(fp, use);
    addAnyTo(fp.openAnyOf, use);
}

/// Everything in `from` added to `into`; true when `into` grew.
bool merge(GraphFootprint &into, const GraphFootprint &from) {
    const GraphFootprint before = into;
    for (const sem::ResourceAccess &access : from.accesses) {
        addAccess(into, access);
    }
    for (const sem::AnyUse &use : from.anyOf) {
        const bool open =
            std::any_of(from.openAnyOf.begin(), from.openAnyOf.end(), [&](const sem::AnyUse &own) {
                return own.cls == use.cls;
            });
        if (open) {
            addOpenAny(into, use);
        } else {
            addAny(into, use);
        }
    }
    for (const sem::AnyUse &use : from.ownAnyOf) {
        addOwnAny(into, use);
    }
    if (from.anyResource.has_value()) {
        into.anyResource = into.anyResource.has_value()
                               ? sem::uniteAccess(*into.anyResource, *from.anyResource)
                               : from.anyResource;
    }
    into.external |= from.external;
    into.spelling |= from.spelling;
    into.ownSpelling |= from.ownSpelling;
    into.usedOpenCallback |= from.usedOpenCallback;
    into.unknownAll |= from.unknownAll;
    into.unknownOpen |= from.unknownOpen;
    into.openExternal |= from.openExternal;
    into.ownExternal |= from.ownExternal;
    into.result = from.result;
    if (!into.allocates && from.allocates) {
        into.allocates = from.allocates;
    }
    into.declared &= from.declared;
    return !(into == before);
}

/// The walk that collects footprints (see the file comment).
class FootprintWalk {
  public:
    explicit FootprintWalk(const ResourceOwner &owner) : owner_(owner) {}

    /// The footprint of `graph`, as far as the walk knows it.
    GraphFootprint of(const camel::graph::Graph *graph);

    /// The fixpoint for `graph`, kept by the owner when it has a cache.
    GraphFootprint run(const camel::graph::Graph *graph) {
        if (graph == nullptr) {
            return {};
        }
        const bool open = owner_.bodyOpen && owner_.bodyOpen(*graph);
        if (!open && owner_.cachedFootprint) {
            if (auto cached = owner_.cachedFootprint(*graph)) {
                return *cached;
            }
        }
        for (;;) {
            done_.clear();
            grew_     = false;
            recursed_ = false;
            of(graph);
            if (!recursed_ || !grew_) {
                break;
            }
        }
        if (owner_.cacheFootprint) {
            for (const auto &[g, fp] : memo_) {
                if (owner_.bodyOpen && owner_.bodyOpen(*g)) {
                    continue;
                }
                owner_.cacheFootprint(*g, fp);
            }
        }
        return memo_[graph];
    }

  private:
    ResourceOwner owner_;
    std::unordered_map<const camel::graph::Graph *, GraphFootprint> memo_;
    std::unordered_set<const camel::graph::Graph *> done_;
    std::unordered_set<const camel::graph::Graph *> active_;
    bool grew_     = false;
    bool recursed_ = false;
};

/// The streams among the components of an iteration space: a stream, or the stream members of a
/// tuple the space is made of. An array, a range or a scalar carries no stream.
template <typename F> void forEachStreamInSpace(core::type::Type *type, F &&f) {
    if (type == nullptr) {
        return;
    }
    if (type->code() == core::type::TypeCode::Stream) {
        f(static_cast<core::type::StreamType *>(type));
        return;
    }
    if (type->code() == core::type::TypeCode::Tuple) {
        auto *tuple = static_cast<core::type::TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            forEachStreamInSpace(tuple->typeAt(i), f);
        }
    }
}

/// Resolves the resources of nodes. The footprints of the graphs a node runs come from
/// `footprint`: the walk under way while a footprint is being collected, the cached fixpoint
/// otherwise. Everything it reads of a graph is its view; what only the owner resolves arrives
/// through `owner`.
class Resolver {
  public:
    using FootprintFn = std::function<GraphFootprint(const camel::graph::Graph *)>;
    Resolver(const ResourceOwner &owner, FootprintFn footprint)
        : owner_(owner), footprint_(std::move(footprint)) {}

    NodeResources node(const camel::graph::Graph &graph, gc_node_ref_t ref) const;

    /// The origin of the value of `ref`, through GATEs and through Same/View results (a call's
    /// result, an in-place operator's result, an assignment's result -- the cell that write
    /// wrote into) to the port or allocation it comes from.
    ValueOrigin originOf(const camel::graph::Graph &graph, gc_node_ref_t ref) const;
    bool mayAlias(const camel::graph::Graph &graph, gc_node_ref_t a, gc_node_ref_t b) const;

    /// Where the graph's return value comes from, as a `ResultAlias` whose operand is a norm
    /// port (docs/design/evaluation/resources.cn.md 6). Fresh when it makes a new resource, Same
    /// when it returns one of its norm ports. A view of a port is Same at the footprint: the whole
    /// port.
    sem::ResultAlias resultOf(const camel::graph::Graph &graph, gc_node_ref_t returnValue) const;

    /// Where a call of `callee`'s result comes from and what it allocates, for a callee whose
    /// declaration publishes a Concrete signature: the owner's record of a body it does not hold
    /// when it keeps one, the body's footprint otherwise, and the declaration's unknown when the
    /// body-less graph is a native function. Unknown, and never fresh: a write through a result
    /// read as fresh is the callee's own and drops out of its caller's reach.
    GraphBodyFacts callBodyFacts(const camel::graph::Graph &callee) const;

  private:
    /// The accesses of the node, as the graph and the declarations give them: an external effect
    /// that names no resource is added by `node` itself.
    NodeResources accessesOf(const camel::graph::Graph &graph, gc_node_ref_t ref) const;
    NodeResources oper(const camel::graph::Graph &graph, gc_node_ref_t ref) const;
    NodeResources call(const camel::graph::Graph &graph, gc_node_ref_t ref) const;
    NodeResources loop(const camel::graph::Graph &graph, gc_node_ref_t ref) const;
    /// A consumer of a stream (a LOOP with an iterable form, an EACH, a pull): the stream's
    /// resources are what the pull reaches, added to the node's own accesses.
    NodeResources streamConsumer(const camel::graph::Graph &graph, gc_node_ref_t ref) const;

    /// The resources of an operator that runs a function the program hands it
    /// (`sem::ResourceSpec::functionSlots`): the clause of the function value that arrives in the
    /// operand the declaration names. Never "touches nothing" -- an unreadable value keeps the
    /// conservative answer, because the operator runs code this graph does not hold.
    NodeResources fromFunctionSlots(
        const camel::graph::Graph &graph, gc_node_ref_t ref, const sem::ResourceSpec &spec,
        const sem::ResourceBinding &where, const sem::OperatorSemantics *facts) const;

    /// The footprint `fp` of a graph run by node `ref`, with each binding resolved to an input
    /// of the node by `bind` (kInvalidNodeRef: the resource cannot be told).
    template <typename Bind>
    NodeResources fromFootprint(const GraphFootprint &fp, size_t normCount, Bind &&bind) const;

    /// The resources of a call whose callee's type publishes a Concrete signature (design
    /// effects plan 2.3): each use binds to the call's argument by the callee's numbering.
    /// `withArgBase` is where that numbering's `with` parameters start among this node's `with`
    /// inputs: after the callee for a call through a value, after the function operand for an
    /// operator that runs one, and at 0 for an operator's own `with` arguments as written.
    NodeResources fromSignature(
        const sem::ResourceSignature &signature, size_t withCount, const camel::graph::Graph &graph,
        gc_node_ref_t ref, size_t withArgBase) const;

    ResourceOwner owner_;
    FootprintFn footprint_;
};

GraphFootprint FootprintWalk::of(const camel::graph::Graph *graph) {
    if (graph == nullptr) {
        return {};
    }
    if (done_.contains(graph)) {
        return memo_[graph];
    }
    if (active_.contains(graph)) {
        // A recursion: what is known of it so far; the walk is repeated until nothing grows.
        recursed_ = true;
        return memo_[graph];
    }
    const bool open = owner_.bodyOpen && owner_.bodyOpen(*graph);
    if (!open && owner_.cachedFootprint) {
        if (auto cached = owner_.cachedFootprint(*graph)) {
            memo_[graph] = *cached;
            done_.insert(graph);
            return *cached;
        }
    }
    active_.insert(graph);
    Resolver resolver(owner_, [this](const camel::graph::Graph *callee) { return of(callee); });
    GraphFootprint fp;
    for (const camel::graph::NodeRef ref : graph->view().nodes()) {
        const NodeResources r = resolver.node(*graph, ref);
        fp.external |= r.external;
        fp.spelling |= r.spelling;
        fp.ownSpelling |= r.ownSpelling;
        fp.usedOpenCallback |= r.usedOpenCallback;
        fp.unknownAll |= r.unknownAll;
        fp.unknownOpen |= r.unknownOpen;
        fp.openExternal |= r.openExternal || (r.external && r.unknownOpen);
        fp.ownExternal |= r.external && !r.openExternal && !r.unknownOpen;
        fp.declared &= r.declared;
        if (!fp.allocates && r.allocates) {
            fp.allocates = r.allocates;
        }
        for (const NodeAccess &access : r.accesses) {
            if (access.global) {
                // `*`: every resource, with the access the reading gave it. It is the signature's
                // `anyResource` and not an unnamed class: the mode is part of what the call
                // promises, and a write of every resource is not a read of every one.
                fp.anyResource = fp.anyResource.has_value()
                                     ? sem::uniteAccess(*fp.anyResource, access.mode)
                                     : std::optional<sem::AccessMode>(access.mode);
                continue;
            }
            if (access.anyValue) {
                if (access.open || (r.unknownAll && r.unknownOpen)) {
                    addOpenAny(fp, {access.resource.cls, access.mode});
                } else {
                    addOwnAny(fp, {access.resource.cls, access.mode});
                }
                continue;
            }
            if (access.resource.cls == ResourceClass::Ambient) {
                // The resource's declaration words travel with the access: an inferred clause
                // keeps them, and a caller's order reading asks them of the clause it reads.
                addAccess(
                    fp,
                    sem::ambientAccess(access.resource.name, access.mode, access.modifiers));
                continue;
            }
            const ValueOrigin origin = resolver.originOf(*graph, access.value);
            if (origin.kind == ValueOrigin::Kind::Fresh) {
                continue; // made by this activation: invisible to its caller
            }
            if (origin.kind == ValueOrigin::Kind::Unknown) {
                // A variable is a name for values: an access on one the graph computed itself (a
                // literal, a result) is the graph's own, and only a `var` parameter is the
                // caller's.
                if (access.resource.cls != ResourceClass::Variable) {
                    addOwnAny(fp, {access.resource.cls, access.mode});
                }
                continue;
            }
            // A port: which one, and how the graph's own numbering names it. `portPlacement` is the
            // one reading of that question: a `with` port past the declared ones is a capture, and
            // its number is the capture's position -- not the port's index among the `with` ports,
            // which is what a declared clause never says (`Builder::numberBodyPorts`).
            const std::optional<camel::runtime::PortPlacement> placement =
                camel::runtime::portPlacement(*graph, origin.node);
            if (!placement) {
                // A port of no group: the graph does not number it, so no clause can name it. That
                // is an access of no nameable resource, not a capture whose number might match one
                // a clause wrote, so it is read as unknown of its class -- the reading a declared
                // clause can only cover through `any`.
                addOwnAny(fp, {access.resource.cls, access.mode});
                continue;
            }
            sem::ResourceBinding binding;
            switch (placement->group) {
            case camel::graph::PortGroup::Normal:
                binding = {
                    sem::ResourceBinding::Kind::Norm,
                    static_cast<uint8_t>(placement->index)};
                break;
            case camel::graph::PortGroup::Context:
                binding = {
                    sem::ResourceBinding::Kind::With,
                    static_cast<uint8_t>(placement->index)};
                break;
            case camel::graph::PortGroup::Capture:
                binding = {
                    sem::ResourceBinding::Kind::Capture,
                    static_cast<uint8_t>(placement->index)};
                break;
            }
            addAccess(
                fp,
                sem::ResourceAccess{
                    .resource  = access.resource,
                    .binding   = binding,
                    .region    = sem::ResourceRegion{},
                    .mode      = access.mode,
                    .modifiers = access.modifiers,
                });
        }
    }
    // What the graph hands back (docs/design/evaluation/resources.cn.md 6). No return value, or no
    // return: nothing of the caller's escapes, which is fresh. A return type that carries no
    // identity -- a scalar, a bool, a string, or a tuple/struct of them alone -- answers fresh
    // wherever the body read the value from (`sem::resultAliasOfBody`); the alias is settled here,
    // where a body's facts are produced, so a body walked from source and a record read back
    // (written from these facts) answer the same.
    const camel::graph::NodeRef returned = graph->view().returnValue();
    if (returned != camel::graph::kNoNode && graph->view().contains(returned)) {
        fp.result = resolver.resultOf(*graph, returned);
    } else {
        fp.result = sem::ResultAlias{.kind = sem::ResultAlias::Kind::Fresh};
    }
    if (const camel::graph::GraphView &view = graph->view();
        view.funcType() != nullptr && view.funcType()->hasExitType()) {
        fp.result = sem::resultAliasOfBody(view.funcType()->exitType(), fp.result);
    }
    active_.erase(graph);
    grew_ |= merge(memo_[graph], fp);
    done_.insert(graph);
    return memo_[graph];
}

template <typename Bind>
NodeResources
Resolver::fromFootprint(const GraphFootprint &fp, size_t normCount, Bind &&bind) const {
    NodeResources r;
    r.external         = fp.external;
    r.declared         = fp.declared;
    r.spelling         = fp.spelling;
    r.ownSpelling      = fp.ownSpelling;
    r.usedOpenCallback = fp.usedOpenCallback;
    r.unknownAll       = fp.unknownAll;
    r.unknownOpen      = fp.unknownOpen;
    r.openExternal     = fp.openExternal;
    // Where the callee's return comes from, in the caller's numbering: its norm ports are the
    // node's ordinary inputs.
    r.result = fp.result;
    if ((r.result.kind == ResultAlias::Kind::Same || r.result.kind == ResultAlias::Kind::View) &&
        r.result.operand >= normCount) {
        r.result = ResultAlias{.kind = ResultAlias::Kind::Unknown};
    }
    r.allocates = fp.allocates;
    for (const sem::ResourceAccess &access : fp.accesses) {
        NodeAccess a{
            .resource  = access.resource,
            .mode      = access.mode,
            .modifiers = access.modifiers};
        if (access.binding.kind != sem::ResourceBinding::Kind::Ambient) {
            a.value    = bind(access.binding);
            a.anyValue = a.value == kInvalidNodeRef;
        }
        r.accesses.push_back(a);
    }
    for (const sem::AnyUse &use : fp.anyOf) {
        const bool open =
            std::any_of(fp.openAnyOf.begin(), fp.openAnyOf.end(), [&](const sem::AnyUse &own) {
                return own.cls == use.cls;
            });
        r.accesses.push_back(
            NodeAccess{
                .resource = {.cls = use.cls},
                .mode     = use.mode,
                .anyValue = true,
                .open     = open});
    }
    if (fp.anyResource.has_value()) {
        // The call reaches every resource with the access the body's signature promises: the
        // "global" reading, the same one a declared `*` gives.
        r.accesses.push_back(
            NodeAccess{
                .resource = {},
                .mode     = *fp.anyResource,
                .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                .anyValue = true,
                .global   = true,
            });
    }
    if (fp.unknownAll) {
        r.unknown.push_back("a call that reaches resources it cannot name");
    }
    return r;
}

/// The closure a node runs, when it is one this graph holds: the function value stands at With
/// `withArgBase - 1` (`core::functionValueWithBase`: the callee for a call through a value, the
/// operand the declaration names for an operator that runs one), and a closure built here is a
/// BIND of the function's graph whose `with` inputs hold the captured values, in capture order
/// (design principles 2.1; `Builder::captureInto`).
struct ClosureAt {
    /// The body the closure runs, when its owner names one.
    const camel::graph::Graph *target = nullptr;
    /// The captured values, by capture position; kInvalidNodeRef for a position this graph does
    /// not hand over. Empty for a function constant, which captures nothing.
    std::vector<gc_node_ref_t> captures;
    const camel::graph::Graph *body() const { return target; }
};

ClosureAt closureOfValue(
    const camel::graph::Graph &graph, const ResourceOwner &owner, gc_node_ref_t operand) {
    // The body behind a function value, when its owner names one: a constant function names its
    // graph, and a closure built here is a BIND of one (its `with` inputs are the values it
    // captured, in capture order). One reading for the two places that ask -- the value a call
    // node calls and the value a higher-order operator's declaration names.
    const camel::graph::GraphView &view = graph.view();
    const gc_node_ref_t value           = valueBehindGatesOfView(view, operand);
    if (value == kInvalidNodeRef) {
        return ClosureAt{};
    }
    if (owner.functionTarget) {
        if (const camel::graph::Graph *target = owner.functionTarget(graph, value)) {
            ClosureAt out;
            out.target = target;
            if (view.kindOf(value) == camel::graph::NodeKind::Bind) {
                const auto bound = view.inputs(value, camel::graph::PortGroup::Context);
                out.captures.assign(bound.begin(), bound.end());
            }
            return out;
        }
    }
    if (const ::Function *fn = staticFunctionOf(graph, value)) {
        return ClosureAt{.target = fn->graph()};
    }
    return ClosureAt{};
}

ClosureAt closureAt(
    const camel::graph::Graph &graph, const ResourceOwner &owner, gc_node_ref_t ref,
    size_t withArgBase) {
    const auto with = graph.view().inputs(ref, camel::graph::PortGroup::Context);
    if (withArgBase == 0 || withArgBase > with.size()) {
        return ClosureAt{};
    }
    return closureOfValue(graph, owner, with[withArgBase - 1]);
}

NodeResources Resolver::node(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    NodeResources r = accessesOf(graph, ref);
    // An observed access is the debug channel's write: in the semantics it changes nothing, enters
    // no footprint and orders nothing (resource_semantics: `observed` erases the access). The
    // declaration keeps it so the operator still names its channel, but every commit reading of
    // resources -- order completeness, effect containment, conflict and new-access checks -- must
    // see the node as touching nothing.
    for (const NodeAccess &access : r.accesses) {
        if (access.modifiers.observed) {
            r.observedReads.push_back(access);
        }
    }
    std::erase_if(r.accesses, [](const NodeAccess &access) { return access.modifiers.observed; });
    // An effect outside the program that names no resource at all -- an operator whose declaration
    // gives it an external effect and no access, or the conservative reading of an undeclared one
    // with nothing to bind to -- is the "global" resource: it may be any resource, so it keeps its
    // order with every effect (design principles 3.3). The model carries that as one access of
    // unknown class with `anyValue`: compatible() meets the access of any resource, and the other
    // side of the pair is asked for nothing. Two effects that name *different* resources stay
    // unrelated, which is the whole point of judging a conflict by resource (F9).
    if (r.external && r.accesses.empty()) {
        r.accesses.push_back(
            NodeAccess{
                .resource = {},
                .mode     = AccessMode::ReadModifyWrite,
                .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                .anyValue = true,
                .global   = true,
            });
    }
    return r;
}

GraphBodyFacts Resolver::callBodyFacts(const camel::graph::Graph &callee) const {
    // One judgment, asked of the owner: where this graph's body facts are read from
    // (GraphBodyPlace). Counting the graph's nodes does not answer it -- a declaration graph
    // carries a port node for every parameter -- and a graph being built from source is not a
    // placeholder and never reads a record (the owner's `bodyFacts` hook only answers `Record`).
    const GraphBodyPlace place =
        owner_.graphBodyPlace ? owner_.graphBodyPlace(callee) : GraphBodyPlace::Here;
    if (place == GraphBodyPlace::Record) {
        // A cache hit's declaration graph: the record the hit kept for it is its reading. A record
        // that does not name every fact is not a hit; the owner's hook reports that defect.
        if (owner_.bodyFacts) {
            if (const std::optional<GraphBodyFacts> recorded = owner_.bodyFacts(callee)) {
                return *recorded;
            }
        }
        return GraphBodyFacts{
            .result    = sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown},
            .allocates = sem::Resource{.cls = sem::ResourceClass::Unknown}};
    }
    if (place == GraphBodyPlace::NativeDeclaration) {
        // A body-less declaration (a native function's declaration or a rule's binding graph) says
        // what the call reaches -- the signature the caller already read -- and nothing about where
        // its result comes from or what it makes: unknown, the conservative reading, never fresh.
        // Fresh would drop a write made through the result as local to the callee.
        return GraphBodyFacts{
            .result    = sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown},
            .allocates = sem::Resource{.cls = sem::ResourceClass::Unknown}};
    }
    // The body is here (or is being built, whose walk so far is the fixed point of a recursive
    // call): walk it.
    const GraphFootprint footprint = footprint_(&callee);
    return GraphBodyFacts{.result = footprint.result, .allocates = footprint.allocates};
}

NodeResources Resolver::accessesOf(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    const camel::graph::GraphView &view = graph.view();
    switch (view.kindOf(ref)) {
    case camel::graph::NodeKind::Oper:
        return oper(graph, ref);
    case camel::graph::NodeKind::Func: {
        const auto norm                   = view.inputs(ref, camel::graph::PortGroup::Normal);
        const camel::graph::Graph *callee = owner_.callee ? owner_.callee(graph, ref) : nullptr;
        const auto *calleeType            = callee != nullptr ? callee->view().funcType() : nullptr;
        NodeResources r;
        // The live reading stands for a body being built or already measured: a declaration that
        // wrote no clause does not say what such a body reaches, and its incomplete walk is not a
        // reading of it. The declared signature answers when the owner has no live reading.
        const std::optional<sem::ResourceSignature> live = callee != nullptr && owner_.liveSignature
                                                               ? owner_.liveSignature(*callee)
                                                               : std::nullopt;
        const sem::ResourceSignature *published =
            live.has_value() ? &*live
                             : (calleeType != nullptr ? &calleeType->resources() : nullptr);
        if (callee != nullptr && calleeType != nullptr && published != nullptr &&
            published->mode == sem::ResourceSignature::Mode::Concrete &&
            published->captures.empty()) {
            r = fromSignature(
                *published,
                calleeType->withTypesCount(),
                graph,
                ref,
                /*withArgBase=*/0);
            addFunctionArgumentAccessesForCall(r, graph, ref, calleeType, /*withArgBase=*/0);
            const GraphBodyFacts facts = callBodyFacts(*callee);
            r.result                   = facts.result;
            if ((r.result.kind == ResultAlias::Kind::Same ||
                 r.result.kind == ResultAlias::Kind::View) &&
                r.result.operand >= norm.size()) {
                r.result = ResultAlias{.kind = ResultAlias::Kind::Unknown};
            }
            r.allocates = facts.allocates;
            return r;
        }
        const auto with = view.inputs(ref, camel::graph::PortGroup::Context);
        // A direct call hands its callee's captures in as `with` inputs after the declared `with`
        // arguments (`Builder::linkCaptureSites`), so a capture names a value this node does hold,
        // at the position the callee's own port numbering puts it in. Reading it as unknown instead
        // makes the caller carry an `any` of the capture's class -- a resource the call does not
        // reach, held for a value the caller is holding (design principles 3.3, effect masking).
        const size_t declared = callee != nullptr ? declaredWithPorts(*callee) : 0;
        r                     = fromFootprint(
            footprint_(callee),
            norm.size(),
            [&](const sem::ResourceBinding &b) -> gc_node_ref_t {
                switch (b.kind) {
                case sem::ResourceBinding::Kind::Norm:
                    return b.index < norm.size() ? norm[b.index] : kInvalidNodeRef;
                case sem::ResourceBinding::Kind::With:
                    return b.index < with.size() ? with[b.index] : kInvalidNodeRef;
                case sem::ResourceBinding::Kind::Capture: {
                    const size_t at = declared + size_t(b.index);
                    return at < with.size() ? with[at] : kInvalidNodeRef;
                }
                default:
                    return kInvalidNodeRef;
                }
            });
        addFunctionArgumentAccessesForCall(r, graph, ref, calleeType, /*withArgBase=*/0);
        return r;
    }
    case camel::graph::NodeKind::Call:
        return call(graph, ref);
    case camel::graph::NodeKind::Loop:
        return loop(graph, ref);
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Gate:
    case camel::graph::NodeKind::Join:
        // A copy is a new object nobody else refers to, and no other kind reaches a resource
        // through this node: the answer is the same one, so it is asked once (the copy is a
        // `Clone` by its shape, `camel/graph/oper_shape.h`).
        return NodeResources{};
    case camel::graph::NodeKind::Each:
        // `each` is a consumer: its space is a stream, and the pull is the node's own access.
        return streamConsumer(graph, ref);
    }
}

NodeResources Resolver::oper(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    const auto &table               = core::OperatorTable::instance();
    const core::OperId id           = graph.view().operatorOf(ref);
    const sem::OperatorSemantics *s = table.semantics(id);
    const auto norm                 = graph.view().inputs(ref, camel::graph::PortGroup::Normal);
    const auto with                 = graph.view().inputs(ref, camel::graph::PortGroup::Context);

    NodeResources r;
    sem::ResourceSpec spec;
    if (s != nullptr && s->resources) {
        spec = *s->resources;
    } else {
        // The word the record states, read back the way the record answers it (design principles
        // 3.3): `pure` is the empty access list, `Effectful` (or a clause nobody stated) is the
        // one that reaches outside the program.
        const sem::Effect effect = table.effectOf(id);
        spec = sem::conservativeResources(
            norm.size(),
            with.size(),
            effect == sem::Effect::Pure,
            effect == sem::Effect::Effectful || effect == sem::Effect::Undeclared);
        r.declared = effect == sem::Effect::Pure;
    }
    r.result    = spec.result;
    r.allocates = spec.allocates;
    r.external  = spec.externalEffect;
    r.spelling  = spec.spelling;
    // The operator's declaration names its own spelling; a spelling a function value in one of its
    // slots brings is that value's clause, read through `fromFunctionSlots`.
    r.ownSpelling = spec.spelling;
    if (s == nullptr || !s->resources) {
        if (table.effectOf(id) == sem::Effect::Undeclared) {
            r.unknown.push_back(
                "the operator '" + std::string(table.uri(id)) + "' has no effect record");
        }
    }
    if (!spec.functionSlots.empty()) {
        // An operator that runs a function the program hands it has that function's accesses *as
        // well as* the ones it declares for itself (design principles 3.3): a node's effect is the
        // union of the two, and neither replaces the other. The value's half is read off the value
        // the declaration names, where a call through a value reads its callee; reading the spec's
        // empty access list here is what made such a node "touches nothing" while it ran code.
        bool first = true;
        for (const sem::ResourceBinding &slot : spec.functionSlots) {
            const NodeResources fromValue = fromFunctionSlots(graph, ref, spec, slot, s);
            r.accesses.insert(
                r.accesses.end(),
                fromValue.accesses.begin(),
                fromValue.accesses.end());
            r.external = r.external || fromValue.external;
            r.spelling         = r.spelling || fromValue.spelling;
            r.ownSpelling      = r.ownSpelling || fromValue.ownSpelling;
            r.usedOpenCallback = r.usedOpenCallback || fromValue.usedOpenCallback;
            r.unknownAll       = r.unknownAll || fromValue.unknownAll;
            r.unknownOpen      = r.unknownOpen || fromValue.unknownOpen;
            r.openExternal     = r.openExternal || fromValue.openExternal;
            r.unknown.insert(r.unknown.end(), fromValue.unknown.begin(), fromValue.unknown.end());
            r.observedReads.insert(
                r.observedReads.end(),
                fromValue.observedReads.begin(),
                fromValue.observedReads.end());
            r.declared = first ? fromValue.declared : (r.declared && fromValue.declared);
            first      = false;
        }
    }
    for (const sem::ResourceAccess &access : spec.accesses) {
        if (access.binding.kind == sem::ResourceBinding::Kind::Ambient &&
            access.resource.cls == sem::ResourceClass::Unknown) {
            // The "global" access of a record (`externalGlobal`): every resource, with the access
            // the record states. It is the same reading an operator that declares nothing gets,
            // and it keeps the mode the record gave (`process::exit` writes, and does not read).
            r.accesses.push_back(
                NodeAccess{
                    .resource = {},
                    .mode     = access.mode,
                    .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                    .anyValue = true,
                    .global   = true,
                });
            continue;
        }
        NodeAccess a{
            .resource  = access.resource,
            .mode      = access.mode,
            .region    = access.region,
            .modifiers = access.modifiers};
        switch (access.binding.kind) {
        case sem::ResourceBinding::Kind::Norm:
            a.value =
                access.binding.index < norm.size() ? norm[access.binding.index] : kInvalidNodeRef;
            break;
        case sem::ResourceBinding::Kind::With:
            a.value =
                access.binding.index < with.size() ? with[access.binding.index] : kInvalidNodeRef;
            break;
        default:
            break;
        }
        // An access of unknown class (the conservative reading) may reach anything its operand
        // holds, not only the operand itself; a missing operand cannot be told either.
        a.anyValue = access.resource.cls != ResourceClass::Ambient &&
                     (access.resource.cls == ResourceClass::Unknown || a.value == kInvalidNodeRef);
        if (a.anyValue) {
            a.value = kInvalidNodeRef;
        }
        r.accesses.push_back(a);
    }
    return r;
}

NodeResources Resolver::fromFunctionSlots(
    const camel::graph::Graph &graph, gc_node_ref_t ref, const sem::ResourceSpec &spec,
    const sem::ResourceBinding &where, const sem::OperatorSemantics *facts) const {
    // What the operator runs is the value in the operand the declaration names, or nothing this
    // reading can see: an absent operand and a value that is not a function are the same answer as
    // an unreadable callee gets in `call`. A type that writes no clause (`Generic`) is not that
    // answer: the declaration says *how* the operator calls the value it is handed, and what that
    // call reaches is the instantiation's (design principles 3.3), which is read below from the
    // value rather than given up on.
    const core::FunctionValueClause site = clauseOfOperand(graph, ref, where);
    NodeResources r;
    if (!site.clause.has_value()) {
        if (where.kind != sem::ResourceBinding::Kind::Norm &&
            where.kind != sem::ResourceBinding::Kind::With) {
            r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true});
            r.result     = ResultAlias{.kind = ResultAlias::Kind::Unknown};
            r.external   = true;
            r.declared   = false;
            r.unknownAll = true;
            r.unknown.push_back("a call through a value that names no clause");
            return r;
        }
        const camel::graph::GraphView &view = graph.view();
        const auto operands = where.kind == sem::ResourceBinding::Kind::Norm
                                  ? view.inputs(ref, camel::graph::PortGroup::Normal)
                                  : view.inputs(ref, camel::graph::PortGroup::Context);
        if (size_t(where.index) >= operands.size()) {
            r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true});
            r.result     = ResultAlias{.kind = ResultAlias::Kind::Unknown};
            r.external   = true;
            r.declared   = false;
            r.unknownAll = true;
            r.unknown.push_back("a call through a value that names no clause");
            return r;
        }
        const gc_node_ref_t value = valueBehindGatesOfView(view, operands[size_t(where.index)]);
        // A body the program writes where the operator takes it is in hand, so the call reaches
        // what that body reaches and it is measured the way a call through a closure value measures
        // its callee. An element call hands the callback's parameters element values, which are no
        // operands of this node, so a use bound to one of them stays "some resource of its class",
        // the same as for a call through a closure value.
        if (const ClosureAt closure = closureOfValue(graph, owner_, value);
            closure.body() != nullptr) {
            const GraphFootprint measured = footprint_(closure.body());
            r.external                    = measured.external;
            r.declared                    = measured.declared;
            r.spelling                    = measured.spelling;
            r.ownSpelling                 = measured.ownSpelling;
            r.unknownAll                  = measured.unknownAll;
            r.unknownOpen                 = measured.unknownOpen;
            r.openExternal                = measured.openExternal;
            r.usedOpenCallback            = measured.usedOpenCallback;
            if (measured.unknownAll) {
                r.unknown.push_back("a call that reaches resources it cannot name");
            }
            for (const sem::ResourceAccess &access : measured.accesses) {
                if (access.binding.kind == sem::ResourceBinding::Kind::Ambient) {
                    r.accesses.push_back(
                        NodeAccess{
                            .resource  = access.resource,
                            .mode      = access.mode,
                            .modifiers = access.modifiers});
                    continue;
                }
                if (access.binding.kind == sem::ResourceBinding::Kind::Capture) {
                    // A capture's position is the closure's `with` input for it, which this graph
                    // holds: the use names that value, or it is one handle of its class when the
                    // graph does not hand it over.
                    const size_t at = size_t(access.binding.index) < closure.captures.size()
                                          ? size_t(access.binding.index)
                                          : closure.captures.size();
                    const gc_node_ref_t captured =
                        at < closure.captures.size() ? closure.captures[at] : kInvalidNodeRef;
                    r.accesses.push_back(
                        NodeAccess{
                            .resource  = access.resource,
                            .mode      = access.mode,
                            .value     = captured,
                            .anyValue  = captured == kInvalidNodeRef,
                            .modifiers = access.modifiers});
                    r.declared = r.declared && captured != kInvalidNodeRef;
                    continue;
                }
                r.accesses.push_back(
                    NodeAccess{
                        .resource  = access.resource,
                        .mode      = access.mode,
                        .anyValue  = true,
                        .modifiers = access.modifiers});
                r.declared = false;
            }
            for (const sem::AnyUse &use : measured.anyOf) {
                const bool open = std::any_of(
                    measured.openAnyOf.begin(),
                    measured.openAnyOf.end(),
                    [&](const sem::AnyUse &own) { return own.cls == use.cls; });
                r.accesses.push_back(
                    NodeAccess{
                        .resource = {.cls = use.cls},
                        .mode     = use.mode,
                        .anyValue = true,
                        .open     = open});
                r.declared = false;
            }
            // What the operator gives back is the operator's (the comment at the end of this
            // function): the callback's result alias is not this node's.
            r.result    = spec.result;
            r.allocates = spec.allocates;
            return r;
        }
        // A value handed in from outside: the reach is the instantiation's, and this body reads it
        // as a use of the value that carries it. A function-typed parameter of this body is a port,
        // so the footprint names that port and each call site reads the signature of the value it
        // hands in (`FootprintWalk::of` places a port's use on its binding); a value whose origin
        // this graph cannot name keeps the conservative answer there. Reading "every resource there
        // is" here is what left an operator with a callback un-coverable by any declaration its
        // caller could write.
        r.accesses.push_back(
            NodeAccess{
                .resource = {.cls = ResourceClass::Unknown},
                .mode     = AccessMode::ReadModifyWrite,
                .value    = value,
                .anyValue = false,
                .open     = true});
        r.result       = spec.result;
        r.allocates    = spec.allocates;
        r.declared     = false;
        r.unknownAll   = true;
        r.unknownOpen  = true;
        r.openExternal = true;
        r.unknown.push_back("a call through a value that names no clause");
        return r;
    }
    // The clause is read where a call through a value reads it, and its parameters are placed on
    // the operand the call would pass: the function value stands where a callee stands, so the
    // clause's `with` parameters start one past it -- the base is the shared reading's, not this
    // site's. An operator that takes the function as an ordinary operand cannot place them -- and a
    // use that cannot be placed is "some resource of its class", the reading `fromSignature` gives
    // a capture, never a dropped one.
    if (where.kind == sem::ResourceBinding::Kind::With) {
        r = fromSignature(*site.clause, site.withCount, graph, ref, site.withArgBase);
        const auto context = graph.view().inputs(ref, camel::graph::PortGroup::Context);
        if (size_t(where.index) < context.size() &&
            callerSuppliedValue(graph, context[size_t(where.index)])) {
            // The function value is the caller's: the spelling its clause states reaches the
            // caller, not this body's own reading.
            r.ownSpelling = false;
        }
    } else {
        const sem::ResourceSignature &signature = *site.clause;
        r.external                              = signature.external;
        for (const auto &use : signature.params) {
            r.accesses.push_back(
                NodeAccess{
                    .resource = {.cls = use.cls, .name = use.name},
                    .mode     = use.mode,
                    .anyValue = true,
                });
        }
        for (const auto &use : signature.ambient) {
            r.accesses.push_back(
                NodeAccess{
                    .resource  = {.cls = ResourceClass::Ambient, .name = use.name},
                    .mode      = use.mode,
                    .modifiers = use.modifiers,
                });
        }
        for (const sem::AnyUse &use : signature.anyOf) {
            r.accesses.push_back(
                NodeAccess{.resource = {.cls = use.cls}, .mode = use.mode, .anyValue = true});
        }
        for ([[maybe_unused]] uint8_t capture : signature.captures) {
            r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true});
        }
        // A use of a parameter that cannot be placed is "some resource of its class", which is the
        // conservative reading; a clause that names nothing has no such use, so its reading is the
        // clause's own (`pure`) and the accesses above are the statement, not a fallback.
        r.declared = signature.params.empty() && signature.ambient.empty();
    }
    // What the operator gives back is the operator's: `map` answers a new array even through a
    // callback that hands its argument back, so the function's result alias is not this node's.
    r.result    = spec.result;
    r.allocates = spec.allocates;
    return r;
}

NodeResources Resolver::call(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    const camel::graph::GraphView &view = graph.view();
    const auto norm                     = view.inputs(ref, camel::graph::PortGroup::Normal);
    const auto with                     = view.inputs(ref, camel::graph::PortGroup::Context);
    // The callee is With input 0: a known function when it is a constant, or a closure this
    // graph builds from one (a FILL of a constant function and the captured values).
    const ClosureAt closure                    = closureAt(graph, owner_, ref, /*withArgBase=*/1);
    const camel::graph::Graph *callee          = closure.body();
    const std::vector<gc_node_ref_t> &captures = closure.captures;
    if (callee == nullptr) {
        // A call through a value: the value's function type is where its effect is written, and it
        // is the one thing a call site can read when the callee's body is not statically known --
        // `declaredClauseAt` reads the same place, through the same reading. A type that writes a
        // clause is read as written, `pure` included: `pure` is the clause that names no access and
        // no outside effect, but it does not say what the call allocates. A type that promises
        // nothing (a `Generic` clause: no clause written, `docs/design/evaluation/resources.cn.md`)
        // is not a reading at all, so the call keeps the conservative one: recording it as
        // `unknown` is the honest answer about a value whose reach the program does not state.
        // Reaching that fallback is a fact about the type, not about the call site; one type that
        // lands there is the one `autodiff`'s `grad` answers with.
        if (!with.empty()) {
            const core::FunctionValueClause site = clauseOfCall(graph, ref);
            // The clause is read in one place (`core::functionValueClause`, through the one lookup
            // below), together with the base its `with` parameters land at; a `captures` list is
            // not a reason to refuse the reading, because `fromSignature` reads each capture's
            // class off the value's own type and never drops the access it stands for. What the
            // type cannot say is what an absent clause (`Generic`) says, and that keeps the
            // conservative answer below.
            if (site.clause.has_value()) {
                // A call through a value reads the function arguments it is handed the same way a
                // call to a known body does: the argument's own resources are the caller's count,
                // and an open callback's unknown classes are replaced by that argument's reading.
                NodeResources r =
                    fromSignature(*site.clause, site.withCount, graph, ref, site.withArgBase);
                if (callerSuppliedValue(graph, with[0])) {
                    // The value the call runs is the caller's: the spelling its clause states is
                    // the caller's reach, not this body's own reading.
                    r.ownSpelling = false;
                }
                addFunctionArgumentAccessesForCall(
                    r,
                    graph,
                    ref,
                    functionTypeOfValue(graph, valueBehindGatesOfView(view, with[0])),
                    site.withArgBase);
                // A call through a function value has no graph in hand, so where its result
                // comes from is unknown and it may allocate a resource of any class; only a known
                // graph supplies those facts. An allocation whose class is Unknown is that "may
                // allocate": a fact the caller must count, never the absence of one.
                r.result    = ResultAlias{.kind = ResultAlias::Kind::Unknown};
                r.allocates = sem::Resource{.cls = sem::ResourceClass::Unknown};
                return r;
            }
        }
        // No clause to read: anything may happen, an allocation included. The value is the caller's
        // open callback, so what it reaches is the caller's count and not this body's promise.
        NodeResources r;
        r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true, .open = true});
        r.result       = ResultAlias{.kind = ResultAlias::Kind::Unknown};
        r.allocates    = sem::Resource{.cls = sem::ResourceClass::Unknown};
        r.external     = true;
        r.declared     = false;
        r.unknownAll   = true;
        r.unknownOpen  = true;
        r.openExternal = true;
        r.unknown.push_back("a call through a value that names no clause");
        return r;
    }
    // A callee whose type publishes its resources: the accesses of the call come from the type's
    // clause (docs/design/evaluation/resources.cn.md 4), not from walking the body; where its
    // result comes from and what it allocates are facts of the callee's graph, read from its
    // footprint summary. A Generic type (a Camel body, until its signature is inferred) keeps the
    // body walk. So does a signature that names a capture: it says which value the callee captured,
    // and the walk reads that use back onto the very value this graph handed over (design
    // principles 3.3, effect masking) -- one resource per value, where the type alone would have
    // had to settle for the class. A closure that writes a `var` it captured carries the capture in
    // its type, so this is the common case for one.
    const core::type::FunctionType *calleeType =
        callee != nullptr ? callee->view().funcType() : nullptr;
    std::optional<sem::ResourceSignature> live =
        callee != nullptr && owner_.liveSignature ? owner_.liveSignature(*callee) : std::nullopt;
    const sem::ResourceSignature *published =
        live.has_value() ? &*live : (calleeType != nullptr ? &calleeType->resources() : nullptr);
    if (published != nullptr && published->mode == sem::ResourceSignature::Mode::Concrete &&
        published->captures.empty()) {
        NodeResources r = fromSignature(
            *published,
            calleeType != nullptr ? calleeType->withTypesCount() : size_t(0),
            graph,
            ref,
            /*withArgBase=*/1);
        addFunctionArgumentAccessesForCall(r, graph, ref, calleeType, /*withArgBase=*/1);
        const GraphBodyFacts facts = callBodyFacts(*callee);
        r.result                   = facts.result;
        if ((r.result.kind == ResultAlias::Kind::Same ||
             r.result.kind == ResultAlias::Kind::View) &&
            r.result.operand >= norm.size()) {
            r.result = ResultAlias{.kind = ResultAlias::Kind::Unknown};
        }
        r.allocates = facts.allocates;
        return r;
    }
    NodeResources r = fromFootprint(
        footprint_(callee),
        norm.size(),
        [&](const sem::ResourceBinding &b) -> gc_node_ref_t {
            switch (b.kind) {
            case sem::ResourceBinding::Kind::Norm:
                return b.index < norm.size() ? norm[b.index] : kInvalidNodeRef;
            case sem::ResourceBinding::Kind::With:
                // With input 0 is the callee; the explicit with arguments follow it.
                return size_t(b.index) + 1 < with.size() ? with[b.index + 1] : kInvalidNodeRef;
            case sem::ResourceBinding::Kind::Capture:
                return b.index < captures.size() ? captures[b.index] : kInvalidNodeRef;
            default:
                return kInvalidNodeRef;
            }
        });
    addFunctionArgumentAccessesForCall(r, graph, ref, calleeType, /*withArgBase=*/1);
    return r;
}

NodeResources Resolver::fromSignature(
    const sem::ResourceSignature &signature, size_t withCount, const camel::graph::Graph &graph,
    gc_node_ref_t ref, size_t withArgBase) const {
    const camel::graph::GraphView &view = graph.view();
    const auto norm                     = view.inputs(ref, camel::graph::PortGroup::Normal);
    const auto with                     = view.inputs(ref, camel::graph::PortGroup::Context);
    NodeResources r;
    r.external = signature.external;
    // A declaration that names the spelling names it for the caller's reading too: the caller
    // reaches it through the callee. A caller that reads this at a value its caller supplied turns
    // the own part off (`callerSuppliedValue`).
    r.spelling    = signature.spelling;
    r.ownSpelling = signature.spelling;
    if (!signature.anyOf.empty()) {
        r.unknown.push_back("a call that reaches resources it cannot name");
    }
    // The signature's operand numbering is the callee's: with parameters first, ordinary ones
    // after. It is the same mapping as fromFootprint's bind, with the class the declaration gave
    // the parameter.
    const auto argument = [&](uint8_t index) -> gc_node_ref_t {
        if (index < withCount) {
            const size_t at = size_t(index) + withArgBase;
            return at < with.size() ? with[at] : kInvalidNodeRef;
        }
        const size_t at = size_t(index) - withCount;
        return at < norm.size() ? norm[at] : kInvalidNodeRef;
    };
    for (const auto &use : signature.params) {
        NodeAccess a{.resource = {.cls = use.cls, .name = use.name}, .mode = use.mode};
        a.value    = argument(use.index);
        a.anyValue = use.cls == ResourceClass::Unknown || a.value == kInvalidNodeRef;
        if (a.anyValue) {
            a.value = kInvalidNodeRef;
        }
        r.accesses.push_back(std::move(a));
    }
    for (const auto &use : signature.ambient) {
        r.accesses.push_back(
            NodeAccess{
                .resource  = {.cls = ResourceClass::Ambient, .name = use.name},
                .mode      = use.mode,
                .modifiers = use.modifiers,
            });
    }
    for (const sem::AnyUse &use : signature.anyOf) {
        r.accesses.push_back(
            NodeAccess{.resource = {.cls = use.cls}, .mode = use.mode, .anyValue = true});
    }
    if (signature.anyResource.has_value()) {
        // `*`: every resource, with the access the clause wrote. It is no resource a name or an
        // operand could be bound to, so it is the "global" reading: it meets every resource, and
        // the mode is what the caller counts (`uses *` reads, `uses var *` writes).
        r.accesses.push_back(
            NodeAccess{
                .resource = {},
                .mode     = *signature.anyResource,
                .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                .anyValue = true,
                .global   = true,
            });
    }
    // A capture is an extra argument the type names by position and nothing else
    // (`ResourceSignature::captures` is a list of positions; docs/design/evaluation/resources.cn.md
    // 5's table of the graph data model: after a direct call's `with` arguments, and inside the
    // FILL that builds the closure when it is a function value). Its class therefore comes from
    // *the captured value's type*, never from a guess:
    //
    //   * a handle (`Ref<T>`, a named reference type) is one resource per value (
    //     docs/design/evaluation/resources.cn.md 2), so the class is the declaration's name for it
    //     and the value says which one. When this graph hands that value over -- a direct call's
    //     `with` argument, a FILL's input for a closure built here -- the access names it; when it
    //     does not, the access is "one handle of that class", which is an unknown *of a class* and
    //     not the global unknown the design keeps for state that names nothing (design
    //     principles 3.3);
    //   * a function value's reach is its type's clause, read the way a function *argument* is
    //     read: its parameters have no operand to land on here, because the call of it is inside
    //     the closure's body;
    //   * a value with no identity is no resource at all -- copying it into the closure is not an
    //     effect a caller can observe (design principles 3.5), so it produces no access.
    //
    // Only a capture whose value this graph neither holds nor types keeps the conservative answer,
    // and that is the opaque case: nothing says which resource it is.
    const ClosureAt closure         = closureAt(graph, owner_, ref, withArgBase);
    const camel::graph::Graph *body = closure.body();
    for (uint8_t position : signature.captures) {
        const gc_node_ref_t at = size_t(position) < closure.captures.size()
                                     ? closure.captures[position]
                                     : kInvalidNodeRef;
        // The node the capture came from: the value this graph hands over, or, when the call site
        // does not hand it over, the origin the owner records for that capture position.
        GraphNodeRef captured{&graph, at};
        if (!captured.valid() && body != nullptr && owner_.capturedValues) {
            const std::vector<GraphNodeRef> origins = owner_.capturedValues(*body);
            if (size_t(position) < origins.size()) {
                captured = origins[position];
            }
        }
        if (captured.valid() && owner_.moduleVariable) {
            if (const auto name = owner_.moduleVariable(*captured.graph, captured.node);
                name.has_value()) {
                // A module variable is ambient state, not a value the caller holds: this body
                // reaches the same cell its caller does, so it is written like any other use of
                // the cell.
                r.accesses.push_back(
                    NodeAccess{
                        .resource = {.cls = ResourceClass::Ambient, .name = *name},
                        .mode     = AccessMode::ReadModifyWrite,
                    });
                continue;
            }
        }
        const core::type::Type *type =
            captured.valid() ? captured.graph->view().typeOf(captured.node) : nullptr;
        if (type == nullptr && body != nullptr) {
            // The call site does not hand the value over (a closure called where it was not made):
            // the capture port of its own body is the same value's type, read where it was built.
            const camel::graph::GraphView &bodyView = body->view();
            const auto ports = bodyView.ports(camel::graph::PortGroup::Capture);
            if (size_t(position) < ports.size()) {
                type = bodyView.typeOf(ports[position]);
            }
        }
        if (type == nullptr) {
            r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true});
            r.declared = false;
            continue;
        }
        if (sem::isHandleType(type)) {
            NodeAccess access{
                .resource = {.cls = ResourceClass::Handle, .name = sem::handleResourceName(type)},
            };
            access.value =
                captured.valid() && captured.graph == &graph ? captured.node : kInvalidNodeRef;
            access.anyValue = access.value == kInvalidNodeRef;
            r.accesses.push_back(std::move(access));
            continue;
        }
        if (type->code() == core::type::TypeCode::Function) {
            const auto &captured = static_cast<const core::type::FunctionType *>(type)->resources();
            if (captured.mode == sem::ResourceSignature::Mode::Concrete) {
                for (const auto &use : captured.params) {
                    r.accesses.push_back(
                        NodeAccess{
                            .resource = {.cls = use.cls, .name = use.name},
                            .mode     = use.mode,
                            .anyValue = true,
                        });
                }
                for (const auto &use : captured.ambient) {
                    r.accesses.push_back(
                        NodeAccess{
                            .resource  = {.cls = ResourceClass::Ambient, .name = use.name},
                            .mode      = use.mode,
                            .modifiers = use.modifiers,
                        });
                }
                for (const sem::AnyUse &use : captured.anyOf) {
                    r.accesses.push_back(
                        NodeAccess{
                            .resource = {.cls = use.cls},
                            .mode     = use.mode,
                            .anyValue = true});
                }
            }
            // What that function captured is no value this graph holds, and its type does not say
            // what it is: those positions keep the conservative answer, as they always did.
            for ([[maybe_unused]] uint8_t nested : captured.captures) {
                r.accesses.push_back(NodeAccess{.resource = {}, .anyValue = true});
                r.declared = false;
            }
            continue;
        }
        // Any other type: a copy of it inside the closure reaches nothing its caller holds.
    }
    if ((r.result.kind == ResultAlias::Kind::Same || r.result.kind == ResultAlias::Kind::View) &&
        r.result.operand >= norm.size()) {
        r.result = ResultAlias{.kind = ResultAlias::Kind::Unknown};
    }
    return r;
}

NodeResources Resolver::streamConsumer(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    NodeResources r;
    const camel::graph::GraphView &view = graph.view();
    const camel::graph::NodeKind kind   = view.kindOf(ref);
    bool iterates                     = kind == camel::graph::NodeKind::Each;
    if (kind == camel::graph::NodeKind::Loop) {
        iterates = camel::core::loopHasIterable(view.loopFormOf(ref).kind);
    }
    if (!iterates) {
        return r;
    }
    const auto norm = view.inputs(ref, camel::graph::PortGroup::Normal);
    if (norm.empty()) {
        return r;
    }
    const core::type::Type *type = view.typeOf(norm.front());
    // The producer runs in the round this consumer's pull starts, not among the consumer's nodes.
    // Its resources are therefore the consumer node's: what the stream type names (`T.. uses fs`),
    // or the conservative reading of an open `T..` (what the pull reaches may be any resource).
    forEachStreamInSpace(
        const_cast<core::type::Type *>(type),
        [&](const core::type::StreamType *stream) {
            const sem::ResourceSignature &sig = stream->resources();
            if (sig.mode == sem::ResourceSignature::Mode::Generic || !sig.params.empty() ||
                !sig.captures.empty()) {
                r.accesses.push_back(
                    NodeAccess{
                        .resource = {},
                        .mode     = AccessMode::ReadModifyWrite,
                        .region   = sem::ResourceRegion{.kind = sem::ResourceRegion::Kind::Unknown},
                        .anyValue = true,
                    });
                r.external   = true;
                r.declared   = false;
                r.unknownAll = true;
                r.unknown.push_back("a stream whose type names no resources");
                return;
            }
            for (const auto &use : sig.ambient) {
                r.accesses.push_back(
                    NodeAccess{
                        .resource  = {.cls = ResourceClass::Ambient, .name = use.name},
                        .mode      = use.mode,
                        .modifiers = use.modifiers,
                    });
            }
            for (const sem::AnyUse &use : sig.anyOf) {
                r.accesses.push_back(
                    NodeAccess{.resource = {.cls = use.cls}, .mode = use.mode, .anyValue = true});
            }
            r.external = r.external || sig.external;
            r.spelling = r.spelling || sig.spelling;
            // The stream's type names its producer's resources; the consumer node reads them, so
            // they are counted here as the node's own reading, the way the base reading counted
            // them.
            r.ownSpelling = r.ownSpelling || sig.spelling;
        });
    return r;
}

NodeResources Resolver::loop(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    // The condition and the body are regions of the same graph: the walk visits their nodes like
    // any other. The loop node itself says that its result is anything, and, when it iterates a
    // stream, that its pull reaches the stream's resources.
    NodeResources r = streamConsumer(graph, ref);
    r.result        = ResultAlias{.kind = ResultAlias::Kind::Unknown};
    return r;
}

ValueOrigin Resolver::originOf(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
    const camel::graph::GraphView &view = graph.view();
    for (gc_cnt_t hops = 0; hops <= view.nodeSlotCount() && view.contains(ref); ++hops) {
        ref = valueBehindGatesOfView(view, ref);
        // A value handed back for a `var` argument is the argument's own place (a `var` parameter
        // is a value handed in and handed back), so a use through it is a use of the value the
        // caller gave -- never a value the callee made (handedBackPlaceOf).
        if (const auto place = handedBackPlaceOf(owner_, graph, ref); place.has_value()) {
            ref = *place;
            continue;
        }
        // A copy and a construction make a value of their own: asked of the operator the node
        // names, or of the kind for the form the front end still builds
        // (`camel/graph/oper_shape.h`).
        const camel::ops::OperShape shape = view.shapeOf(ref);
        if (shape == camel::ops::OperShape::Clone || shape == camel::ops::OperShape::Construction ||
            view.kindOf(ref) == camel::graph::NodeKind::Bind) {
            return ValueOrigin{ValueOrigin::Kind::Fresh, ref};
        }
        switch (view.kindOf(ref)) {
        case camel::graph::NodeKind::Port:
            return ValueOrigin{ValueOrigin::Kind::Port, ref};
        case camel::graph::NodeKind::Oper:
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call:
        case camel::graph::NodeKind::Loop: {
            const ResultAlias result = this->node(graph, ref).result;
            if (result.kind == ResultAlias::Kind::Fresh) {
                return ValueOrigin{ValueOrigin::Kind::Fresh, ref};
            }
            const auto norm = view.inputs(ref, camel::graph::PortGroup::Normal);
            if ((result.kind == ResultAlias::Kind::Same ||
                 result.kind == ResultAlias::Kind::View) &&
                result.operand < norm.size()) {
                ref = norm[result.operand];
                continue;
            }
            return ValueOrigin{ValueOrigin::Kind::Unknown, ref};
        }
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
            return ValueOrigin{ValueOrigin::Kind::Unknown, ref};
        }
    }
    return ValueOrigin{ValueOrigin::Kind::Unknown, ref};
}

bool Resolver::mayAlias(const camel::graph::Graph &graph, gc_node_ref_t a, gc_node_ref_t b) const {
    const ValueOrigin x = originOf(graph, a);
    const ValueOrigin y = originOf(graph, b);
    if (x.kind == ValueOrigin::Kind::Unknown || y.kind == ValueOrigin::Kind::Unknown || x == y) {
        return true;
    }
    // Two different fresh allocations, or a fresh one and a received value: different objects.
    if (x.kind != ValueOrigin::Kind::Port || y.kind != ValueOrigin::Kind::Port) {
        return false;
    }
    // Two received values may be one: a caller passes one name twice. Two `var` parameters of this
    // graph are the case that cannot happen -- a call that gives one name to both is refused as
    // `VarArgumentSameRoot` (design principles 3.5), so the two values are two values however a
    // caller reaches them. A handle is what that refusal leaves out: two names of one handle
    // (`var b = a`) are two names and one object, so a `var` parameter of a handle type keeps the
    // conservative answer.
    const auto varFormalOf = [&graph](gc_node_ref_t port) -> bool {
        const camel::graph::GraphView &view = graph.view();
        const auto norm                     = view.ports(camel::graph::PortGroup::Normal);
        const auto at                       = std::find(norm.begin(), norm.end(), port);
        if (at == norm.end()) {
            return false;
        }
        const size_t index                               = static_cast<size_t>(at - norm.begin());
        const camel::core::type::FunctionType *signature = view.funcType();
        if (signature == nullptr || index >= signature->normTypesCount() ||
            !signature->normIsVarAt(index)) {
            return false;
        }
        return !sem::isHandleType(signature->normTypeAt(index));
    };
    return !(varFormalOf(x.node) && varFormalOf(y.node));
}

sem::ResultAlias Resolver::resultOf(const camel::graph::Graph &graph, gc_node_ref_t value) const {
    const camel::graph::GraphView &view = graph.view();
    for (gc_cnt_t hops = 0; hops <= view.nodeSlotCount() && view.contains(value); ++hops) {
        value = valueBehindGatesOfView(view, value);
        // A copy and a construction make a value of their own: asked of the operator the node
        // names, or of the kind for the form the front end still builds
        // (`camel/graph/oper_shape.h`).
        const camel::ops::OperShape shape = view.shapeOf(value);
        if (shape == camel::ops::OperShape::Clone || shape == camel::ops::OperShape::Construction ||
            view.kindOf(value) == camel::graph::NodeKind::Bind) {
            return sem::ResultAlias{.kind = ResultAlias::Kind::Fresh};
        }
        switch (view.kindOf(value)) {
        case camel::graph::NodeKind::Port: {
            const auto norm = view.ports(camel::graph::PortGroup::Normal);
            const auto at   = std::find(norm.begin(), norm.end(), value);
            // A with port or a capture is not a norm port of the footprint; the footprint has no
            // binding for it yet.
            return at == norm.end() ? sem::ResultAlias{.kind = ResultAlias::Kind::Unknown}
                                    : sem::ResultAlias{
                                          .kind    = ResultAlias::Kind::Same,
                                          .operand = static_cast<uint8_t>(at - norm.begin())};
        }
        case camel::graph::NodeKind::Oper:
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call:
        case camel::graph::NodeKind::Loop: {
            const ResultAlias result = this->node(graph, value).result;
            if (result.kind == ResultAlias::Kind::Fresh ||
                result.kind == ResultAlias::Kind::Unknown) {
                return result;
            }
            const auto norm = view.inputs(value, camel::graph::PortGroup::Normal);
            if ((result.kind == ResultAlias::Kind::Same ||
                 result.kind == ResultAlias::Kind::View) &&
                result.operand < norm.size()) {
                value = norm[result.operand];
                continue;
            }
            return sem::ResultAlias{.kind = ResultAlias::Kind::Unknown};
        }
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
            return sem::ResultAlias{.kind = ResultAlias::Kind::Unknown};
        }
    }
    return sem::ResultAlias{.kind = ResultAlias::Kind::Unknown};
}

// ---- Regions -----------------------------------------------------------------------------------

/// Whether two accesses' regions may overlap (only meaningful for one resource).
bool regionsOverlap(
    const camel::graph::Graph &graph, gc_node_ref_t a, const NodeAccess &x, gc_node_ref_t b,
    const NodeAccess &y) {
    const auto boundsAt = [&](gc_node_ref_t node,
                              const NodeAccess &access) -> std::optional<RegionBounds> {
        if (access.region.kind != sem::ResourceRegion::Kind::Mapped) {
            return std::nullopt;
        }
        const auto instance = instanceOf(graph.view(), node);
        return instance ? regionBounds(*instance, access.region) : std::nullopt;
    };
    return regionsMayOverlap(boundsAt(a, x), boundsAt(b, y));
}

// ---- Paths -------------------------------------------------------------------------------------

/// Whether `to` reaches `from` backwards through inputs (Norm and With; the three kinds that order
/// -- control, order and sync -- too when asked).
bool reaches(const GCGraph &graph, gc_node_ref_t from, gc_node_ref_t to, bool ctrl) {
    std::vector<bool> seen(graph.nodeCount(), false);
    std::vector<gc_node_ref_t> work{from};
    const auto visitOne = [&](gc_node_ref_t input) {
        if (graph.containsNodeRef(input) && !seen[input]) {
            seen[input] = true;
            work.push_back(input);
        }
    };
    const auto visit = [&](std::span<const gc_node_ref_t> inputs) {
        for (gc_node_ref_t input : inputs) {
            visitOne(input);
        }
    };
    while (!work.empty()) {
        const gc_node_ref_t ref = work.back();
        work.pop_back();
        visit(graph.normInputsOf(ref));
        visit(graph.withInputsOf(ref));
        if (ctrl) {
            // A sync edge carries the order of the statement written directly before it, and an
            // order edge only orders: both say "this runs after that", which is the question here.
            for (const gc_node_ref_t pred :
                 graph.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                visitOne(pred);
            }
            for (const gc_node_ref_t pred :
                 graph.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
                visitOne(pred);
            }
        }
        if (graph.containsNodeRef(to) && seen[to]) {
            return true;
        }
    }
    return false;
}

std::string accessText(const NodeAccess &access) { return toString(access); }

} // namespace

// ---- Public queries
// ------------------------------------------------------------------------------

std::optional<RegionBounds>
regionBounds(const camel::core::sem::IndexedInstance &instance, const sem::ResourceRegion &region) {
    if (region.kind != sem::ResourceRegion::Kind::Mapped) {
        return std::nullopt;
    }
    const std::vector<sem::ExprId> *coords = nullptr;
    switch (region.map) {
    case sem::ResourceRegion::Map::Write:
        if (instance.output.indirect) {
            return std::nullopt;
        }
        coords = &instance.output.coords;
        break;
    case sem::ResourceRegion::Map::Norm:
    case sem::ResourceRegion::Map::With: {
        const auto &accesses =
            region.map == sem::ResourceRegion::Map::Norm ? instance.norm : instance.with;
        if (region.operand >= accesses.size() ||
            accesses[region.operand].kind != sem::AccessKind::Affine) {
            return std::nullopt;
        }
        coords = &accesses[region.operand].coords;
        break;
    }
    }
    const auto extents = instance.extents();
    if (!extents) {
        return std::nullopt;
    }
    RegionBounds bounds;
    if (std::any_of(extents->begin(), extents->end(), [](int64_t e) { return e <= 0; })) {
        bounds.empty = true;
        return bounds;
    }
    const auto params = instance.paramValues();
    for (sem::ExprId coord : *coords) {
        const auto form = instance.exprs.affine(coord, extents->size(), params);
        if (!form) {
            return std::nullopt;
        }
        // An affine form over the box [0, extent): each term is smallest and largest at an end.
        int64_t lo = form->constant, hi = form->constant;
        for (size_t d = 0; d < form->coeffs.size(); ++d) {
            const int64_t last = form->coeffs[d] * ((*extents)[d] - 1);
            lo += std::min<int64_t>(0, last);
            hi += std::max<int64_t>(0, last);
        }
        bounds.axes.emplace_back(lo, hi);
    }
    return bounds;
}

bool regionsMayOverlap(const std::optional<RegionBounds> &a, const std::optional<RegionBounds> &b) {
    if ((a && a->empty) || (b && b->empty)) {
        return false;
    }
    if (!a || !b || a->axes.size() != b->axes.size()) {
        return true;
    }
    for (size_t i = 0; i < a->axes.size(); ++i) {
        if (a->axes[i].second < b->axes[i].first || b->axes[i].second < a->axes[i].first) {
            return false;
        }
    }
    return true;
}

namespace {

/// The name of an ambient resource as the module reading this graph names it. A name with no
/// binding in that module, or an owner that resolves none, stays as the signature or record
/// wrote it.
void resolveAmbientName(const ResourceOwner &owner, sem::Resource &resource) {
    if (owner.ambientName == nullptr || resource.cls != ResourceClass::Ambient) {
        return;
    }
    resource.name = owner.ambientName(resource.name);
}

NodeResources resolveAmbientNames(const ResourceOwner &owner, NodeResources read) {
    for (NodeAccess &access : read.accesses) {
        resolveAmbientName(owner, access.resource);
    }
    for (NodeAccess &access : read.observedReads) {
        resolveAmbientName(owner, access.resource);
    }
    return read;
}

GraphFootprint resolveAmbientNames(const ResourceOwner &owner, GraphFootprint footprint) {
    for (sem::ResourceAccess &access : footprint.accesses) {
        resolveAmbientName(owner, access.resource);
    }
    return footprint;
}

} // namespace

NodeResources
resourcesOf(const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node) {
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    return resolveAmbientNames(owner, resolver.node(graph, node));
}

std::optional<FunctionValueAt> functionValueAt(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node,
    const sem::ResourceBinding &where) {
    if (where.kind != sem::ResourceBinding::Kind::Norm &&
        where.kind != sem::ResourceBinding::Kind::With) {
        return std::nullopt;
    }
    const camel::graph::GraphView &view = graph.view();
    const auto inputs                   = view.inputs(
        node,
        where.kind == sem::ResourceBinding::Kind::Norm ? camel::graph::PortGroup::Normal
                                                       : camel::graph::PortGroup::Context);
    if (size_t(where.index) >= inputs.size()) {
        return std::nullopt;
    }
    const gc_node_ref_t operand  = inputs[size_t(where.index)];
    const core::type::Type *type = view.typeOf(operand);
    if (type == nullptr || type->code() != core::type::TypeCode::Function) {
        return std::nullopt;
    }
    FunctionValueAt out;
    out.function = static_cast<const core::type::FunctionType *>(type);
    out.site = camel::core::functionValueClauseAt(out.function, where.kind, size_t(where.index));
    if (owner.functionTarget) {
        out.body = owner.functionTarget(graph, valueBehindGatesOfView(view, operand));
    }
    return out;
}

GraphFootprint footprintOf(const ResourceOwner &owner, const camel::graph::Graph &graph) {
    FootprintWalk walk(owner);
    return resolveAmbientNames(owner, walk.run(&graph));
}

GraphFootprint footprintOf(const ResourceOwner &owner, const camel::graph::GraphView &view) {
    const camel::graph::Graph *graph = owner.graphOfView ? owner.graphOfView(view) : nullptr;
    if (graph == nullptr) {
        cml::fail_invariant(
            "graph != nullptr",
            "a footprint was asked of a view the owner does not hold.");
    }
    return footprintOf(owner, *graph);
}

namespace {

/// Whether a declared mode covers a mode of the body: the same mode, or one that reads and writes
/// as one access and so covers either half.
bool declaredModeCovers(sem::AccessMode stated, sem::AccessMode wanted) {
    if (stated == wanted) {
        return true;
    }
    return (stated == sem::AccessMode::ReadModifyWrite ||
            stated == sem::AccessMode::AtomicUpdate) &&
           (wanted == sem::AccessMode::Read || wanted == sem::AccessMode::Write);
}

const char *declarationModeName(sem::AccessMode mode) {
    switch (mode) {
    case sem::AccessMode::Read:
        return "read";
    case sem::AccessMode::Write:
        return "write";
    case sem::AccessMode::ReadModifyWrite:
        return "read-modify-write";
    case sem::AccessMode::AtomicUpdate:
        return "atomic-update";
    }
    return "access";
}

} // namespace

std::vector<BeyondDeclaration> effectsBeyondDeclaration(
    const GraphFootprint &body, const core::sem::ResourceSpec &declared,
    std::span<const sem::Resource> bodyAllocations) {
    std::vector<BeyondDeclaration> beyond;
    // A resource the body touches that the declaration does not name at all is the loudest case:
    // the promise says nothing about it, so nothing may touch it.
    for (const sem::ResourceAccess &access : body.accesses) {
        const sem::ResourceAccess *stated = nullptr;
        for (const sem::ResourceAccess &candidate : declared.accesses) {
            if (candidate.resource == access.resource) {
                stated = &candidate;
                break;
            }
        }
        if (stated == nullptr) {
            beyond.push_back(
                {"access",
                 std::format(
                     "touches resource '{}' ({})",
                     access.resource.name,
                     declarationModeName(access.mode))});
            continue;
        }
        if (!declaredModeCovers(stated->mode, access.mode)) {
            beyond.push_back(
                {"access",
                 std::format(
                     "'{}' is touched as {}, and the declaration says {}",
                     access.resource.name,
                     declarationModeName(access.mode),
                     declarationModeName(stated->mode))});
        }
    }
    // What the body makes of its own: the declaration states at most one allocation, and every
    // class the body makes that the declaration does not state is beyond it.
    for (const sem::Resource &made : bodyAllocations) {
        if (declared.allocates && *declared.allocates == made) {
            continue;
        }
        beyond.push_back(
            {"alloc",
             std::format("allocates a resource of class {}", made.name.empty() ? "?" : made.name)});
    }
    // A body that reaches the outside of the program does what an external effect is, and the
    // declaration has to say so.
    if (body.external && !declared.externalEffect) {
        beyond.push_back({"external", "the body is visible outside the program"});
    }
    return beyond;
}

bool bodyWithinDeclaration(
    const GraphFootprint &body, const core::sem::ResourceSpec &declared,
    std::span<const sem::Resource> bodyAllocations) {
    return effectsBeyondDeclaration(body, declared, bodyAllocations).empty();
}

ValueOrigin originOf(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t value) {
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    return resolver.originOf(graph, value);
}

bool mayAlias(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    return resolver.mayAlias(graph, a, b);
}

std::string_view conflictKindName(ConflictKind kind) {
    switch (kind) {
    case ConflictKind::None:
        return "none";
    case ConflictKind::Resource:
        return "resource";
    }
    return "none";
}

namespace {

/// Whether two accesses meet: one resource (by class and name, or through the value that names
/// it), values that may be one object, and places that may overlap. The one identity a conflict and
/// a commutation are both judged on. Two local accesses are two rounds' own fresh values (each
/// round makes its own), so they do not meet; an access to a shared resource (a port, a captured
/// value, a carried state) meets the same access of another round.
bool accessesMeet(
    const Resolver &resolver, const camel::graph::Graph &graph, gc_node_ref_t xNode,
    const NodeAccess &x, bool xLocal, gc_node_ref_t yNode, const NodeAccess &y, bool yLocal) {
    if (xLocal && yLocal) {
        return false;
    }
    if (!compatible(x.resource, y.resource)) {
        return false;
    }
    // An ambient resource is named by its name only, which compatible() compared; a resource named
    // by a value meets it only when one of the two is of unknown class. A variable is a name for
    // values: two accesses of it meet only on one value. What orders the uses of different values
    // is the data between them, not a resource.
    if (x.resource.cls == ResourceClass::Variable && y.resource.cls == ResourceClass::Variable &&
        !x.anyValue && !y.anyValue && x.value != y.value) {
        return false;
    }
    const bool ambientX = x.resource.cls == ResourceClass::Ambient;
    const bool ambientY = y.resource.cls == ResourceClass::Ambient;
    if (!ambientX && !ambientY && !x.anyValue && !y.anyValue &&
        !resolver.mayAlias(graph, x.value, y.value)) {
        return false;
    }
    return regionsOverlap(graph, xNode, x, yNode, y);
}

/// The conflict of two nodes, resolved with one resolver (the public query makes one). A conflict
/// is decided by resource: the pair is the accesses', and the two nodes must then run in the order
/// the program gives them. Two effects outside the program that name different resources are not a
/// pair at all (design principles 3.3, F9); an effect that names none is the global resource and is
/// an access of unknown class (Resolver::node), so it meets every effect through the same loop.
ResourceConflict conflictOf(
    const Resolver &resolver, const GCGraph &graph, gc_node_ref_t a, const NodeResources &ra,
    gc_node_ref_t b, const NodeResources &rb) {
    ResourceConflict conflict;
    if (a == b) {
        return conflict;
    }
    for (size_t i = 0; i < ra.accesses.size(); ++i) {
        for (size_t j = 0; j < rb.accesses.size(); ++j) {
            const NodeAccess &x = ra.accesses[i];
            const NodeAccess &y = rb.accesses[j];
            if (!sem::writes(x.mode) && !sem::writes(y.mode)) {
                continue;
            }
            if (!accessesMeet(resolver, graph, a, x, false, b, y, false)) {
                continue;
            }
            conflict.kind    = ConflictKind::Resource;
            conflict.accessA = i;
            conflict.accessB = j;
            conflict.why     = accessText(x) + " / " + accessText(y);
            return conflict;
        }
    }
    return conflict;
}

/// conflictOf resolved for the two nodes: the reading most callers want.
ResourceConflict
conflictWith(const Resolver &resolver, const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    return conflictOf(resolver, graph, a, resolver.node(graph, a), b, resolver.node(graph, b));
}

} // namespace

ResourceConflict resourceConflict(
    const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    return conflictWith(resolver, graph, a, b);
}

namespace {

/// The nodes `graph` holds inside any of `regions`, with everything in the regions under them: a
/// node belongs to a region when that region is on the chain from its innermost region to the body.
std::vector<gc_node_ref_t>
nodesOfRegions(const camel::graph::Graph &graph, std::span<const camel::graph::RegionId> regions) {
    std::vector<gc_node_ref_t> nodes;
    if (regions.empty()) {
        return nodes;
    }
    const camel::graph::GraphView &view = graph.view();
    for (gc_node_ref_t ref = 0; ref < view.nodeSlotCount(); ++ref) {
        if (!view.contains(ref)) {
            continue;
        }
        for (uint32_t r = view.regionOf(ref); r != 0 && r != camel::graph::kNoRegion;) {
            if (std::find(regions.begin(), regions.end(), r) != regions.end()) {
                nodes.push_back(ref);
                break;
            }
            if (r >= view.regionCount()) {
                break;
            }
            const uint32_t parent = view.region(r).parent;
            if (parent == camel::graph::kNoRegion) {
                break;
            }
            r = parent;
        }
    }
    return nodes;
}

} // namespace

std::vector<gc_node_ref_t>
regionNodes(const camel::graph::Graph &graph, camel::graph::RegionId region) {
    const camel::graph::RegionId one[] = {region};
    return nodesOfRegions(graph, std::span<const camel::graph::RegionId>(one, 1));
}

std::vector<gc_node_ref_t> roundNodes(const camel::graph::Graph &graph, gc_node_ref_t roundOwner) {
    const std::vector<camel::graph::RegionId> owned = graph.view().regionsOwnedBy(roundOwner);
    return nodesOfRegions(graph, owned);
}

/// The footprint of a set of nodes: each node's accesses through the resolver, with the accesses
/// that name the set's own fresh values marked local. One node repeated in `nodes` is counted once.
RegionFootprint footprintOfNodes(
    const ResourceOwner &owner, const camel::graph::Graph &graph,
    std::span<const gc_node_ref_t> nodes) {
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    RegionFootprint footprint;
    std::vector<gc_node_ref_t> seen;
    seen.reserve(nodes.size());
    for (const gc_node_ref_t ref : nodes) {
        if (ref == kInvalidNodeRef || !graph.view().contains(ref)) {
            continue;
        }
        if (std::find(seen.begin(), seen.end(), ref) != seen.end()) {
            continue;
        }
        seen.push_back(ref);
        const NodeResources resources = resolver.node(graph, ref);
        footprint.external            = footprint.external || resources.external;
        footprint.declared            = footprint.declared && resources.declared;
        if (resources.unknownAll || !resources.declared) {
            footprint.unknown = true;
        }
        for (const NodeAccess &access : resources.accesses) {
            FootprintAccess carried{access, ref, false};
            if (sem::writes(access.mode)) {
                footprint.writes = true;
            }
            if (access.anyValue || access.global || access.resource.cls == ResourceClass::Unknown) {
                footprint.unknown = true;
            } else if (
                access.value != kInvalidNodeRef && access.resource.cls != ResourceClass::Ambient) {
                // A fresh value made by a node of the set is the round's own: each round that
                // runs the set makes its own copy, so two accesses to it do not meet across
                // rounds. A value the set receives (a port, a captured value) is shared.
                const ValueOrigin origin = resolver.originOf(graph, access.value);
                carried.local = origin.kind == ValueOrigin::Kind::Fresh &&
                                origin.node != kInvalidNodeRef &&
                                std::find(seen.begin(), seen.end(), origin.node) != seen.end();
            }
            footprint.accesses.push_back(std::move(carried));
        }
    }
    return footprint;
}

RegionFootprint footprintOfRegion(
    const ResourceOwner &owner, const camel::graph::Graph &graph, camel::graph::RegionId region) {
    const std::vector<gc_node_ref_t> nodes = regionNodes(graph, region);
    return footprintOfNodes(owner, graph, nodes);
}

RegionFootprint
footprintOfNode(const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node) {
    const camel::graph::GraphView &view = graph.view();
    const std::optional<camel::graph::NodeKind> kind =
        node != kInvalidNodeRef ? view.kindOfNode(node) : std::nullopt;
    if (kind && (*kind == camel::graph::NodeKind::Loop || *kind == camel::graph::NodeKind::Each)) {
        const std::vector<gc_node_ref_t> nodes = roundNodes(graph, node);
        return footprintOfNodes(owner, graph, nodes);
    }
    const gc_node_ref_t one[] = {node};
    return footprintOfNodes(owner, graph, std::span<const gc_node_ref_t>(one, 1));
}

bool footprintsCommute(
    const ResourceOwner &owner, const camel::graph::Graph &graph, const RegionFootprint &a,
    const RegionFootprint &b) {
    if (a.unknown || b.unknown) {
        return false;
    }
    Resolver resolver(owner, [&owner](const camel::graph::Graph *callee) {
        return footprintOf(owner, *callee);
    });
    for (const FootprintAccess &x : a.accesses) {
        for (const FootprintAccess &y : b.accesses) {
            if (!accessesMeet(
                    resolver,
                    graph,
                    x.node,
                    x.access,
                    x.local,
                    y.node,
                    y.access,
                    y.local)) {
                continue;
            }
            if (sem::accessesConflict(
                    x.access.modifiers,
                    x.access.mode,
                    y.access.modifiers,
                    y.access.mode)) {
                return false;
            }
        }
    }
    return true;
}

bool nodeCommutesWithItself(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node) {
    const RegionFootprint footprint = footprintOfNode(owner, graph, node);
    return footprintsCommute(owner, graph, footprint, footprint);
}

bool readsWaitOnWrite(const NodeResources &earlier, const NodeResources &later) {
    bool waits = false;
    for (const NodeAccess &done : earlier.accesses) {
        // Only a write leaves a state a later node can wait on: a read leaves nothing to wait on.
        if (done.mode == sem::AccessMode::Read) {
            continue;
        }
        // The class top is every resource: `*` (`global`), and a class the reading could not name
        // at all (`Unknown`). A class-any access of any other class is only "any one of this
        // class": it writes that class and no other (effect-facts.cn.md 1).
        const bool doneAny =
            done.anyValue || done.global || done.resource.cls == ResourceClass::Unknown;
        const bool writesEverything = done.global || done.resource.cls == ResourceClass::Unknown;
        for (const NodeAccess &access : later.accesses) {
            // A later write that does not read the resource is the chain's next statement writing
            // it, not a read waiting on this write (the pair keeps its order edge). A
            // read-modify-write or an atomic update reads the state it replaces, so it waits as a
            // read does. A node that reads one resource and writes another waits on the read's
            // write all the same: that pair is a sync edge beside the chain link, and the write
            // pair beside it is not this question.
            if (access.mode == sem::AccessMode::Write) {
                continue;
            }
            const bool readsEverything =
                access.global || access.resource.cls == ResourceClass::Unknown;
            const bool accessAny =
                access.anyValue || access.global || access.resource.cls == ResourceClass::Unknown;
            if (!writesEverything && !readsEverything) {
                // A read of any one class waits on a write of that class; a write of any one class
                // reaches a read of that class; two named resources must be the same one (and for
                // a cell or object, the same value).
                if (done.resource.cls != access.resource.cls) {
                    continue;
                }
                if (!doneAny && !accessAny) {
                    // Two handles are named by the declaration a call site happened to spell, not
                    // by the box: the same box can be named by a generic `T&` formal at one call
                    // and by a named reference at another. The builder orders a handle access by
                    // the handle value the call hands over, so the sync edge already came from
                    // that reading and a differing declaration name does not make it something
                    // other than the read's wait. An ambient resource is its name alone; any
                    // other named resource also keeps its value.
                    const bool handle = done.resource.cls == sem::ResourceClass::Handle;
                    if (!(done.resource == access.resource) && !handle) {
                        continue;
                    }
                    if (done.resource.cls != sem::ResourceClass::Ambient && !handle &&
                        done.value != access.value) {
                        continue;
                    }
                }
            }
            waits = true;
        }
    }
    return waits;
}

namespace {

/// The accesses a node stands for in the block it sits in: its own, and, for a node that owns
/// regions, those of the nodes that sit in them, and of the regions those nodes own, on down. A
/// region's effects are represented in the block the region sits in by its owner
/// (docs/design/evaluation/resources.cn.md 7), which is where the builder records a read's wait
/// from that block's writes; this is the standing `orderStandsOf` walks for the order pairs: a
/// node stands on its region's owner in the region around it, and on that owner's owner in the
/// block around that, on down.
NodeResources standingResourcesOf(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t node) {
    const camel::graph::GraphView &view = graph.view();
    if (!view.contains(node) || view.regionsOwnedBy(node).empty()) {
        return resourcesOf(owner, graph, node);
    }
    NodeResources out;
    out.accesses = resourcesOf(owner, graph, node).accesses;
    for (uint32_t region = 0; region < view.regionCount(); ++region) {
        // The regions whose chain of enclosing regions holds one owned by `node` are the ones
        // whose nodes stand on it: a region's effects are its owner's in the block around it.
        bool stands = false;
        uint32_t at = region;
        for (uint32_t steps = 0; steps <= view.regionCount(); ++steps) {
            const camel::graph::RegionRecord one = view.region(at);
            if (one.owner == node) {
                stands = true;
                break;
            }
            if (one.parent == camel::graph::kNoRegion || one.parent == at) {
                break;
            }
            at = one.parent;
        }
        if (!stands) {
            continue;
        }
        for (camel::graph::NodeRef inner : view.regionNodes(region)) {
            if (inner == node) {
                continue;
            }
            for (const NodeAccess &access : resourcesOf(owner, graph, inner).accesses) {
                out.accesses.push_back(access);
            }
        }
    }
    return out;
}

} // namespace

/// The regions' answer to whether a sync edge is an inlined body's wait on the statement before the
/// call (`draft.h` writes what it is): the splice writes that wait for every node the body's own
/// sync waits do not carry to the statement before the call (`addSpliceOrderEdges`), so a fault in
/// that statement still stops the body's effects; the body's other effects follow the body's own
/// chain, so the edge is beside the block's chain and not a link of it, as a read's wait is. One
/// implementation, `camel::facts::inlinedBodyWait`: the checker, the branch fold,
/// `readsWaitOnWrite` and the chain's place reading ask that one, so what it starts at is not read
/// twice.
bool inlinedEffectWait(const camel::graph::Graph &graph, gc_node_ref_t pred, gc_node_ref_t user) {
    return camel::facts::inlinedBodyWait(graph.view(), pred, user);
}

namespace {

/// What one node of a front-end draft may read and write, judged from the operator table alone: the
/// draft has no program yet and the callers of a direct call cannot be followed. A node the table
/// cannot place may read and write anything.
struct CoarseAccesses {
    std::vector<std::pair<sem::ResourceClass, std::string>> reads;
    std::vector<std::pair<sem::ResourceClass, std::string>> writes;
    bool anyRead  = false;
    bool anyWrite = false;
};

CoarseAccesses coarseAccessesOf(const GraphDraft &draft, gc_node_ref_t id) {
    CoarseAccesses out;
    if (camel::graph::storedKindOf(draft.view().kindOf(id)) != GCNodeKind::Oper) {
        // A call, a branch, a loop, a gate: what it runs is not in the table here.
        out.anyRead = out.anyWrite = true;
        return out;
    }
    const camel::core::OperId oper = draft.view().operatorOf(id);
    const auto *semantics          = camel::core::OperatorTable::instance().semantics(oper);
    if (oper == camel::core::kNoOper || semantics == nullptr || !semantics->resources ||
        !semantics->resources->functionSlots.empty() ||
        (semantics->resources->externalEffect && semantics->resources->accesses.empty())) {
        out.anyRead = out.anyWrite = true;
        return out;
    }
    for (const sem::ResourceAccess &access : semantics->resources->accesses) {
        if (access.resource.cls == sem::ResourceClass::Unknown) {
            out.anyRead = out.anyWrite = true;
            return out;
        }
        if (sem::writes(access.mode)) {
            out.writes.emplace_back(access.resource.cls, access.resource.name);
        }
        if (access.mode != sem::AccessMode::Write) {
            out.reads.emplace_back(access.resource.cls, access.resource.name);
        }
    }
    return out;
}

/// The conservative answer for a draft with no program: a node that may write and a node that may
/// read are taken to wait, which only lets an edge through; the commit's check reads the graph
/// through its program and answers there.
bool coarseReadsWaitOnWrite(const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user) {
    const CoarseAccesses earlier = coarseAccessesOf(draft, pred);
    const CoarseAccesses later   = coarseAccessesOf(draft, user);
    if (!later.anyRead && later.reads.empty()) {
        return false; // the later node writes only: the next statement, not a read
    }
    if (earlier.anyWrite && (later.anyRead || !later.reads.empty())) {
        return true;
    }
    if (later.anyRead && (earlier.anyWrite || !earlier.writes.empty())) {
        return true;
    }
    for (const auto &[writtenClass, writtenName] : earlier.writes) {
        for (const auto &[readClass, readName] : later.reads) {
            if (writtenClass == readClass && writtenName == readName) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

SyncWaitKind syncWaitOf(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t earlier,
    gc_node_ref_t later) {
    // An effect of an inlined body waiting on the statement written before the call is a wait
    // beside the chain: the regions say so, and no resource of the two names it.
    if (inlinedEffectWait(graph, earlier, later)) {
        return SyncWaitKind::InlinedBody;
    }
    const camel::graph::GraphView &view = graph.view();
    const bool readOnWrite =
        view.regionsOwnedBy(earlier).empty() && view.regionsOwnedBy(later).empty()
            ? readsWaitOnWrite(resourcesOf(owner, graph, earlier), resourcesOf(owner, graph, later))
            : readsWaitOnWrite(
                  standingResourcesOf(owner, graph, earlier),
                  standingResourcesOf(owner, graph, later));
    return readOnWrite ? SyncWaitKind::ReadOnWrite : SyncWaitKind::None;
}

bool readsWaitOnWrite(
    const ResourceOwner &owner, const camel::graph::Graph &graph, gc_node_ref_t earlier,
    gc_node_ref_t later) {
    return syncWaitOf(owner, graph, earlier, later) != SyncWaitKind::None;
}

SyncWaitKind syncWaitOf(const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user) {
    if (!draft.alive(pred) || !draft.alive(user) || pred == user) {
        return SyncWaitKind::None;
    }
    if (const Program *program = draft.program(); program != nullptr) {
        const ResourceOwner owner = frozenResourceOwner(*program);
        return syncWaitOf(owner, draft, pred, user);
    }
    // A draft the front end is still building: the operator table's records are the reading, and
    // the inlined body's wait is the regions', which the draft already has.
    if (inlinedEffectWait(draft, pred, user)) {
        return SyncWaitKind::InlinedBody;
    }
    return coarseReadsWaitOnWrite(draft, pred, user) ? SyncWaitKind::ReadOnWrite
                                                     : SyncWaitKind::None;
}

bool readsWaitOnWrite(const GraphDraft &draft, gc_node_ref_t pred, gc_node_ref_t user) {
    return syncWaitOf(draft, pred, user) != SyncWaitKind::None;
}

bool dependsOn(const GCGraph &graph, gc_node_ref_t later, gc_node_ref_t earlier) {
    return later != earlier && reaches(graph, later, earlier, false);
}

bool orderedBefore(const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    return a != b && reaches(graph, b, a, true);
}

// ---- Text --------------------------------------------------------------------------------------

std::string toString(const NodeAccess &access) {
    std::string out = std::format(
        "{} {}",
        sem::accessModeName(access.mode),
        sem::resourceClassName(access.resource.cls));
    if (!access.resource.name.empty()) {
        out += " " + access.resource.name;
    }
    if (access.anyValue) {
        out += " (any)";
    } else if (access.value != kInvalidNodeRef) {
        out += std::format(" (node {})", access.value);
    }
    if (access.region.kind == sem::ResourceRegion::Kind::Mapped) {
        switch (access.region.map) {
        case sem::ResourceRegion::Map::Norm:
            out += std::format(" region of norm {}", access.region.operand);
            break;
        case sem::ResourceRegion::Map::With:
            out += std::format(" region of with {}", access.region.operand);
            break;
        case sem::ResourceRegion::Map::Write:
            out += " region of the write";
            break;
        }
    }
    return out;
}

std::string toString(const NodeResources &r) {
    if (r.none()) {
        return "none";
    }
    std::string out;
    const auto part = [&](const std::string &text) { out += (out.empty() ? "" : "; ") + text; };
    for (const NodeAccess &access : r.accesses) {
        part(toString(access));
    }
    if (r.result.kind != ResultAlias::Kind::Fresh) {
        std::string result = std::format("result {}", sem::resultAliasName(r.result.kind));
        if (r.result.operand != 0xFF) {
            result += std::format(" {}", r.result.operand);
        }
        part(result);
    }
    if (r.allocates) {
        std::string allocates =
            std::format("allocates {}", sem::resourceClassName(r.allocates->cls));
        if (!r.allocates->name.empty()) {
            allocates += " " + r.allocates->name;
        }
        part(allocates);
    }
    if (r.external) {
        part("external");
    }
    if (!r.declared) {
        part("conservative");
    }
    return out;
}

std::string toString(const GraphFootprint &fp) {
    std::string out;
    const auto part = [&](const std::string &text) { out += (out.empty() ? "" : "; ") + text; };
    for (const sem::ResourceAccess &access : fp.accesses) {
        part(sem::toString(access));
    }
    for (const sem::AnyUse &use : fp.anyOf) {
        part(
            std::format(
                "{} {} (any)",
                sem::accessModeName(use.mode),
                sem::resourceClassName(use.cls)));
    }
    if (fp.anyResource.has_value()) {
        part(std::string(sem::writes(*fp.anyResource) ? "write" : "read") + " * (any resource)");
    }
    if (fp.result.kind != ResultAlias::Kind::Unknown) {
        std::string result = std::format("result {}", sem::resultAliasName(fp.result.kind));
        if (fp.result.operand != 0xFF) {
            result += std::format(" {}", fp.result.operand);
        }
        part(result);
    }
    if (fp.external) {
        part("external");
    }
    if (!fp.declared) {
        part("conservative");
    }
    return out.empty() ? "none" : out;
}

// ---- Effect containment (analysis 4.1, the second half of the query section above) --------------

namespace {

/// The footprint as a signature, so that `covers` can answer whether a declaration covers it: the
/// same mapping the resolver uses to read a declared clause back onto a call site's operands, run
/// the other way. `withCount` is the callee's, so that a With binding keeps its own numbering.
sem::ResourceSignature signatureOfFootprint(const GraphFootprint &footprint, size_t withCount) {
    sem::ResourceSignature signature;
    signature.mode        = sem::ResourceSignature::Mode::Concrete;
    signature.anyOf       = footprint.anyOf;
    signature.anyResource = footprint.anyResource;
    signature.external    = footprint.external;
    for (const sem::ResourceAccess &access : footprint.accesses) {
        if (access.resource.cls == ResourceClass::Ambient ||
            access.binding.kind == sem::ResourceBinding::Kind::Ambient) {
            const auto same = std::find_if(
                signature.ambient.begin(),
                signature.ambient.end(),
                [&](const sem::ResourceSignature::AmbientUse &other) {
                    return other.name == access.resource.name;
                });
            if (same == signature.ambient.end()) {
                sem::ResourceSignature::AmbientUse use{
                    .name      = access.resource.name,
                    .mode      = access.mode,
                    .modifiers = access.modifiers};
                signature.ambient.push_back(use);
            } else {
                same->mode      = sem::uniteAccess(same->mode, access.mode);
                same->modifiers = sem::uniteModifiers(same->modifiers, access.modifiers);
            }
            continue;
        }
        if (access.binding.kind == sem::ResourceBinding::Kind::Capture) {
            // A capture: the position in the closure is all a declaration can name.
            if (std::find(
                    signature.captures.begin(),
                    signature.captures.end(),
                    access.binding.index) == signature.captures.end()) {
                signature.captures.push_back(access.binding.index);
            }
            continue;
        }
        // A With parameter keeps its own numbering; an ordinary one follows the with parameters.
        const size_t index = access.binding.kind == sem::ResourceBinding::Kind::With
                                 ? size_t(access.binding.index)
                                 : withCount + access.binding.index;
        const sem::ResourceSignature::ParamUse use{
            .index = static_cast<uint8_t>(index),
            .cls   = access.resource.cls,
            .name  = access.resource.name,
            .mode  = access.mode,
        };
        const auto same = std::find_if(
            signature.params.begin(),
            signature.params.end(),
            [&](const sem::ResourceSignature::ParamUse &other) {
                // One parameter can carry more than one resource (the place a `var` parameter names
                // and what its cell holds); two accesses to the same one are one use, and the wider
                // mode is what it promises.
                return other.index == use.index && other.cls == use.cls && other.name == use.name;
            });
        if (same == signature.params.end()) {
            signature.params.push_back(use);
        } else {
            same->mode = sem::uniteAccess(same->mode, use.mode);
        }
    }
    // The ambient list is in name order: the order of a signature's ambient entries is part of the
    // type's identity (`resource_semantics.cpp`, `both` and `widened` keep the same one), and the
    // walk meets the accesses in node order, so the list is sorted here too. A signature taken
    // from the walk is then the same signature the clauses it is compared with are written in.
    std::sort(signature.ambient.begin(), signature.ambient.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    std::sort(signature.params.begin(), signature.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    return signature;
}

template <typename Access> std::string accessUseText(const Access &access) {
    const std::string name = !access.resource.name.empty()
                                 ? sem::resourceDisplayName(access.resource.name)
                                 : std::string(sem::resourceClassName(access.resource.cls));
    return std::format("{} {}", sem::writes(access.mode) ? "write" : "read", name);
}

/// What a footprint does beyond a declaration, and whether any of it is a reading the analysis
/// cannot name: the accesses the declaration does not cover, one line each, and the one flag both
/// callers need to answer with a diagnostic that names a node (`unnamed`).
struct BeyondCoverage {
    std::vector<std::string> beyond;
    /// A reading of unknown class the declaration does not promise: refused rather than counted,
    /// and the one line of `beyond` a node has to be found for.
    bool unnamed = false;
};

/// The accesses of `footprint` that `declared` does not cover, each judged by `covers` alone: one
/// access is beyond the declaration when a source that is that access by itself is not covered.
///
/// A reading of unknown class is judged like any other and refused when the clause does not
/// promise it: a clause that cannot name what the body reaches proves nothing about it, and a body
/// that may reach past its own promise is what the check is for. A declaration that does
/// promise it (`any unknown`, which a widened signature can carry) still covers it: the refusal is
/// the clause's answer applied to the reading, not an unconditional one.
///
/// Two readings stay counted and passed, for their own reasons: a cell of a variable (mutability
/// is declared where the variable is, docs/design/evaluation/state.cn.md 1), and a class the
/// footprint names but a clause cannot spell (`any object`, `any handle`: the analysis knows the
/// class, and design principles 3.3 models "may reach any one of them" deliberately -- refusing
/// those is an item of its own).
BeyondCoverage beyondCoverage(
    const sem::ResourceSignature &declared, const GraphFootprint &footprint, size_t withCount,
    EffectContainmentReport *report, const GraphFootprint *tally = nullptr) {
    BeyondCoverage answer;
    std::vector<std::string> &beyond = answer.beyond;
    // The classes the footprint cannot name, counted one by one: a count that grows is how a
    // checker that stops looking is made to say so, and the unknown one now also refuses. The
    // tally is the whole reading even when the comparison is the body's own part.
    if (report != nullptr) {
        for (const sem::AnyUse &use : tally != nullptr ? tally->anyOf : footprint.anyOf) {
            switch (use.cls) {
            case ResourceClass::Unknown:
                ++report->anyUnknown;
                break;
            case ResourceClass::Object:
                ++report->anyObject;
                break;
            case ResourceClass::Handle:
                ++report->anyHandle;
                break;
            case ResourceClass::Variable:
                ++report->variableCell;
                break;
            default:
                ++report->other;
                break;
            }
        }
    }
    for (const sem::AnyUse &use : footprint.anyOf) {
        if (use.cls != ResourceClass::Unknown) {
            continue; // a class the analysis can name is the reading design 3.3 keeps conservative
        }
        GraphFootprint single;
        single.anyOf.push_back(use);
        if (!sem::covers(declared, signatureOfFootprint(single, withCount))) {
            answer.unnamed = true;
            beyond.push_back(std::format("any {}", sem::resourceClassName(use.cls)));
        }
    }
    for (const sem::ResourceAccess &access : footprint.accesses) {
        // A cell of a variable is not in a `uses` clause (docs/design/evaluation/state.cn.md 1:
        // mutability is declared where the variable is), so it is counted and passed.
        if (access.resource.cls == ResourceClass::Variable) {
            if (report != nullptr) {
                ++report->variableCell;
            }
            continue;
        }
        // A handle a body reaches without taking it as a parameter -- one it captured from the
        // block around it, as the body of an inner `view` captures the root of the outer one -- is
        // named where it is made, not in a `uses` clause: the clause names resources by parameter.
        // It is counted with the other handles the analysis knows by class and passed.
        if (access.resource.cls == ResourceClass::Handle) {
            if (report != nullptr) {
                ++report->anyHandle;
            }
            continue;
        }
        const bool unnamed = access.resource.cls == ResourceClass::Unknown;
        if (unnamed && report != nullptr) {
            ++report->anyUnknown;
        }
        GraphFootprint single;
        single.accesses.push_back(access);
        if (!sem::covers(declared, signatureOfFootprint(single, withCount))) {
            answer.unnamed = answer.unnamed || unnamed;
            beyond.push_back(accessUseText(access));
        }
    }
    // An effect outside the program that names no resource: a concrete reading only, because an
    // undeclared operator's "may have an external effect" is a possibility, not a fact.
    //
    // What a `pure` promise forbids is the write, not the read (design principles 3.3: what a call
    // reads is a dependency, and `covers` answers a pure promise with "no write" alone), so an
    // effect outside the program that only reads -- `fs::exists` reaching `fs` -- keeps it, and the
    // promise that a footprint is not covered by `covers` is what this line adds.
    if (footprint.declared && footprint.external && !declared.external &&
        !sem::covers(declared, signatureOfFootprint(footprint, withCount))) {
        beyond.push_back("an effect outside the program");
    }
    std::sort(beyond.begin(), beyond.end());
    beyond.erase(std::unique(beyond.begin(), beyond.end()), beyond.end());
    return answer;
}

/// The footprint a declaration is compared against. A body whose own type leaves a callable
/// parameter open reaches what the caller's value reaches: that part is the caller's count, and
/// the clause the body is compared with promises nothing about it -- the same part the front
/// end's declaration check reads (`bodyOwnSignature`, builder_resources.cpp). A body with no open
/// callable parameter is compared whole: its callbacks are the declaration's own.
GraphFootprint
ownPartForDeclaration(const camel::graph::Graph &graph, const GraphFootprint &footprint) {
    const camel::core::type::FunctionType *type = graph.view().funcType();
    if (type == nullptr || !camel::core::type::hasOpenResourceParameter(type)) {
        return footprint;
    }
    GraphFootprint own = footprint;
    own.anyOf          = footprint.ownAnyOf;
    own.external       = footprint.ownExternal;
    return own;
}

/// Why the analysis cannot name what `ref` reaches, in one clause: a refusal names the node, and
/// this is the half that says why the resource is not one a `uses` clause can state.
std::string unnamedReasonOf(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return "the node cannot be read";
    }
    if (graph.view().kindOf(ref) == camel::graph::NodeKind::Oper) {
        const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
        if (body == nullptr) {
            return "its operator declares nothing, so what it reaches is read conservatively";
        }
        if (core::OperatorTable::instance().semantics(body->oper) == nullptr) {
            return std::format(
                "'{}' declares no resources, so every resource its operands may name is read "
                "conservatively: the operator's declaration is where one would be named",
                body->uri());
        }
        return "its declaration names no resource the analysis can read";
    }
    const camel::graph::NodeKind kind = graph.view().kindOf(ref);
    if (kind == camel::graph::NodeKind::Func || kind == camel::graph::NodeKind::Call) {
        // A node keeps what it runs in the place its kind keeps it, and the two places are not the
        // same: a call site runs the function value in `with` 0, while a function node runs the
        // body its payload names -- its `with` inputs are the parameters and the captures the
        // defunctionalized form moved to the tail, so no function value is among them. Asking a
        // function node for `with` 0 answers a value that never was a function, and the reading
        // then says the graph has no function type where the fault is the question.
        // `declaredClauseAt` reads the same two places.
        const auto *callee =
            owner.callee ? dynamic_cast<const GCGraph *>(owner.callee(graph, ref)) : nullptr;
        const core::type::FunctionType *type = nullptr;
        if (kind == camel::graph::NodeKind::Func) {
            if (callee == nullptr || callee->funcType() == nullptr) {
                return "the body it runs is not one the graph names, so nothing says what it "
                       "reaches";
            }
            type = callee->funcType();
        } else {
            const auto with = graph.withInputsOf(ref);
            type = with.empty() ? nullptr
                                : functionTypeOfValue(graph, valueBehindGates(graph, with[0]));
            if (type == nullptr) {
                return "the function value it runs has no function type, so no clause says what it "
                       "reaches";
            }
        }
        const sem::ResourceSignature &clause = type->resources();
        if (clause.mode == sem::ResourceSignature::Mode::Generic) {
            return "the function value it runs publishes no resource clause (its type promises "
                   "nothing), so nothing says what it reaches";
        }
        if (callee == nullptr) {
            return "the body behind the function value it runs is not one the graph names, so "
                   "nothing says what it reaches";
        }
        return std::format(
            "the body of '{}' it runs reaches a resource no clause there names, and this call "
            "carries that reading up with it",
            callee->name());
    }
    return "the analysis cannot name the resource it reaches";
}

/// Where the analysis first fails to name what a body reaches: the node, and why.
struct UnnamedReading {
    gc_node_ref_t node = kInvalidNodeRef;
    std::string why;
};

/// The first node of `graph` (by node order) whose own accesses reach a resource of unknown class,
/// with the reason -- the node a refusal names. Its own walk, because the two readers that ask
/// (the call site and the commit) hold their footprints differently; the fixpoint is cached, so a
/// second walk of a graph already measured costs one lookup.
std::optional<UnnamedReading>
firstUnnamedReading(const ResourceOwner &owner, const GCGraph &graph) {
    FootprintWalk walk(owner);
    Resolver resolver(owner, [&walk](const camel::graph::Graph *callee) {
        return walk.run(callee);
    });
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.node(ref) == nullptr) {
            continue;
        }
        const NodeResources resources = resolver.node(graph, ref);
        const bool reaches            = std::any_of(
            resources.accesses.begin(),
            resources.accesses.end(),
            [](const NodeAccess &access) { return access.resource.cls == ResourceClass::Unknown; });
        if (reaches) {
            return UnnamedReading{.node = ref, .why = unnamedReasonOf(owner, graph, ref)};
        }
    }
    return std::nullopt;
}

/// The declared clause of a call site and the graph it runs, or nullopt when the site declares
/// nothing to compare (`nullptr` out-params) -- a call through a value the graph does not resolve.
struct CallSite {
    const sem::ResourceSignature *declared = nullptr;
    const GCGraph *callee                  = nullptr;
    size_t withCount                       = 0;
};

CallSite declaredClauseAt(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t ref) {
    CallSite site;
    const camel::graph::NodeKind kind = graph.view().kindOf(ref);
    if (kind == camel::graph::NodeKind::Func) {
        site.callee =
            owner.callee ? dynamic_cast<const GCGraph *>(owner.callee(graph, ref)) : nullptr;
        if (site.callee == nullptr || site.callee->funcType() == nullptr) {
            return {};
        }
        site.declared  = &site.callee->funcType()->resources();
        site.withCount = site.callee->funcType()->withTypesCount();
        return site;
    }
    // A call: the type of the function value in `with` 0 is what the call site declares.
    const auto with = graph.withInputsOf(ref);
    if (with.empty()) {
        return {};
    }
    const gc_node_ref_t value = valueBehindGates(graph, with[0]);
    const auto *type          = functionTypeOfValue(graph, value);
    if (type == nullptr) {
        return {};
    }
    // A call site whose value type writes no clause is *judged*, not declined: "no promise, no
    // breach" is a different sentence from "a reading the checker could not name", and the two must
    // not collapse into one branch (`commit_checks.a_type_that_promises_nothing` pins the counts
    // apart). So this site hands the clause on as it is and `beyondCoverage` is what answers -- the
    // shared `functionValueClause` could only turn a `Generic` type into "declined" here, which is
    // the answer `Resolver::call` needs and this check must not give.
    site.declared  = &type->resources();
    site.withCount = type->withTypesCount();
    // The body behind it, when the value names a function statically: without it there is no
    // footprint to compare, and the type promises nothing it is known to break.
    if (const ::Function *fn = staticFunctionOf(graph, value)) {
        site.callee = fn->graph();
    }
    return site;
}

} // namespace

std::optional<EffectContainment> effectContainmentViolation(
    const ResourceOwner &owner, const GCGraph &graph, EffectContainmentReport *report) {
    for (gc_cnt_t i = 0; i < graph.nodeCount(); ++i) {
        const gc_node_ref_t ref = static_cast<gc_node_ref_t>(i);
        const GCNode *node      = graph.node(ref);
        if (node == nullptr) {
            continue;
        }
        if (graph.view().kindOf(ref) != camel::graph::NodeKind::Func &&
            graph.view().kindOf(ref) != camel::graph::NodeKind::Call) {
            continue;
        }
        const CallSite site = declaredClauseAt(owner, graph, ref);
        if (site.declared == nullptr || site.callee == nullptr) {
            if (report != nullptr) {
                ++report->unresolved;
            }
            continue;
        }
        if (report != nullptr) {
            ++report->checked;
        }
        if (site.declared->mode != sem::ResourceSignature::Mode::Concrete) {
            continue; // a type that promises nothing covers everything (sem::covers)
        }
        const GraphFootprint footprint = footprintOf(owner, *site.callee);
        // The counts are of the whole reading; what the declaration is asked to cover is the
        // body's own part when its type leaves a callable parameter open (`ownPartForDeclaration`).
        const BeyondCoverage coverage = beyondCoverage(
            *site.declared,
            ownPartForDeclaration(*site.callee, footprint),
            site.withCount,
            report,
            &footprint);
        if (coverage.beyond.empty()) {
            continue;
        }
        EffectContainment violation{
            .call     = ref,
            .declared = sem::toString(*site.declared),
            .beyond   = coverage.beyond,
        };
        // A reading of unknown class is refused rather than counted, and the refusal names the
        // node of the body that makes it -- the call site above says which promise is broken, not
        // where. `firstUnnamedReading` answers `nullopt` only when the unknown came from nowhere
        // this body holds, which cannot happen (a callee's `anyOf` is carried on the node that
        // runs it); a refusal without the node would still be a refusal, so it is kept.
        if (coverage.unnamed) {
            if (const auto unnamed = firstUnnamedReading(owner, *site.callee)) {
                violation.body       = site.callee;
                violation.unnamed    = unnamed->node;
                violation.unnamedWhy = unnamed->why;
            }
        }
        return violation;
    }
    return std::nullopt;
}

// ---- The declaration over a body a pass rewrote ------------------------------------------------

sem::ResourceSignature bodySignature(const ResourceOwner &owner, const camel::graph::Graph &graph) {
    // The graph's own numbering is its type's: a parameter use is the parameter, with the `with`
    // ones first. A graph without a type has none to number against, and a footprint measured that
    // way is a clause no caller could read; the caller compares it against something else anyway.
    const core::type::FunctionType *type = graph.view().funcType();
    const size_t withCount               = type != nullptr ? type->withTypesCount() : size_t(0);
    return signatureOfFootprint(footprintOf(owner, graph), withCount);
}

sem::ResourceSignature
bodyOwnSignature(const ResourceOwner &owner, const camel::graph::Graph &graph) {
    const core::type::FunctionType *type = graph.view().funcType();
    const size_t withCount               = type != nullptr ? type->withTypesCount() : size_t(0);
    GraphFootprint footprint             = footprintOf(owner, graph);
    footprint.anyOf                      = footprint.ownAnyOf;
    footprint.external                   = footprint.ownExternal;
    return signatureOfFootprint(footprint, withCount);
}

sem::ResourceSignature
widened(const sem::ResourceSignature &declared, const sem::ResourceSignature &body) {
    if (declared.mode == sem::ResourceSignature::Mode::Generic) {
        // A type that promises nothing already covers everything: there is no clause to widen.
        return declared;
    }
    if (body.mode == sem::ResourceSignature::Mode::Generic) {
        return declared;
    }
    sem::ResourceSignature wider = declared;
    for (const auto &use : body.params) {
        const auto same = std::find_if(
            wider.params.begin(),
            wider.params.end(),
            [&](const sem::ResourceSignature::ParamUse &t) {
                // The resource, not the parameter: one parameter can carry more than one, so an
                // entry joins only an entry of its own class and name.
                return t.index == use.index && t.cls == use.cls && t.name == use.name;
            });
        if (same == wider.params.end()) {
            wider.params.push_back(use);
        } else {
            same->mode = sem::uniteAccess(same->mode, use.mode);
        }
    }
    std::sort(wider.params.begin(), wider.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    for (const auto &use : body.ambient) {
        const auto same = std::find_if(
            wider.ambient.begin(),
            wider.ambient.end(),
            [&](const sem::ResourceSignature::AmbientUse &t) { return t.name == use.name; });
        if (same == wider.ambient.end()) {
            wider.ambient.push_back(use);
        } else {
            same->mode      = sem::uniteAccess(same->mode, use.mode);
            same->modifiers = sem::uniteModifiers(same->modifiers, use.modifiers);
        }
    }
    std::sort(wider.ambient.begin(), wider.ambient.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    for (uint8_t capture : body.captures) {
        if (std::find(wider.captures.begin(), wider.captures.end(), capture) ==
            wider.captures.end()) {
            wider.captures.push_back(capture);
        }
    }
    std::sort(wider.captures.begin(), wider.captures.end());
    for (const sem::AnyUse &use : body.anyOf) {
        auto found =
            std::find_if(wider.anyOf.begin(), wider.anyOf.end(), [&](const sem::AnyUse &own) {
                return own.cls == use.cls;
            });
        if (found == wider.anyOf.end()) {
            wider.anyOf.push_back(use);
        } else {
            found->mode = sem::uniteAccess(found->mode, use.mode);
        }
    }
    if (body.anyResource.has_value()) {
        wider.anyResource = wider.anyResource.has_value()
                                ? sem::uniteAccess(*wider.anyResource, *body.anyResource)
                                : body.anyResource;
    }
    wider.external = wider.external || body.external;
    // A clause that names an ambient resource carries the effect that comes with it, the same way
    // a written one does (`ambientCarriesExternal`): the two agree, so a widened clause is not
    // weaker than the body it was built from.
    sem::ambientCarriesExternal(wider);
    return wider;
}

// ---- The commit checks (analysis 4.1), one question for every commit path
// ------------------------

std::string_view commitCheckName(CommitCheck check) {
    switch (check) {
    case CommitCheck::Effect:
        return "effect";
    case CommitCheck::Order:
        return "order";
    case CommitCheck::DeclaredSignature:
        return "declared signature";
    case CommitCheck::DeclaredEffect:
        return "declared effect";
    case CommitCheck::AtomicPlacement:
        return "atomic placement";
    }
    return "effect";
}

namespace {

/// A node as a commit diagnostic names it: the graph, the node, and what the graph says it is. A
/// reader is looking at a program, so a bare number would not be enough (`describeNodeOf` in
/// execute/pass.cpp says the same thing for the pass-boundary diagnostics; the two texts are
/// about different questions and neither is a copy of the other's code).
std::string namedNode(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    std::string what   = "a node";
    if (node != nullptr) {
        if (graph.view().kindOf(ref) == camel::graph::NodeKind::Func ||
            graph.view().kindOf(ref) == camel::graph::NodeKind::Call) {
            const auto *callee =
                owner.callee ? dynamic_cast<const GCGraph *>(owner.callee(graph, ref)) : nullptr;
            what = callee == nullptr ? std::string("a call") : "a call of '" + callee->name() + "'";
        } else if (graph.view().kindOf(ref) == camel::graph::NodeKind::Oper) {
            if (const auto *body = graph.nodeBodyAs<GCOperBody>(ref)) {
                what = std::string(body->uri());
            } else {
                what = "an operator";
            }
        }
    }
    return std::format("node {} of graph '{}' ({})", ref, graph.name(), what);
}

/// The accesses of every node of one graph, resolved at most once each. The commit checks ask for a
/// node's accesses once per pair it takes part in and once per access those contain; resolving them
/// again per question would put the resolver's work inside a loop over pairs, where nothing it
/// reads depends on the pair.
class NodeAccessTable {
  public:
    NodeAccessTable(const GCGraph &graph, const Resolver &resolver)
        : graph_(graph), resolver_(resolver), rows_(graph.nodeCount()) {}

    const NodeResources &of(gc_node_ref_t ref) const {
        static const NodeResources empty;
        if (ref >= rows_.size()) {
            return empty;
        }
        std::optional<NodeResources> &row = rows_[ref];
        if (!row.has_value()) {
            row = resolver_.node(graph_, ref);
        }
        return *row;
    }

    /// The conflict of two nodes, from the accesses already resolved.
    ResourceConflict conflict(gc_node_ref_t a, gc_node_ref_t b) const {
        return conflictOf(resolver_, graph_, a, of(a), b, of(b));
    }

    /// Where an access's value comes from: the resource grouping reads it to tell one access's
    /// resource from another's.
    ValueOrigin originOf(gc_node_ref_t value) const { return resolver_.originOf(graph_, value); }

    /// Whether the program reads the node's value. An atomic update's answer is the state before
    /// the update, so a reader of it can tell which of two updates ran first (evaluation 6.9, 9).
    /// The value is read when the graph hands it back (its output or return node), a region gives
    /// it as its result, or a node the live walk reaches reads it through a value input. The walk
    /// is `liveNodesOf`, the one the encoder uses: a value read only by a node that walk leaves
    /// out (a dead pure computation) is read by nobody.
    bool resultUsed(gc_node_ref_t ref) const {
        if (ref >= graph_.nodeCount() || graph_.node(ref) == nullptr) {
            return false;
        }
        if (ref == graph_.returnNodeRef() || ref == graph_.outputNodeRef()) {
            return true;
        }
        for (uint32_t region = 0; region < graph_.regionCount(); ++region) {
            const GCRegion *one = graph_.region(region);
            if (one != nullptr && one->result == ref) {
                return true;
            }
        }
        const std::vector<gc_node_ref_t> &live = liveNodes();
        const auto isLive                      = [&live](gc_node_ref_t node) {
            return std::binary_search(live.begin(), live.end(), node);
        };
        for (gc_node_ref_t user : graph_.uses().norm(ref)) {
            if (isLive(user)) {
                return true;
            }
        }
        for (gc_node_ref_t user : graph_.uses().with(ref)) {
            if (isLive(user)) {
                return true;
            }
        }
        return false;
    }

  private:
    const std::vector<gc_node_ref_t> &liveNodes() const {
        if (!live_.has_value()) {
            live_ = camel::runtime::liveNodesOf(graph_);
        }
        return *live_;
    }

    const GCGraph &graph_;
    const Resolver &resolver_;
    mutable std::vector<std::optional<NodeResources>> rows_;
    mutable std::optional<std::vector<gc_node_ref_t>> live_;
};

/// Which reader asks the effect question, because the same fact is said for two of them: a commit
/// about to publish `graph`, and the graph that commit started from. The second is not this edit's
/// doing, and -- since that graph is the compiler's own product -- a reach past its type there is a
/// defect of the compiler, not a reason to refuse the program, so its sentence says that instead.
enum class EffectReader : uint8_t {
    Publishing,    // the body this commit would publish
    BeforeTheEdit, // the body the commit started from
};

/// Analysis 4.1, effect containment, read over the whole body of `graph`: what the nodes' operator
/// declarations make it reach (principle 3.3, resolved bottom-up) must stay inside the clause the
/// graph's own type declares. A reading the analysis cannot name (class Unknown) is refused like
/// any other access the clause does not cover, and the diagnostic names the node and the reason; a
/// cell of a variable is still passed over (its mutability is declared where the variable is),
/// which is the line the call-site check draws too.
///
/// `reader` changes only the closing sentence: who is being told, and so whether the reach is
/// something the commit is about to do or something the compiler already handed over.
std::optional<CommitViolation> effectBeyondDeclaration(
    const ResourceOwner &owner, const GCGraph &graph, FootprintWalk &walk,
    const NodeAccessTable &table, EffectReader reader,
    const camel::core::type::FunctionType *declaration = nullptr, bool asDeclaration = false) {
    const auto *type = declaration != nullptr ? declaration : graph.funcType();
    if (type == nullptr) {
        return std::nullopt; // nothing declares anything here
    }
    const sem::ResourceSignature &declared = type->resources();
    if (declared.mode != sem::ResourceSignature::Mode::Concrete) {
        return std::nullopt; // a type that promises nothing covers everything
    }
    const GraphFootprint body     = walk.run(&graph);
    const BeyondCoverage coverage = beyondCoverage(
        declared,
        ownPartForDeclaration(graph, body),
        type->withTypesCount(),
        nullptr);
    const std::vector<std::string> &beyond = coverage.beyond;
    if (beyond.empty()) {
        return std::nullopt;
    }
    // The one sentence that differs. The graph a commit starts from was built by the front end and
    // accepted as it is, so a body outside its own declaration was let through there: it is the
    // compiler's defect, and the reading says so rather than blaming the program.
    const std::string closing =
        reader == EffectReader::Publishing
            ? std::string(
                  "the commit would publish a body that reaches past its own declared "
                  "effect")
            : std::string(
                  "the front end accepted a graph that is beyond its own type, which is a "
                  "defect of the compiler and not of the program: no commit can judge an "
                  "edit against it");
    const std::string declaredText = declared.ambient.empty() && declared.params.empty() &&
                                             declared.captures.empty() && declared.anyOf.empty() &&
                                             !declared.external
                                         ? std::string("nothing")
                                         : sem::toString(declared);
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.node(ref) == nullptr) {
            continue;
        }
        const NodeResources resources = table.of(ref);
        // A reading of unknown class first, at the node that makes it: no clause spells it, so it
        // has no access text for the loop below to match, and it is the one beyond the check
        // refuses for what the analysis cannot say rather than for what it said.
        const auto unknown = std::find_if(
            resources.accesses.begin(),
            resources.accesses.end(),
            [](const NodeAccess &access) { return access.resource.cls == ResourceClass::Unknown; });
        if (coverage.unnamed && unknown != resources.accesses.end()) {
            // The declared reading names the resource the declaration leaves out, one report per
            // resource (the repair is the clause to write); the edit's own reading keeps the whole
            // sentence. An access no clause can name has no resource to name, so the reading says
            // what it is instead.
            return CommitViolation{
                .check  = asDeclaration ? CommitCheck::DeclaredEffect : CommitCheck::Effect,
                .graph  = &graph,
                .first  = ref,
                .origin = graph.nodeOrigin(ref),
                .text   = asDeclaration
                              ? std::string("an access no clause can name")
                              : std::format(
                                    "{}, in a graph whose type declares {}, makes an access no "
                                    "clause can name ({}): {} -- the commit would publish a body "
                                    "that reaches past its own declared effect",
                                    namedNode(owner, graph, ref),
                                    declaredText,
                                    accessUseText(*unknown),
                                    unnamedReasonOf(owner, graph, ref)),
            };
        }
        for (const NodeAccess &access : resources.accesses) {
            if (access.resource.cls == ResourceClass::Variable ||
                access.resource.cls == ResourceClass::Unknown) {
                continue; // a type cannot spell either, and each is answered above or passed over
            }
            if (std::find(beyond.begin(), beyond.end(), accessUseText(access)) == beyond.end()) {
                continue;
            }
            return CommitViolation{
                .check  = asDeclaration ? CommitCheck::DeclaredEffect : CommitCheck::Effect,
                .graph  = &graph,
                .first  = ref,
                .origin = graph.nodeOrigin(ref),
                .text   = asDeclaration
                              ? std::string(access.resource.name)
                              : std::format(
                                    "{}, in a graph whose type declares {}, makes an access the "
                                    "type does not cover ({}): {}",
                                    namedNode(owner, graph, ref),
                                    declaredText,
                                    accessUseText(access),
                                    closing),
            };
        }
        if (resources.external &&
            std::find(beyond.begin(), beyond.end(), std::string("an effect outside the program")) !=
                beyond.end()) {
            return CommitViolation{
                .check  = asDeclaration ? CommitCheck::DeclaredEffect : CommitCheck::Effect,
                .graph  = &graph,
                .first  = ref,
                .origin = graph.nodeOrigin(ref),
                .text   = asDeclaration
                              ? std::string("an effect outside the program")
                              : std::format(
                                    "{}, in a graph whose type declares {}, has an effect outside "
                                    "the program: {}",
                                    namedNode(owner, graph, ref),
                                    declaredText,
                                    closing),
            };
        }
    }
    return std::nullopt;
}

/// The region a node's accesses are judged in: the innermost region that runs with its parent --
/// the body, an arm, a loop's condition, a loop's body. A `Block` or an `Inline` region always runs
/// when its parent does and a `Dead` one is a place a rewrite emptied, so neither is a region of
/// its own for this question: their nodes count in the control region around them.
uint32_t judgedRegionOf(const GCGraph &graph, uint32_t region) {
    uint32_t at = region;
    for (uint32_t steps = 0; steps <= graph.regionCount(); ++steps) {
        if (at == 0) {
            return 0;
        }
        const GCRegion *one = graph.region(at);
        if (one == nullptr) {
            return 0;
        }
        switch (one->kind) {
        case GCRegionKind::Arm:
        case GCRegionKind::LoopCond:
        case GCRegionKind::LoopBody:
        case GCRegionKind::LoopFilter:
        case GCRegionKind::EachBody:
        case GCRegionKind::EachCond:
        case GCRegionKind::EachKey:
            return at;
        default:
            break;
        }
        if (one->parent == at) {
            return 0;
        }
        at = one->parent;
    }
    return 0;
}

/// Who stands for a node along the regions it is judged in: the node itself in its own judged
/// region, then the owner of each control region around it in the region that region sits in (an
/// arm, a loop's condition and a loop's body are what an owner has), from the innermost outward.
std::vector<std::pair<uint32_t, gc_node_ref_t>>
orderStandsOf(const GCGraph &graph, gc_node_ref_t ref) {
    std::vector<std::pair<uint32_t, gc_node_ref_t>> stands;
    uint32_t region = judgedRegionOf(graph, graph.nodeRegion(ref));
    stands.emplace_back(region, ref);
    for (uint32_t steps = 0; region != 0 && steps <= graph.regionCount(); ++steps) {
        const GCRegion *one = graph.region(region);
        if (one == nullptr) {
            break;
        }
        const uint32_t parent = judgedRegionOf(graph, one->parent);
        if (one->owner != kInvalidNodeRef) {
            stands.emplace_back(parent, one->owner);
        }
        if (parent == region) {
            break;
        }
        region = parent;
    }
    return stands;
}

/// One half of the tier (docs/design/evaluation/effect-facts.cn.md 4), read from the access table
/// the checks already build: did the draft add an access? A node the draft made that carries none
/// (a constant, a copy of a value) adds none. The other half is `GraphDraft::lowLevelEdits`, and
/// the table is why both are read: a commit is asked by which edit it used, and a node made with no
/// access and a node changed in place with no new access are the two ways a draft can leave the
/// graph's accesses and orderings alone.
bool addsAnAccess(const NodeAccessTable &table, std::span<const gc_node_ref_t> made) {
    for (gc_node_ref_t ref : made) {
        if (!table.of(ref).none()) {
            return true;
        }
    }
    return false;
}

/// The regions a commit answers for: the region each node it touched is in -- one it made, or one
/// it changed in place -- and every region around that one up to the body. A region is touched by
/// what was written in it and by what was written anywhere under it: an owner node stands in the
/// region it sits in for every region under it (the `RegionEntrant` below), so a write spliced into
/// an arm changes the footprint the branch node carries outside, and the pair out there can be new
/// while neither of its nodes is one this commit touched. The regions the commit did not touch are
/// left alone: the program's own accesses there are already ordered, and asking again would decide
/// a question whose answer cannot have changed.
std::vector<uint8_t> touchedRegions(const GCGraph &graph, std::span<const gc_node_ref_t> made) {
    std::vector<uint8_t> touched(static_cast<size_t>(graph.regionCount()), 0);
    if (touched.empty()) {
        return touched;
    }
    for (gc_node_ref_t ref : made) {
        if (!graph.containsNodeRef(ref)) {
            continue;
        }
        uint32_t region = judgedRegionOf(graph, graph.nodeRegion(ref));
        for (uint32_t steps = 0; region != 0 && steps <= graph.regionCount(); ++steps) {
            touched[region]     = 1;
            const GCRegion *one = graph.region(region);
            if (one == nullptr) {
                break;
            }
            const uint32_t parent = judgedRegionOf(graph, one->parent);
            if (parent == region) {
                break;
            }
            region = parent;
        }
        // The body is every region's ancestor, and the region a commit that made a node answers in
        // whatever else it touched.
        touched[0] = 1;
    }
    return touched;
}

/// One thing that touches a resource in one region: a node of that region, or -- when a node has
/// accesses in a region under this one -- the owner node that stands here for everything under it.
struct RegionEntrant {
    gc_node_ref_t stands = kInvalidNodeRef;
    /// The nodes whose accesses `stands` answers for here.
    std::vector<gc_node_ref_t> members;
};

/// A pair of accesses the order reading found with no path between them, named canonically (the
/// smaller node reference first) so that two readings of two versions of one graph can be compared:
/// the ids of the nodes two versions share are the same ids, which is what lets a commit ask
/// whether a pair is new.
using UnorderedPair = std::pair<gc_node_ref_t, gc_node_ref_t>;

UnorderedPair unorderedPairKey(gc_node_ref_t a, gc_node_ref_t b) {
    return a < b ? UnorderedPair{a, b} : UnorderedPair{b, a};
}

/// Where one node is a member of one region's entrant list: the region, the entrant in it, and the
/// member's place in that entrant's list, which keeps the node order the entrant was built in.
struct MemberPlace {
    uint32_t region  = 0;
    uint32_t entrant = 0;
    uint32_t member  = 0;
};

/// The resource an access is to, as the key the walk groups the accesses by: the class and the
/// name `compatible()` compares, and where the resource is a value, that value -- a `var` cell, a
/// handle's object, the allocation a fresh result is. Two accesses of different keys never
/// conflict: a variable access meets only another of the same value, and any other access meets
/// only one that may be the same object (`mayAlias` -- the same origin, or a received value, whose
/// port belongs to every access of it). The one access that meets every key of its class and name
/// -- `anyValue`, a value the resolver cannot follow, and a class Unknown, which meets every key
/// of every class -- is kept aside and meets them all.
struct ResourceKey {
    sem::ResourceClass cls = ResourceClass::Unknown;
    std::string name;
    enum class What : uint8_t { Named, Cell, Fresh, Port } what = What::Named;
    gc_node_ref_t node                                          = kInvalidNodeRef;
    bool operator<(const ResourceKey &other) const {
        if (cls != other.cls) {
            return cls < other.cls;
        }
        if (name != other.name) {
            return name < other.name;
        }
        if (what != other.what) {
            return what < other.what;
        }
        return node < other.node;
    }
};

/// The standings of one reading that reach each node of the graph: through the node's data and
/// gate inputs (Norm, With) and its sync and order predecessors -- the edges an order is read
/// along. One forward walk in node order is the dataflow: a node's set is the union of its
/// predecessors' sets and of the predecessors among the standings, so one path from a standing
/// node to another orders them; a walk that meets only these edges has one visit per node and edge
/// when the nodes are in program order, a word per predecessor and one bit per standing.
class StandReach {
  public:
    /// `standings` are the nodes to start from, sorted and without repeats: a node's bit is its
    /// place in that list.
    StandReach(const GCGraph &graph, std::span<const gc_node_ref_t> standings)
        : standings_(standings.begin(), standings.end()),
          nodes_(static_cast<size_t>(graph.nodeCount())), words_((standings.size() + 63) / 64) {
        if (words_ == 0) {
            return;
        }
        rows_.assign(nodes_ * words_, 0);
        bool changed = true;
        while (changed) {
            changed = false;
            for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
                const auto add = [&](gc_node_ref_t pred) {
                    uint64_t *const row = &rows_[ref * words_];
                    bool grew           = false;
                    if (const uint32_t at = bitOf(pred); at != kNoBit) {
                        const uint64_t bit = uint64_t(1) << (at & 63);
                        if (!(row[at >> 6] & bit)) {
                            row[at >> 6] |= bit;
                            grew = true;
                        }
                    }
                    const uint64_t *const fromRow = &rows_[pred * words_];
                    for (size_t w = 0; w < words_; ++w) {
                        const uint64_t before = row[w];
                        row[w] |= fromRow[w];
                        grew = grew || row[w] != before;
                    }
                    return grew;
                };
                for (const gc_node_ref_t pred : graph.normInputsOf(ref)) {
                    if (graph.containsNodeRef(pred) && add(pred)) {
                        changed = true;
                    }
                }
                for (const gc_node_ref_t pred : graph.withInputsOf(ref)) {
                    if (graph.containsNodeRef(pred) && add(pred)) {
                        changed = true;
                    }
                }
                for (const auto kind :
                     {camel::graph::EdgeKind::Sync, camel::graph::EdgeKind::Order}) {
                    for (const gc_node_ref_t pred : graph.view().predecessors(ref, kind)) {
                        if (graph.containsNodeRef(pred) && add(pred)) {
                            changed = true;
                        }
                    }
                }
            }
        }
    }

    /// Whether `from` reaches `to`: through any path that gives an order (data, gate, sync or
    /// order edges). A node does not reach itself here: an order is a path between two nodes.
    bool ordered(gc_node_ref_t from, gc_node_ref_t to) const {
        const uint32_t at = bitOf(from);
        if (at == kNoBit || from == to || to >= nodes_) {
            return false;
        }
        return (rows_[to * words_ + (at >> 6)] & (uint64_t(1) << (at & 63))) != 0;
    }

  private:
    static constexpr uint32_t kNoBit = ~uint32_t(0);

    uint32_t bitOf(gc_node_ref_t ref) const {
        const auto it = std::lower_bound(standings_.begin(), standings_.end(), ref);
        if (it == standings_.end() || *it != ref) {
            return kNoBit;
        }
        return static_cast<uint32_t>(it - standings_.begin());
    }

    std::vector<gc_node_ref_t> standings_;
    size_t nodes_ = 0;
    size_t words_ = 0;
    std::vector<uint64_t> rows_;
};

/// One pair of accesses the order reading hands out: the region and the two entrant places that
/// make it a pair, the two nodes themselves and the conflict of their accesses, the accesses being
/// numbered in the order the nodes are handed out.
struct OrderPair {
    uint32_t region            = 0;
    uint32_t firstSide         = 0; // the entrant index of `first` in `region`
    uint32_t secondSide        = 0; // the entrant index of `second` in `region`
    uint32_t firstAt           = 0; // the two members' places in their entrants' lists
    uint32_t secondAt          = 0;
    gc_node_ref_t first        = kInvalidNodeRef;
    gc_node_ref_t second       = kInvalidNodeRef;
    gc_node_ref_t standsFirst  = kInvalidNodeRef;
    gc_node_ref_t standsSecond = kInvalidNodeRef;
    uint32_t accessFirst       = 0; // into `first`'s accesses
    uint32_t accessSecond      = 0; // into `second`'s accesses
};

/// Analysis 4.1, order completeness, read region by region: any two accesses to one resource of
/// which at least one writes must have a path between them in the region they both stand in --
/// a data, sync or order edge, or a region's `GATE` input. A resource its declaration names
/// `unordered` carries no promise and is passed over (principle 3.3).
///
/// Which regions are read is `touchedRegions`' answer, and which pairs are: those of which one side
/// answers for a node in `scope` -- the nodes this commit made and the ones it changed in place --
/// at the depth such a node sits. An owner node answers for what is under it, and it is the owner
/// that stands in the region around it.
///
/// The walk reads each touched region by resource group, in program order, and keeps only a
/// frontier: the accesses that conflict with none of the others there and that no later access has
/// superseded (one write, or the reads since the last write; writes that may swap gather like
/// reads). A new access is compared only with the frontier members it conflicts with, and a path
/// either way orders the pair. When every one of them is ordered by a path that runs from the older
/// member to the new access, the new access replaces them in the frontier; an order is a path and
/// paths join, so a frontier whose members are ordered one against the next orders each of its
/// pairs, and the conclusion is the one comparing every pair would reach -- a read/write chain thus
/// costs a comparison per access instead of one per pair. A member a path reaches only the other
/// way stays: keeping it costs a comparison, and dropping it could drop a pair it still has. A
/// pair no path orders is handed out as it always was and moves nothing out of the frontier: the
/// older access stays, so that a later one is still judged against it, and a pair neither side of
/// which answers for `scope` is not handed out and leaves the frontier as it was. A wildcard access
/// meets every group of its family (an unknown-class access, every group) and is walked in each of
/// those groups' frontiers rather than in a loop of its own. What orders a pair is `StandReach`,
/// built over the standings the walks hold and not built at all when no pair is ever asked. The
/// entrants of a region are found by the node each stands for, not by a scan of the region's list.
///
/// `visit` is called for each such pair with no path between its two accesses, as
/// `(the side that stands first, the side that stands second, the first access, the second access,
/// the conflict)`, and answers whether to keep reading.
template <typename Visit>
void forEachUnorderedPair(
    const GCGraph &graph, const NodeAccessTable &table, std::span<const gc_node_ref_t> scope,
    Visit visit) {
    const std::vector<uint8_t> touched = touchedRegions(graph, scope);
    std::vector<uint8_t> scopedNode(static_cast<size_t>(graph.nodeCount()), 0);
    for (gc_node_ref_t ref : scope) {
        if (ref < graph.nodeCount()) {
            scopedNode[ref] = 1;
        }
    }
    std::vector<std::vector<RegionEntrant>> regions(
        static_cast<size_t>(graph.regionCount() > 0 ? graph.regionCount() : 1));
    std::vector<std::vector<MemberPlace>> places(static_cast<size_t>(graph.nodeCount()));
    // The entrant a node stands as in a region, by the node it stands for: a region takes its
    // members one by one, and scanning the entrants it holds so far is as many steps for each as it
    // holds.
    std::vector<std::map<gc_node_ref_t, uint32_t>> entrantOfStanding(regions.size());
    const auto entrantAt = [&](uint32_t region, gc_node_ref_t stands) -> uint32_t {
        const size_t slot                          = region < regions.size() ? region : 0;
        std::vector<RegionEntrant> &here           = regions[slot];
        std::map<gc_node_ref_t, uint32_t> &byStand = entrantOfStanding[slot];
        if (const auto it = byStand.find(stands); it != byStand.end()) {
            return it->second;
        }
        const uint32_t at = static_cast<uint32_t>(here.size());
        here.push_back(RegionEntrant{.stands = stands});
        byStand.emplace(stands, at);
        return at;
    };
    const auto addMember = [&](uint32_t region, gc_node_ref_t stands, gc_node_ref_t ref) {
        const uint32_t slot = region < regions.size() ? region : 0;
        const uint32_t at   = entrantAt(region, stands);
        regions[slot][at].members.push_back(ref);
        places[ref].push_back(
            MemberPlace{
                .region  = slot,
                .entrant = at,
                .member  = static_cast<uint32_t>(regions[slot][at].members.size() - 1)});
    };
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || table.of(ref).none()) {
            continue;
        }
        // The node itself, in the control region it sits in, and the owner of each control region
        // around it, standing for it in the region that region sits in.
        for (const auto &[region, stands] : orderStandsOf(graph, ref)) {
            addMember(region, stands, ref);
        }
    }
    // Which entrants a node in `scope` answers for: a pair is judged when one side does.
    std::vector<std::vector<uint8_t>> answers(regions.size());
    for (size_t at = 0; at < regions.size(); ++at) {
        answers[at].assign(regions[at].size(), 0);
        for (size_t i = 0; i < regions[at].size(); ++i) {
            for (gc_node_ref_t member : regions[at][i].members) {
                if (member < scopedNode.size() && scopedNode[member] != 0) {
                    answers[at][i] = 1;
                    break;
                }
            }
        }
    }
    constexpr uint32_t kNoEntrant = ~uint32_t(0);
    const auto entrantOfIn        = [&places](gc_node_ref_t node, uint32_t region) -> uint32_t {
        if (node >= places.size()) {
            return kNoEntrant;
        }
        for (const MemberPlace &place : places[node]) {
            if (place.region == region) {
                return place.entrant;
            }
        }
        return kNoEntrant;
    };
    const auto placeIn = [&places](gc_node_ref_t node, uint32_t region) -> const MemberPlace * {
        if (node >= places.size()) {
            return nullptr;
        }
        for (const MemberPlace &place : places[node]) {
            if (place.region == region) {
                return &place;
            }
        }
        return nullptr;
    };
    // The accesses of the graph, by the resource each is to: a conflict group, a family's wildcard
    // accesses or the unknown-class accesses that meet everything.
    std::map<ResourceKey, std::vector<gc_node_ref_t>> groups;
    std::map<std::pair<sem::ResourceClass, std::string>, std::vector<gc_node_ref_t>>
        familyWildcards;
    std::vector<gc_node_ref_t> universals;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.node(ref) == nullptr) {
            continue;
        }
        const NodeResources &node = table.of(ref);
        for (const NodeAccess &access : node.accesses) {
            const bool unknownClass = access.resource.cls == ResourceClass::Unknown;
            ResourceKey key;
            bool specific = true;
            if (unknownClass || access.anyValue) {
                specific = false; // meets every key of its family, or of every class
            } else if (access.resource.cls == ResourceClass::Variable) {
                key = ResourceKey{
                    .cls  = access.resource.cls,
                    .name = access.resource.name,
                    .what = ResourceKey::What::Cell,
                    .node = access.value};
            } else if (access.resource.cls == ResourceClass::Ambient) {
                key = ResourceKey{
                    .cls  = access.resource.cls,
                    .name = access.resource.name,
                    .what = ResourceKey::What::Named,
                    .node = kInvalidNodeRef};
            } else if (access.value == kInvalidNodeRef) {
                specific = false; // no value to tell the resource by
            } else {
                const ValueOrigin origin = table.originOf(access.value);
                if (origin.kind == ValueOrigin::Kind::Unknown) {
                    specific = false;
                } else {
                    key = ResourceKey{
                        .cls  = access.resource.cls,
                        .name = access.resource.name,
                        .what = origin.kind == ValueOrigin::Kind::Fresh ? ResourceKey::What::Fresh
                                                                        : ResourceKey::What::Port,
                        .node = origin.kind == ValueOrigin::Kind::Fresh ? origin.node
                                                                        : kInvalidNodeRef};
                }
            }
            if (specific) {
                groups[key].push_back(ref);
            } else if (unknownClass) {
                universals.push_back(ref);
            } else {
                familyWildcards[{access.resource.cls, access.resource.name}].push_back(ref);
            }
        }
    }
    // The accesses one group is walked with, in program order and each node once: the group's own
    // accesses, the wildcards of its family that meet them, and the unknown-class accesses that
    // meet everything. A family's wildcards with no group to meet are walked on their own, and a
    // graph whose accesses are all unknown-class has one walk over them.
    std::map<std::pair<sem::ResourceClass, std::string>, uint8_t> familyHasGroup;
    for (const auto &[key, group] : groups) {
        familyHasGroup[{key.cls, key.name}] = 1;
    }
    std::vector<std::vector<gc_node_ref_t>> walkTemplates;
    const auto addTemplate = [&](std::vector<gc_node_ref_t> nodes) {
        std::sort(nodes.begin(), nodes.end());
        nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
        if (nodes.size() >= 2) {
            walkTemplates.push_back(std::move(nodes));
        }
    };
    for (const auto &[key, group] : groups) {
        std::vector<gc_node_ref_t> list = group;
        if (const auto it = familyWildcards.find({key.cls, key.name});
            it != familyWildcards.end()) {
            list.insert(list.end(), it->second.begin(), it->second.end());
        }
        list.insert(list.end(), universals.begin(), universals.end());
        addTemplate(std::move(list));
    }
    for (const auto &[family, wildcards] : familyWildcards) {
        if (familyHasGroup.count(family) != 0) {
            continue; // the group's own walk already holds them
        }
        std::vector<gc_node_ref_t> list = wildcards;
        list.insert(list.end(), universals.begin(), universals.end());
        addTemplate(std::move(list));
    }
    if (walkTemplates.empty() && !universals.empty()) {
        addTemplate(universals);
    }
    // A walk is one group's accesses of one touched region, in program order, with the place each
    // stands in there. A walk whose nodes all stand as one thing in the region judges nothing
    // there (the pairs of a node under one owner are the inner region's), so it is left out. The
    // standings the walks hold are the ones the frontier can ask `StandReach` about.
    struct WalkPlace {
        gc_node_ref_t node = kInvalidNodeRef;
        MemberPlace place;
    };
    struct Walk {
        uint32_t region = 0;
        std::vector<WalkPlace> nodes;
    };
    std::vector<Walk> walks;
    std::vector<uint8_t> asked(static_cast<size_t>(graph.nodeCount()), 0);
    for (uint32_t region = 0; region < regions.size(); ++region) {
        if (region >= touched.size() || !touched[region]) {
            continue;
        }
        for (const std::vector<gc_node_ref_t> &nodes : walkTemplates) {
            Walk walk{.region = region};
            walk.nodes.reserve(nodes.size());
            for (const gc_node_ref_t node : nodes) {
                if (const MemberPlace *place = placeIn(node, region); place != nullptr) {
                    walk.nodes.push_back(WalkPlace{.node = node, .place = *place});
                }
            }
            if (walk.nodes.size() < 2) {
                continue;
            }
            bool oneEntrant = true;
            for (size_t i = 1; i < walk.nodes.size(); ++i) {
                if (walk.nodes[i].place.entrant != walk.nodes[0].place.entrant) {
                    oneEntrant = false;
                    break;
                }
            }
            if (oneEntrant) {
                continue;
            }
            for (const WalkPlace &entry : walk.nodes) {
                const gc_node_ref_t stands = regions[region][entry.place.entrant].stands;
                if (stands < asked.size()) {
                    asked[stands] = 1;
                }
            }
            walks.push_back(std::move(walk));
        }
    }
    std::vector<gc_node_ref_t> standings;
    for (gc_node_ref_t ref = 0; ref < asked.size(); ++ref) {
        if (asked[ref] != 0) {
            standings.push_back(ref);
        }
    }
    std::unordered_set<uint64_t> decided;
    const auto pairKey = [](gc_node_ref_t lo, gc_node_ref_t hi) -> uint64_t {
        return (uint64_t(lo) << 32) | uint64_t(hi);
    };
    constexpr uint32_t kNoRegion = ~uint32_t(0);
    // The innermost region both nodes stand in: where a pair of them is judged. Regions around it
    // see both as the same owner, so no outer region can hold two different standings.
    const auto innermostCommon = [&places](gc_node_ref_t a, gc_node_ref_t b) -> uint32_t {
        if (a >= places.size() || b >= places.size()) {
            return kNoRegion;
        }
        for (const MemberPlace &pa : places[a]) {
            for (const MemberPlace &pb : places[b]) {
                if (pb.region == pa.region) {
                    return pa.region;
                }
            }
        }
        return kNoRegion;
    };
    // The pair two nodes make when it is judged in `region`, as the region and the entrant places
    // that make it one: they must stand as two things there, the region must be the innermost one
    // both stand in, one of the two sides must answer for a node in `scope`, and an owner node and
    // a node standing under it here are one effect, not two. A pair is decided once: the first
    // walk that holds it decides it.
    const auto judgedPair = [&](gc_node_ref_t a,
                                const MemberPlace &pa,
                                gc_node_ref_t b,
                                const MemberPlace &pb,
                                uint32_t region,
                                OrderPair &out) -> bool {
        if (pa.entrant == pb.entrant) {
            return false; // the two stand as one thing here: one effect seen at two depths
        }
        if (innermostCommon(a, b) != region) {
            return false;
        }
        if (!decided.insert(pairKey(std::min(a, b), std::max(a, b))).second) {
            return false;
        }
        const ResourceConflict conflict = table.conflict(a, b);
        if (!conflict) {
            return false;
        }
        // Whether the order matters is the pair rule's answer, asked once
        // (`sem::accessesConflict`): `unordered` lets a write swap with a write, a read is
        // ordered against a write whatever the resource grants, and an atomic update whose
        // answer the program reads conflicts with anything that writes (evaluation 6.9, 9).
        const NodeAccess &accessA = table.of(a).accesses[conflict.accessA];
        const NodeAccess &accessB = table.of(b).accesses[conflict.accessB];
        if (!sem::accessesConflict(
                accessA.modifiers,
                accessA.mode,
                table.resultUsed(a),
                accessB.modifiers,
                accessB.mode,
                table.resultUsed(b))) {
            return false;
        }
        const uint32_t i       = std::min(pa.entrant, pb.entrant);
        const uint32_t j       = std::max(pa.entrant, pb.entrant);
        const gc_node_ref_t sx = regions[region][i].stands;
        const gc_node_ref_t sy = regions[region][j].stands;
        if (sx == kInvalidNodeRef || sy == kInvalidNodeRef || sx == sy) {
            return false;
        }
        // A pair is judged when either side answers for a node this commit touched -- and the side
        // that answers for it need not be the node itself: an owner node stands in its region for
        // everything under it, so a write spliced into an arm turns the branch node into a writer
        // the body did not have while the branch node is not a node this commit made.
        if (!answers[region][i] && !answers[region][j]) {
            return false;
        }
        // An owner node and a node it stands for here are one effect seen at two depths, not two
        // effects: the owner's access in this region *is* the access of what is under it. A pair of
        // them would ask whether an effect is ordered against itself, which is not a question --
        // and the two sides are then the same access, or one side's own node is a member of the
        // other.
        if (entrantOfIn(sy, region) == i || entrantOfIn(sx, region) == j ||
            regions[region][i].members == regions[region][j].members) {
            return false;
        }
        const bool aFirst = pa.entrant == i;
        out               = OrderPair{
            .region       = region,
            .firstSide    = i,
            .secondSide   = j,
            .firstAt      = aFirst ? pa.member : pb.member,
            .secondAt     = aFirst ? pb.member : pa.member,
            .first        = aFirst ? a : b,
            .second       = aFirst ? b : a,
            .standsFirst  = sx,
            .standsSecond = sy,
            .accessFirst  = aFirst ? static_cast<uint32_t>(conflict.accessA)
                                   : static_cast<uint32_t>(conflict.accessB),
            .accessSecond = aFirst ? static_cast<uint32_t>(conflict.accessB)
                                   : static_cast<uint32_t>(conflict.accessA),
        };
        return true;
    };
    std::optional<StandReach> reach;
    std::vector<OrderPair> unordered;
    for (const Walk &walk : walks) {
        const uint32_t region = walk.region;
        // The frontier, by the entrant each member stands as: a new access is compared only with
        // the members standing elsewhere. A member leaves the frontier when a path runs from it to
        // the new access and every member the new access conflicts with is ordered after it; the
        // new access takes their place. A member a path only reaches the other way, or not at all,
        // stays: keeping it costs comparisons, and losing it could lose a pair it still has.
        std::vector<std::vector<WalkPlace>> front(regions[region].size());
        std::vector<uint32_t> frontEntrants;
        for (const WalkPlace &newcomer : walk.nodes) {
            const uint32_t here                = newcomer.place.entrant;
            const gc_node_ref_t newcomerStands = regions[region][here].stands;
            bool allOrdered                    = true;
            std::vector<std::pair<uint32_t, gc_node_ref_t>> superseded;
            for (const uint32_t entrant : frontEntrants) {
                if (entrant == here) {
                    continue;
                }
                for (const WalkPlace &member : front[entrant]) {
                    OrderPair pair;
                    if (!judgedPair(
                            member.node,
                            member.place,
                            newcomer.node,
                            newcomer.place,
                            region,
                            pair)) {
                        continue;
                    }
                    if (!reach.has_value()) {
                        reach.emplace(graph, standings);
                    }
                    const gc_node_ref_t memberStands = regions[region][entrant].stands;
                    if (reach->ordered(memberStands, newcomerStands)) {
                        superseded.emplace_back(entrant, member.node);
                        continue;
                    }
                    if (reach->ordered(newcomerStands, memberStands)) {
                        continue;
                    }
                    // No path orders the pair: it is handed out, and the older member stays in
                    // the frontier so that a later access is still judged against it.
                    unordered.push_back(pair);
                    allOrdered = false;
                }
            }
            if (allOrdered) {
                for (const auto &[entrant, node] : superseded) {
                    std::vector<WalkPlace> &members = front[entrant];
                    members.erase(
                        std::remove_if(
                            members.begin(),
                            members.end(),
                            [node](const WalkPlace &member) { return member.node == node; }),
                        members.end());
                }
                frontEntrants.erase(
                    std::remove_if(
                        frontEntrants.begin(),
                        frontEntrants.end(),
                        [&front](uint32_t entrant) { return front[entrant].empty(); }),
                    frontEntrants.end());
            }
            if (front[here].empty()) {
                frontEntrants.push_back(here);
            }
            front[here].push_back(newcomer);
        }
    }
    // The pairs come out by the order of the regions, then by the two entrant places, then by the
    // two members' places in them: the order a walk over the regions' entrant pairs would hand
    // them out in.
    std::sort(unordered.begin(), unordered.end(), [](const OrderPair &x, const OrderPair &y) {
        if (x.region != y.region) {
            return x.region < y.region;
        }
        if (x.firstSide != y.firstSide) {
            return x.firstSide < y.firstSide;
        }
        if (x.secondSide != y.secondSide) {
            return x.secondSide < y.secondSide;
        }
        if (x.firstAt != y.firstAt) {
            return x.firstAt < y.firstAt;
        }
        return x.secondAt < y.secondAt;
    });
    for (const OrderPair &pair : unordered) {
        ResourceConflict conflict;
        conflict.kind    = ConflictKind::Resource;
        conflict.accessA = pair.accessFirst;
        conflict.accessB = pair.accessSecond;
        conflict.why     = accessText(table.of(pair.first).accesses[pair.accessFirst]) + " / " +
                           accessText(table.of(pair.second).accesses[pair.accessSecond]);
        if (!visit(pair.standsFirst, pair.standsSecond, pair.first, pair.second, conflict)) {
            return;
        }
    }
}
/// The order question as the commit asks it: the first pair in the regions the commit touched that
/// no path orders.
std::optional<CommitViolation> orderIncomplete(
    const ResourceOwner &owner, const GCGraph &graph, const NodeAccessTable &table,
    std::span<const gc_node_ref_t> scope) {
    std::optional<CommitViolation> found;
    forEachUnorderedPair(
        graph,
        table,
        scope,
        [&](gc_node_ref_t x,
            gc_node_ref_t y,
            gc_node_ref_t first,
            gc_node_ref_t second,
            const ResourceConflict &conflict) {
            const uint64_t origin =
                graph.nodeOrigin(y) != 0 ? graph.nodeOrigin(y) : graph.nodeOrigin(x);
            found = CommitViolation{
                .check  = CommitCheck::Order,
                .graph  = &graph,
                .first  = x,
                .second = y,
                .origin = origin,
                .text   = std::format(
                    "{}, in one region of graph '{}', has no order against {}, and at "
                    "least one of the two writes ({}): no data edge, no sync edge, no "
                    "order edge and no region's GATE input makes one wait for the "
                    "other, so the commit would publish two effects on one resource "
                    "that the program leaves free to happen in either order",
                    namedNode(owner, graph, x),
                    graph.name(),
                    namedNode(owner, graph, y),
                    accessUseText(table.of(first).accesses[conflict.accessA]) + " / " +
                        accessUseText(table.of(second).accesses[conflict.accessB])),
            };
            return false;
        });
    return found;
}

/// Whether running `graph` writes anything: the accesses it publishes, and what it cannot name (a
/// class it may touch any way, or the world outside the program). These are a function value's
/// accesses, not the ones of the node that runs it -- that node's own list is empty.
bool footprintWrites(const GraphFootprint &footprint) {
    for (const sem::ResourceAccess &access : footprint.accesses) {
        // The footprint does not say whether the program reads an atomic update's answer inside
        // the callee: read it as read, so the callee's update conflicts with itself in another
        // round like one the program reads.
        if (roundConflictsWithItself(access.modifiers, access.mode, true)) {
            return true;
        }
    }
    return !footprint.anyOf.empty() || footprint.external;
}

/// The graph a node runs, when it runs one: a function value names its graph, a call through a
/// value does not (only the clause of its type says what it reaches).
const GCGraph *calleeGraphOf(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t ref) {
    const auto *node = graph.node(ref);
    if (node == nullptr || graph.view().kindOf(ref) != camel::graph::NodeKind::Func) {
        return nullptr;
    }
    return owner.callee ? dynamic_cast<const GCGraph *>(owner.callee(graph, ref)) : nullptr;
}

/// Where the edit that made `node` was written, read off the draft's record: the position of the
/// last entry whose region is the node's own region or a region around it (a note records the region
/// its primitives touched, and a node an edit made inside a branch is under the region the note
/// names; the walk up is the one `touchedRegions` makes when it decides which regions a commit
/// answers for). 0 when no entry names a position -- a record written by a caller that did not know
/// where its edit stood says nothing rather than pointing at a place it made up.
uint64_t editOriginOf(
    const EditNote *edits, size_t editCount, const GCGraph &graph,
    const CommitViolation &violation) {
    if (edits == nullptr || editCount == 0) {
        return 0;
    }
    for (const gc_node_ref_t node : {violation.second, violation.first}) {
        if (node == kInvalidNodeRef || graph.node(node) == nullptr) {
            continue;
        }
        uint32_t region = graph.nodeRegion(node);
        for (uint32_t steps = 0; steps <= graph.regionCount(); ++steps) {
            for (size_t i = editCount; i-- > 0;) {
                const EditNote &note = edits[i];
                if (note.origin != 0 && note.region == region) {
                    return note.origin;
                }
            }
            if (region == 0 || region >= graph.regionCount()) {
                break;
            }
            const GCRegion *const one = graph.region(region);
            if (one == nullptr || one->parent == region) {
                break;
            }
            region = one->parent;
        }
    }
    return 0;
}

} // namespace

std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> unorderedOrderPairsIn(
    const ResourceOwner &owner, const GCGraph &graph, std::span<const gc_node_ref_t> scope) {
    FootprintWalk walk(owner);
    Resolver resolver(owner, [&walk](const camel::graph::Graph *callee) {
        return walk.run(callee);
    });
    const NodeAccessTable table(graph, resolver);
    std::vector<UnorderedPair> pairs;
    forEachUnorderedPair(
        graph,
        table,
        scope,
        [&pairs](
            gc_node_ref_t /*standsFirst*/,
            gc_node_ref_t /*standsSecond*/,
            gc_node_ref_t first,
            gc_node_ref_t second,
            const ResourceConflict &) {
            pairs.push_back(unorderedPairKey(first, second));
            return true;
        });
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    return pairs;
}

std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
orderStandingPair(const GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    const std::vector<std::pair<uint32_t, gc_node_ref_t>> standsA = orderStandsOf(graph, a);
    const std::vector<std::pair<uint32_t, gc_node_ref_t>> standsB = orderStandsOf(graph, b);
    // The chains run innermost outward: the first region of `a`'s chain that `b`'s chain also has
    // is the innermost region both are judged in. Above it the two nodes stand as the same owner of
    // the same region, so no other region can hold two different standings.
    for (const auto &[region, standsAHere] : standsA) {
        for (const auto &[regionB, standsBHere] : standsB) {
            if (regionB != region) {
                continue;
            }
            if (standsAHere == standsBHere) {
                return std::nullopt;
            }
            return std::pair{standsAHere, standsBHere};
        }
    }
    return std::nullopt;
}

bool roundConflictsWithItself(
    const camel::core::sem::ResourceModifiers &modifiers, camel::core::sem::AccessMode mode,
    bool resultUsed) {
    // The pair a repetition asks about is one access and itself in another round: the pair rule's
    // question asked once (evaluation 6.9, 9). A read never conflicts; a write conflicts unless
    // its resource lets two such writes cross each other (`unordered`); an atomic update whose
    // answer the program reads conflicts with itself even then, because the answer is the state
    // before the update and a reader can tell which round ran first.
    return camel::core::sem::accessesConflict(
        modifiers,
        mode,
        resultUsed,
        modifiers,
        mode,
        resultUsed);
}

namespace {

/// What the rounds of `owner` do with the resources: whether any access of the regions it owns
/// writes, and whether any of them conflicts with itself in another round.
struct RoundsReading {
    bool writes    = false;
    bool conflicts = false;
};

RoundsReading
readRounds(const ResourceOwner &programOwner, const GCGraph &graph, gc_node_ref_t owner) {
    RoundsReading reading;
    FootprintWalk walk(programOwner);
    Resolver resolver(programOwner, [&walk](const camel::graph::Graph *callee) {
        return walk.run(callee);
    });
    const NodeAccessTable table(graph, resolver);
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.node(ref) == nullptr) {
            continue;
        }
        const uint32_t region = judgedRegionOf(graph, graph.nodeRegion(ref));
        if (region == 0 || region >= graph.regionCount()) {
            continue;
        }
        const GCRegion *one = graph.region(region);
        if (one == nullptr || one->owner != owner) {
            continue;
        }
        if (one->kind != GCRegionKind::EachBody && one->kind != GCRegionKind::EachCond &&
            one->kind != GCRegionKind::EachKey) {
            continue;
        }
        for (const NodeAccess &access : table.of(ref).accesses) {
            reading.writes = reading.writes || sem::writes(access.mode);
            if (roundConflictsWithItself(access.modifiers, access.mode, table.resultUsed(ref))) {
                reading.conflicts = true;
            }
        }
        // A function value's write is behind it, on its own graph: the same answer the commit's
        // refusal gives, read here without a message (the compiler asks this one to choose a
        // shape).
        const GCGraph *callee = calleeGraphOf(programOwner, graph, ref);
        if (callee != nullptr) {
            const GraphFootprint footprint = walk.run(callee);
            for (const sem::ResourceAccess &access : footprint.accesses) {
                reading.writes = reading.writes || sem::writes(access.mode);
            }
            if (footprintWrites(footprint)) {
                reading.writes    = true;
                reading.conflicts = true;
            }
        }
    }
    return reading;
}

} // namespace

bool roundsConflict(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t roundOwner) {
    return readRounds(owner, graph, roundOwner).conflicts;
}

bool roundsOverlap(const ResourceOwner &owner, const GCGraph &graph, gc_node_ref_t roundOwner) {
    const RoundsReading reading = readRounds(owner, graph, roundOwner);
    return reading.writes && !reading.conflicts;
}

EachFamilyPlacement eachFamilyPlacement(const GCGraph &graph, uint32_t region) {
    // An EACH says its rounds have no order among them -- whoever wrote it and whichever words --
    // so every node inside it is in a place two rounds share with nothing that orders them, and its
    // condition runs in every round too. Which part it is in is kept: the two questions asked of
    // this answer want different parts (the header says which and why).
    for (uint32_t steps = 0;
         region != 0 && region < graph.regionCount() && steps <= graph.regionCount();
         ++steps) {
        const GCRegion *one = graph.region(region);
        if (one == nullptr) {
            break;
        }
        if (one->kind == GCRegionKind::EachBody) {
            return EachFamilyPlacement{.region = region, .part = EachFamilyPart::Body};
        }
        if (one->kind == GCRegionKind::EachCond || one->kind == GCRegionKind::EachKey) {
            return EachFamilyPlacement{.region = region, .part = EachFamilyPart::Condition};
        }
        if (isControlRegionKind(one->kind)) {
            break;
        }
        region = one->parent;
    }
    return EachFamilyPlacement{};
}

std::optional<CommitViolation> atomicPlacementViolation(const GCGraph &graph) {
    const std::optional<AtomicPlacement> placed = atomicRegionOutsideEachBody(graph);
    if (!placed) {
        return std::nullopt;
    }
    const GCRegion *record = graph.region(placed->region);
    return CommitViolation{
        .check  = CommitCheck::AtomicPlacement,
        .graph  = &graph,
        .first  = kInvalidNodeRef,
        .second = kInvalidNodeRef,
        .origin = record != nullptr ? record->origin : 0,
        .text   = std::format(
            "graph '{}' holds an `Atomic` region (#{}) that is not in the body of an each-family "
            "node: `do atomic` is a property of the rounds of an `each` or `each arrived` body "
            "(docs/design/evaluation/concurrency.cn.md 4), so the locks this region names belong "
            "to those rounds, "
            "and no round of this graph takes them",
            graph.name(),
            placed->region),
    };
}

/// What a graph's own type declares about what it may reach, as one line a reader can compare: the
/// clause the analysis spells, "nothing" for a clause that covers nothing, and a phrase for a type
/// that states no clause at all (which covers everything -- `effectBeyondDeclaration` passes over
/// those). A commit compares the two it holds -- the graph it started from and the graph it
/// publishes -- because the signature is the other side of the containment comparison: a body does
/// not have to move for the comparison to stop holding.
std::string declaredEffectText(const GCGraph &graph) {
    const auto *type = graph.funcType();
    if (type == nullptr) {
        return std::string("nothing");
    }
    const sem::ResourceSignature &declared = type->resources();
    if (declared.mode != sem::ResourceSignature::Mode::Concrete) {
        return std::string("no clause, which covers everything");
    }
    if (declared.ambient.empty() && declared.params.empty() && declared.captures.empty() &&
        declared.anyOf.empty() && !declared.external) {
        return std::string("nothing");
    }
    return sem::toString(declared);
}

/// The two walks of one commit (see `CommitCheckWalks` in resources.h): the program the commit
/// publishes and, when the commit has a before side, the program the graphs it started from belong
/// to. Built once per commit, on the first question that needs one, and asked for every graph the
/// commit changed -- a commit whose questions all return before a walk is needed builds none, which
/// is the work it did before.
struct CommitCheckWalks::Impl {
    Impl(const ResourceOwner &program, const ResourceOwner *beforeProgram)
        : programOwner(program), beforeOwner(beforeProgram != nullptr ? *beforeProgram : program) {}

    FootprintWalk &walks() {
        if (!walk) {
            walk.emplace(programOwner);
            resolver.emplace(programOwner, [this](const camel::graph::Graph *callee) {
                return walk->run(callee);
            });
        }
        return *walk;
    }

    FootprintWalk &walksBefore() {
        if (!beforeWalk) {
            beforeWalk.emplace(beforeOwner);
            beforeResolver.emplace(beforeOwner, [this](const camel::graph::Graph *callee) {
                return beforeWalk->run(callee);
            });
        }
        return *beforeWalk;
    }

    ResourceOwner programOwner;
    ResourceOwner beforeOwner;
    std::optional<FootprintWalk> walk;
    std::optional<Resolver> resolver;
    std::optional<FootprintWalk> beforeWalk;
    std::optional<Resolver> beforeResolver;
};

CommitCheckWalks::CommitCheckWalks(const ResourceOwner &program, const ResourceOwner *beforeProgram)
    : impl_(std::make_unique<Impl>(program, beforeProgram)) {}

CommitCheckWalks::~CommitCheckWalks() = default;

std::optional<CommitViolation> commitViolation(
    const ResourceOwner &program, const GCGraph &graph, std::span<const gc_node_ref_t> made,
    std::span<const gc_node_ref_t> changed, const GCGraph *before,
    const ResourceOwner *beforeProgram, bool asksEffects, bool asksOrder, const EditNote *edits,
    size_t editCount, CommitCheckWalks *walks, const camel::core::type::FunctionType *declaration,
    bool declarationStated) {
    // The tier first, and before any resolver runs: docs/design/evaluation/effect-facts.cn.md 4's
    // table decides which of the six checks a commit is asked, and what decides that is which edit
    // the draft used -- read off the draft's edit record (`GraphDraft::editTier`) and not derived
    // from "did it make a node". A record that names only the edits which keep both promises --
    // `replace`, `erase`, `eval`, `order` and the two signature edits -- owes no answer about
    // either, and a rewrite whose only interface is the graph module pays one size check per graph
    // and nothing else. A record that names `inline` or a kernel primitive is asked both, because
    // those can have changed them.
    // The signature side of the containment comparison, read off the two types the commit holds.
    // Neither list below can see it: a draft that republishes a graph under another type makes no
    // node and adds no access, and the body does not have to move for a narrowed signature to
    // leave it outside. Any change of the clause asks the effect question by itself, and a narrowed
    // one is refused where the body already reaches past the new clause.
    const bool signatureChanged =
        before != nullptr && declaredEffectText(*before) != declaredEffectText(graph);
    // Which side moved, said in the refusal itself: the access is the one the sentence already
    // names, and this is the clause that stopped covering it. Both branches that answer the effect
    // question go through here, so a signature that moved is named whether the commit also made a
    // node or only republished the graph under another type.
    // The edit that made the node the reading names, read off the draft's record: the commit is what
    // refuses, and the node it refuses about may be one an edit put there rather than one the
    // program's text wrote. The diagnostic then carries both positions -- the node's (`origin`) and
    // the edit's (`editOrigin`) -- which is design 8.3's "which step of the block made it".
    const auto withEditOrigin = [&](CommitViolation violation) {
        violation.editOrigin = editOriginOf(edits, editCount, graph, violation);
        return violation;
    };
    const auto withSignatureNote = [&](CommitViolation violation) {
        if (signatureChanged) {
            violation.text += std::format(
                "; the graph's signature changed at this commit: it declared {} and now declares "
                "{}",
                declaredEffectText(*before),
                declaredEffectText(graph));
        }
        return withEditOrigin(violation);
    };
    // The block's declaration is a claim about the function the block publishes, not about what the
    // edit did: a block that edits nothing still publishes a function and still answers for it, so
    // the declaration's questions are owed whenever the block stated one (design `graph-editing` 2
    // and 8). The commit's own questions stay what the edit's tier asks; the declaration adds its
    // own on top, and never takes the place of one.
    const bool asksDeclaration = declaration != nullptr && declarationStated;

    if (!asksEffects && !asksOrder) {
        if (!signatureChanged && !asksDeclaration) {
            return std::nullopt;
        }
        asksEffects = true;
    }
    // One walk for the whole question: each callee's footprint is a finished fixpoint. The walks
    // are the commit's when its caller shares them across the graphs it changed
    // (`CommitCheckWalks`) and this call's own otherwise -- the reading is the same, the difference
    // is whether the fixpoints under it are collected once per graph or once per commit.
    std::unique_ptr<CommitCheckWalks> ownWalks;
    if (walks == nullptr) {
        ownWalks = std::make_unique<CommitCheckWalks>(program, beforeProgram);
        walks    = ownWalks.get();
    }
    FootprintWalk &walk = walks->impl_->walks();
    const NodeAccessTable table(graph, *walks->impl_->resolver);
    if (changed.empty() && !addsAnAccess(table, made) && !signatureChanged && !asksDeclaration) {
        return std::nullopt;
    }
    // A graph a commit starts from is the compiler's own product: the front end built it, or a
    // commit published it after answering for it. The front end orders every conflicting pair it
    // builds, and the edit kinds the tier leaves unasked are the ones that cannot break that order
    // (the empty cells of docs/design/evaluation/effect-facts.cn.md 4's table are theorems), so the
    // order question is one question for both halves of a commit: the pairs the regions it touched
    // carry are judged as they stand, and the graph it started from is not read for them.
    //
    // The effect half cannot answer that way, and it is not answered that way. A graph whose body
    // already reaches past its own signature is one the front end accepted beyond its type. No
    // program writes that: it is a defect of the compiler, and it is reported as an internal error
    // instead of being stepped over. Stepping over it was worse than it sounds: the effect question
    // about the edited graph was then not asked at all, so an edit that added reach on a graph
    // nobody vouches for went unreported, and the skip looked like an answer.
    if (!changed.empty() && before != nullptr) {
        // The graph it started from, read in the program that published it: a call's footprint is
        // the callee's declared clause, and this commit is publishing new declarations for the
        // callees it rewrote. Reading `before` against them would measure the old body through a
        // promise it was never published under, and report the graph as beyond a type it satisfied
        // (the measurement constraint: `tiles` widens a callee and its caller in one commit).
        const ResourceOwner &beforeIn = beforeProgram != nullptr ? *beforeProgram : program;
        // The before side's walks are the commit's too (built for `beforeProgram`, or for this
        // program when the commit has no other one): one per commit, not one per graph.
        FootprintWalk &beforeWalk = walks->impl_->walksBefore();
        const NodeAccessTable beforeTable(*before, *walks->impl_->beforeResolver);
        // The effect half: the two readings of it (what the graph it started from declared, and
        // what the graph it publishes declares) are one question, so the record answers for them
        // together. A record that does not owe it asks neither -- today no edit but `inline` and a
        // primitive can change what the body reaches, and a named edit's nodes are not in `changed`
        // at all, so the skip is the one the table has always made.
        if (asksEffects) {
            if (const auto beforeBeyond = effectBeyondDeclaration(
                    beforeIn,
                    *before,
                    beforeWalk,
                    beforeTable,
                    EffectReader::BeforeTheEdit)) {
                throw GraphBeforeEditBeyondType(
                    std::format(
                        "the graph '{}' a commit was asked to edit already reached past the type "
                        "its "
                        "own "
                        "signature declares, before the edit: {}",
                        before->name(),
                        beforeBeyond->text));
            }
            // The order of the questions is the order of the promises: the commit first answers
            // for the edit -- the published body against the type the graph itself declares, which
            // is the function that was opened -- and only a commit that passed that is asked the
            // question the block's declaration adds (`DeclaredEffect`): the body against the type
            // the block's position wrote. The first reading is not the declaration's and the
            // declaration's is not the first: a body that reaches past the function it was opened
            // on is a broken edit whatever the block declares, and a body within it may still
            // reach past a narrower declaration.
            if (auto effect = effectBeyondDeclaration(
                    program,
                    graph,
                    walk,
                    table,
                    EffectReader::Publishing)) {
                return withSignatureNote(*effect);
            }
            if (declaration != nullptr) {
                if (auto effect = effectBeyondDeclaration(
                        program,
                        graph,
                        walk,
                        table,
                        EffectReader::Publishing,
                        declaration,
                        /*asDeclaration=*/true)) {
                    return withSignatureNote(*effect);
                }
            }
        }
    } else if (asksEffects) {
        if (auto effect =
                effectBeyondDeclaration(program, graph, walk, table, EffectReader::Publishing)) {
            return withSignatureNote(*effect);
        }
        if (declaration != nullptr) {
            if (auto effect = effectBeyondDeclaration(
                    program,
                    graph,
                    walk,
                    table,
                    EffectReader::Publishing,
                    declaration,
                    /*asDeclaration=*/true)) {
                return withSignatureNote(*effect);
            }
        }
    }
    if (!asksOrder) {
        return std::nullopt;
    }
    // The order reading answers for the regions the commit touched, and judges a pair when one side
    // stands for a node it touched: the nodes it made and the nodes it changed in place are the
    // same question there, and an in-place edit answers for its node's region like a splice does.
    std::vector<gc_node_ref_t> scope(made.begin(), made.end());
    scope.insert(scope.end(), changed.begin(), changed.end());
    // A write in an EACH body is not refused here: the repetition says its rounds have no order
    // among them, so a write to a shared resource is the program's own statement that every round
    // makes it -- there is no order the commit could ask for that the words do not deny.
    return orderIncomplete(program, graph, table, scope);
}

bool commitAddsAccess(
    const ResourceOwner &program, const GCGraph &graph, std::span<const gc_node_ref_t> made) {
    if (made.empty()) {
        return false;
    }
    FootprintWalk walk(program);
    Resolver resolver(program, [&walk](const camel::graph::Graph *callee) {
        return walk.run(callee);
    });
    const NodeAccessTable table(graph, resolver);
    return addsAnAccess(table, made);
}

/// Which diagnostic a refused commit is: the one reading the value the graph module answers and the
/// report a pass records both take (resources.h), so the same refusal cannot be two diagnostics.
core::error::RuntimeDiag commitViolationDiag(const CommitViolation &violation) {
    switch (violation.check) {
    case CommitCheck::Effect:
        return core::error::RuntimeDiag::PassEffectBeyondType;
    case CommitCheck::Order:
        return core::error::RuntimeDiag::PassEffectOrder;
    case CommitCheck::DeclaredSignature:
        return core::error::RuntimeDiag::DeclaredSignatureMismatch;
    case CommitCheck::DeclaredEffect:
        return core::error::RuntimeDiag::DeclaredEffectExceeded;
    case CommitCheck::AtomicPlacement:
        return core::error::RuntimeDiag::PassAtomicOutsideEachBody;
    }
    return core::error::RuntimeDiag::PassEffectBeyondType;
}

std::string commitViolationMessage(const std::string &site, const CommitViolation &violation) {
    // No sink: the builder words the message and stores nothing (diagnostics.h, `commit`), which is
    // what a commit answering a value needs.
    return core::error::DiagnosticBuilder::of(commitViolationDiag(violation))
        .commit(site, violation.text)
        .message;
}

/// Records the refusal as the diagnostic both commit paths carry. It is here, next to the reading,
/// so that a pass and the graph module's `commit` cannot each answer "which diagnostic is a refused
/// commit" differently. The caller still stops: a recorded diagnostic is a report, not a control
/// flow.
void reportCommitViolation(
    const std::shared_ptr<camel::core::context::Context> &ctx, const std::string &site,
    const CommitViolation &violation) {
    if (ctx == nullptr) {
        return;
    }
    const core::error::RuntimeDiag which = commitViolationDiag(violation);
    auto diag = ctx->rtmDiags()->of(which);
    if (violation.origin != 0) {
        diag.atOrigin(violation.origin);
    }
    // Where the edit that put the node there was written, when the draft's record knows: the node's
    // own position says what the refused graph has, and this says which edit made it (design 8.3).
    // Nothing is attached when no note carries a position -- a record that does not know where its
    // edit stood says nothing rather than pointing at the node again under another name.
    if (violation.editOrigin != 0) {
        diag.relatedOrigin(violation.editOrigin, "the edit that made this node was made here");
    }
    diag.commit(site, violation.text);
}

// ---- The clause of a function value at an operand ----------------------------------------------
//
// One reading for the two ways a node's accesses come from a function value: a higher-order
// operator's function operand (the declaration names where it is), and the value a call node calls
// (its first `with` input). Both find the value behind the gates the graph put in front of it, and
// both ask `core::functionValueClauseAt` for the clause, the base its `with` parameters land at and
// how many there are, so the runtime footprint and the effect summary cannot disagree.

core::FunctionValueClause clauseOfOperand(
    const camel::graph::Graph &graph, gc_node_ref_t node, const core::sem::ResourceBinding &where) {
    if (where.kind != core::sem::ResourceBinding::Kind::Norm &&
        where.kind != core::sem::ResourceBinding::Kind::With) {
        return core::FunctionValueClause{};
    }
    const camel::graph::GraphView &view = graph.view();
    const auto operands                 = where.kind == core::sem::ResourceBinding::Kind::Norm
                                              ? view.inputs(node, camel::graph::PortGroup::Normal)
                                              : view.inputs(node, camel::graph::PortGroup::Context);
    if (size_t(where.index) >= operands.size()) {
        return core::FunctionValueClause{};
    }
    const gc_node_ref_t value = valueBehindGatesOfView(view, operands[where.index]);
    return core::functionValueClauseAt(
        functionTypeOfValue(graph, value),
        where.kind,
        size_t(where.index));
}

core::FunctionValueClause clauseOfCall(const camel::graph::Graph &graph, gc_node_ref_t node) {
    const camel::graph::GraphView &view = graph.view();
    const auto with                     = view.inputs(node, camel::graph::PortGroup::Context);
    if (with.empty()) {
        return core::FunctionValueClause{};
    }
    const gc_node_ref_t value = valueBehindGatesOfView(view, with[0]);
    return core::functionValueClauseAt(
        functionTypeOfValue(graph, value),
        core::sem::ResourceBinding::Kind::With,
        0);
}

// The frozen-graph forms stay for the callers that hold a GCGraph and ask through the public
// interface; they read through the same view as the generic ones above.
size_t declaredWithPorts(const GCGraph &graph) {
    return declaredWithPorts(static_cast<const camel::graph::Graph &>(graph));
}

std::optional<PortPlacement> portPlacement(const GCGraph &graph, gc_node_ref_t ref) {
    return portPlacement(static_cast<const camel::graph::Graph &>(graph), ref);
}

core::FunctionValueClause
clauseOfOperand(const GCGraph &graph, gc_node_ref_t node, const core::sem::ResourceBinding &where) {
    return clauseOfOperand(static_cast<const camel::graph::Graph &>(graph), node, where);
}

core::FunctionValueClause clauseOfCall(const GCGraph &graph, gc_node_ref_t node) {
    return clauseOfCall(static_cast<const camel::graph::Graph &>(graph), node);
}

} // namespace camel::runtime
