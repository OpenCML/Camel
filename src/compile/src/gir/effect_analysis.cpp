// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The effect analysis of a built program: what each body reaches, what is effectful, what an
 * atomic block locks, and the read-only facts the builder, the diagnostics and the ordering ask
 * for. One analysis belongs to one import-graph component; its members' builders reach it through
 * the component's leader, and what another component reads is published on the program's tables.
 */
#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/sequence_use.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"
#include "camel/core/type/text.h"
#include "camel/execute/entry_args.h"
#include "camel/graph/draft_view.h"
#include "camel/graph/graph_placement.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/region_roots.h"
#include "camel/runtime/resources.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"
#include "graph/node_kind_table.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

Builder::EffectAnalysis::EffectAnalysis(ProgramState &program)
    : effectfulGraphs_(program.effectfulGraphs_),
      freelyArrangedGraphs_(program.freelyArrangedGraphs_),
      bodyFactsGraphs_(program.bodyFactsGraphs_), unitFootprints_(program.unitFootprints_),
      unitGroupOf_(program.unitGroupOf_) {}

namespace {

using sem::AccessMode;
using sem::ResourceClass;
using sem::ResourceSignature;

/// Adds one class-any reading to a reach: one entry per class, the modes united.
void addAnyUse(std::vector<sem::AnyUse> &uses, ResourceClass cls, AccessMode mode) {
    auto found = std::find_if(uses.begin(), uses.end(), [&](const sem::AnyUse &own) {
        return own.cls == cls;
    });
    if (found == uses.end()) {
        uses.push_back({cls, mode});
    } else {
        found->mode = sem::uniteAccess(found->mode, mode);
    }
}

void sortAnyUses(std::vector<sem::AnyUse> &uses) {
    std::sort(uses.begin(), uses.end(), [](const sem::AnyUse &left, const sem::AnyUse &right) {
        return static_cast<uint8_t>(left.cls) < static_cast<uint8_t>(right.cls);
    });
}

// What two readings of one body amount to: a resource either of them reaches is reached. The mode
// widens the same way, and the parameter and ambient uses keep the wider access.
ResourceSignature uniteReach(const ResourceSignature &a, const ResourceSignature &b) {
    ResourceSignature united = a;
    for (const auto &use : b.params) {
        const auto found =
            std::find_if(united.params.begin(), united.params.end(), [&](const auto &other) {
                return other.index == use.index && other.cls == use.cls && other.name == use.name;
            });
        if (found == united.params.end()) {
            united.params.push_back(use);
            continue;
        }
        // Two readings of one resource of one parameter are one use, with the wider mode; a use of
        // another class or another resource is another entry (one parameter can carry more than
        // one resource: the place, and what a `var` cell holds).
        found->mode = sem::uniteAccess(found->mode, use.mode);
    }
    for (const auto &use : b.ambient) {
        const auto found =
            std::find_if(united.ambient.begin(), united.ambient.end(), [&](const auto &other) {
                return other.name == use.name;
            });
        if (found == united.ambient.end()) {
            united.ambient.push_back(use);
            continue;
        }
        found->mode      = sem::uniteAccess(found->mode, use.mode);
        found->modifiers = sem::uniteModifiers(found->modifiers, use.modifiers);
    }
    united.captures.insert(united.captures.end(), b.captures.begin(), b.captures.end());
    for (const sem::AnyUse &use : b.anyOf) {
        addAnyUse(united.anyOf, use.cls, use.mode);
    }
    if (b.anyResource.has_value()) {
        // `*` is every resource: two readings of one body amount to the wider of the two
        // promises (`uses *` and `uses var *` together are the read-modify-write).
        united.anyResource = united.anyResource.has_value()
                                 ? sem::uniteAccess(*united.anyResource, *b.anyResource)
                                 : b.anyResource;
    }
    united.external = united.external || b.external;
    // The capability is united the way `external` is: a reading of the body that reaches the
    // spelling makes the whole body reach it, whichever round found it (design principles 10.4).
    united.spelling = united.spelling || b.spelling;
    std::sort(united.params.begin(), united.params.end(), [](const auto &left, const auto &right) {
        if (left.index != right.index) {
            return left.index < right.index;
        }
        if (left.cls != right.cls) {
            return static_cast<int>(left.cls) < static_cast<int>(right.cls);
        }
        return left.name < right.name;
    });
    std::sort(
        united.ambient.begin(),
        united.ambient.end(),
        [](const auto &left, const auto &right) { return left.name < right.name; });
    std::sort(united.captures.begin(), united.captures.end());
    united.captures.erase(
        std::unique(united.captures.begin(), united.captures.end()),
        united.captures.end());
    sortAnyUses(united.anyOf);
    return united;
}

/// Whether a value of this type can hold a function value: `typeCarriesFunction` in
/// builder_helpers.h, which the state rule (`Builder::reportCellEscapes`) reads the same way -- a
/// body whose result can hold a function can hand a closure it made to its caller, and that is what
/// makes the cell the closure captured outlive the call.

/// The ordering key of an access through a handle the body received (design principles 3.3, handle
/// types): the handle's type when the type is a handle type, and the name the
/// body gave the value otherwise. A handle is a run-time value, so two names may be one handle, and
/// nothing in the body tells two same-typed names apart -- the accesses through them are one
/// resource's and keep the order they are written in. Two handle kinds are two handles, a
/// difference the compiler can prove, so they keep no order. A handle the body made itself is keyed
/// by its node instead (Builder::handleKeyOf): two `ref` calls are two boxes, which is another
/// difference the compiler can prove.
///
/// The key is the handle's *kind*, not its whole type. A type argument is a fact about the value a
/// handle names, not a second box: `Node<T>` and `Node` name one node, and `Draft<F>` and `Graph`
/// name one draft -- a draft "is the `Graph` handle -- the same kind, so every query and edit
/// kernel takes it as it takes a graph" (src/stdlib/graph/handle.h, `ofDraft`). Keying by the
/// mangled type told those apart, and the two accesses then kept no order: an edit block's body
/// reads the draft through `Graph` (`nodes(d)`) while the commit's signature names `Draft<F>`, so
/// the read and the commit met under two keys. Design principles 3.3 asks one resource to keep the
/// order it is written in; this is the key that makes the draft one resource.
std::string handleOrderKeyOf(const Type *type, std::string otherwise) {
    if (!sem::isHandleType(type)) {
        return otherwise;
    }
    std::string key = camel::core::type::typeMangle(type);
    // `HandleType::mangle` writes `graph.Draft_<argument>` for a draft and `graph.<Kind>` for
    // every other handle (`handle.cpp#HandleType::mangle`). A draft is the `Graph` handle it is
    // (handle.h, `ofDraft`), so its accesses and a graph's are one resource's. Nothing else is
    // folded: a `Node<T>` and a `Node` are one node for the same reason, but no rule here needs
    // them together, and merging them ordered accesses nothing asked to be ordered.
    if (key.starts_with("graph.Draft")) {
        key = "graph.Graph";
    }
    return "H" + key;
}

} // namespace

// The resource a read or a write on a handle taken from a draft is an access to. The graph module
// declares it and the compiler reads it, so both use the one name the resource layer states; an
// access is keyed by that draft rather than by the handle's value (draftKeyOf).
constexpr const char *kDraftResourceName = sem::kGraphDraftResourceName;

void Builder::EffectAnalysis::numberBodyPorts(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    const FunctionType &type) {
    const auto &draft = transaction.graph();
    // Which parameter a port is, in the numbering a call uses: `with` parameters first, then the
    // ordinary ones (a `constas` parameter is not a runtime value and has no port).
    const size_t withCount = type.withTypesCount();
    const auto withPorts   = draft.withPorts();
    const auto normPorts   = draft.normPorts();
    size_t index = 0, withAt = 0, normAt = 0;
    for (size_t i = 0; i < withCount + type.normTypesCount(); ++i) {
        const bool isWith = i < withCount;
        if (isWith) {
            if (type.withIsConstasAt(i)) {
                continue; // not a runtime parameter
            }
            if (withAt < withPorts.size()) {
                walk.ports.emplace(withPorts[withAt++], index);
            }
        } else {
            if (type.normIsConstasAt(i - withCount)) {
                continue; // not a runtime parameter
            }
            if (normAt < normPorts.size()) {
                walk.ports.emplace(normPorts[normAt++], index);
            }
        }
        ++index;
    }
    // A `with` port the type does not count is a value the function captured from the one around
    // it; so is a closure node. A use through one is not a use of a parameter of this function: it
    // is that function's resource, or a cell of this body's own frame. The
    // position is how this body's own signature names it, so that a caller holding its value can
    // read the capture back.
    for (; withAt < withPorts.size(); ++withAt) {
        walk.captured.insert(withPorts[withAt]);
        if (const auto position = host_->capturePositionOf(graph, draft.ref(withPorts[withAt]));
            position.has_value()) {
            walk.capturePositions.emplace(withPorts[withAt], *position);
        }
    }
    for (draft_node_ref_t node : draft.closureNodes()) {
        walk.captured.insert(node);
        if (const auto position = host_->capturePositionOf(graph, draft.ref(node));
            position.has_value()) {
            walk.capturePositions.emplace(node, *position);
        }
    }
}

void Builder::EffectAnalysis::addParamUse(
    BodyReach &walk, size_t index, sem::ResourceClass cls, const std::string &name,
    sem::AccessMode mode, const sem::ResourceModifiers &modifiers) {
    if (index > 0xFF) {
        // A signature numbers its parameters in one byte, so a use through the 256th parameter has
        // no way to be written down. Dropping it would measure the body as reaching less than it
        // does, and a `pure` body would pass on a use nobody recorded. Nothing here is measured
        // instead.
        walk.unplaceable = true;
        return;
    }
    ResourceSignature &out = walk.reach;
    const auto found = std::find_if(out.params.begin(), out.params.end(), [&](const auto &use) {
        return use.index == static_cast<uint8_t>(index) && use.cls == cls && use.name == name;
    });
    if (found == out.params.end()) {
        out.params.push_back(
            ResourceSignature::ParamUse{
                .index = static_cast<uint8_t>(index),
                .cls   = cls,
                .name  = name,
                .mode  = mode});
        // A signature keeps no law; the ordering reads the law of the access beside it, in step
        // with `out.params` (resources.cn.md 7: `overwriting` is a law of the write, not a word
        // of the promise a caller sees).
        walk.paramModifiers.push_back(modifiers);
        return;
    }
    // One parameter can carry more than one resource: the value handed to it is one place, and a
    // `var` parameter is read both as the cell it names and as what the cell holds (a `var` handle
    // parameter handed to a callee that declares its cell, then used as a handle). Two uses of the
    // same resource are one use, and the wider mode is the promise; a use of another class or
    // another resource is another entry, which the signature numbers by the same parameter.
    found->mode = sem::uniteAccess(found->mode, mode);
    const size_t at         = static_cast<size_t>(found - out.params.begin());
    walk.paramModifiers[at] = sem::uniteModifiers(walk.paramModifiers[at], modifiers);
}

std::optional<std::string> Builder::EffectAnalysis::moduleVariableOf(
    const runtime::GraphTransaction &transaction, draft_node_ref_t port) {
    // A capture port stands for the node it captured, which may itself be a capture port of the
    // function around: follow the chain to the cell, and ask whether it is a module's variable.
    node_handle_t at = transaction.graph().ref(port);
    for (size_t hops = 0; hops < 64; ++hops) {
        if (const auto cell = host_->moduleVariableResources_.find(at);
            cell != host_->moduleVariableResources_.end()) {
            return cell->second;
        }
        const auto origin = host_->captureOriginOf_.find(at);
        if (origin == host_->captureOriginOf_.end()) {
            return std::nullopt;
        }
        at = origin->second;
    }
    return std::nullopt;
}

void Builder::EffectAnalysis::addAmbientUse(
    BodyReach &walk, const std::string &name, sem::AccessMode mode,
    const sem::ResourceModifiers &modifiers) {
    // An `observed` resource is written for the host to show, and the write is nothing in the
    // semantics: it enters no footprint, orders nothing and makes no body impure. A read of one is
    // refused where it is called, so what reaches this point is a write and is left out.
    if (modifiers.observed && sem::writes(mode)) {
        return;
    }
    walk.touches.push_back(
        BodyReach::Touch{
            .cls       = sem::ResourceClass::Ambient,
            .name      = name,
            .mode      = mode,
            .modifiers = modifiers,
            .ambient   = true,
            .node      = walk.current});
    ResourceSignature &out = walk.reach;
    const auto found = std::find_if(out.ambient.begin(), out.ambient.end(), [&](const auto &use) {
        return use.name == name;
    });
    if (found == out.ambient.end()) {
        out.ambient.push_back(
            ResourceSignature::AmbientUse{.name = name, .mode = mode, .modifiers = modifiers});
        return;
    }
    found->mode      = sem::uniteAccess(found->mode, mode);
    found->modifiers = sem::uniteModifiers(found->modifiers, modifiers);
}

std::optional<sem::ResultAlias> Builder::EffectAnalysis::resultAliasOf(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, draft_node_ref_t id) {
    // How a node's result relates to its operands, read from what the node names: an operator's
    // declaration. A function type's signature says which resources a call promises to touch, not
    // where the result comes from or what it allocates; those are facts of the callee's graph
    // summary, which this walk does not read. A call through a value has no graph in hand: its
    // result is unknown and it may allocate. `nullopt` for a node that runs nothing -- a port, a
    // gate, a constant -- whose value is simply its own.
    const auto &draft = transaction.graph();
    const auto kind   = nodeKindOf(draft.ref(id));
    if (kind == runtime::GCNodeKind::Oper) {
        const oper_idx_ptr_t *op = graph->operTarget(draft.ref(id));
        // A call a pass wrote by URI alone records no declaration here: no operator answers for it,
        // so the value is read as its own, the answer a node that runs nothing gets just below.
        if (op == nullptr) {
            return std::nullopt;
        }
        const auto &table = camel::core::OperatorTable::instance();
        if (const auto found = table.lookup(std::string((*op)->uri())); found.has_value()) {
            if (const auto *facts = table.semantics(*found); facts != nullptr && facts->resources) {
                return facts->resources->result;
            }
        }
        // An operator that declares nothing may answer anything one of its operands holds.
        return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    }
    if (kind == runtime::GCNodeKind::Func) {
        const compile_graph_ptr_t callee = graph->funcTarget(draft.ref(id));
        if (callee == nullptr || callee->funcType() == nullptr) {
            return std::nullopt;
        }
        // A function type no longer carries where its result comes from or what it allocates:
        // those facts belong to the callee's graph summary, which this walk does not measure.
        // Keep the unknown reading; an allocation may be one.
        return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    }
    if (kind == runtime::GCNodeKind::Call) {
        // A call through a value has no graph in hand, so it has no result fact to read: the
        // result is unknown and it may allocate.
        const auto at = runtime::functionValueAt(
            host_->resourceOwner(),
            transaction.graph(),
            id,
            camel::core::sem::ResourceBinding{.kind = sem::ResourceBinding::Kind::With});
        if (!at.has_value()) {
            return std::nullopt;
        }
        return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    }
    return std::nullopt;
}

void Builder::EffectAnalysis::addDraftUseThroughHandles(
    BodyReach &walk, const runtime::GraphTransaction &transaction, sem::AccessMode mode,
    const sem::ResourceModifiers &modifiers) {
    // A handle taken from a draft is an access to the draft (`draftKeyOf`), and a body that
    // edits through a handle it computed from one of its parameters (`nodes(g)[i]` of a `g` it was
    // handed) edits the draft that parameter came from. The use is written on the parameters that
    // can hold a handle, by type, as a call that takes a handle is ordered by type: without it the
    // body measures as pure and a call of it whose result nothing reads is dropped with its edits.
    const auto &draft = transaction.graph();
    for (const auto &[port, index] : walk.ports) {
        if (!draft.alive(port)) {
            continue;
        }
        if (containsGraphHandle(valueTypeOf(nodeTypeOf(draft.ref(port))))) {
            addParamUse(
                walk,
                index,
                sem::ResourceClass::Handle,
                kDraftResourceName,
                mode,
                modifiers);
        }
    }
}

void Builder::EffectAnalysis::noteValueTouch(
    BodyReach &walk, sem::ResourceClass cls, const std::string &name, sem::AccessMode mode,
    draft_node_ref_t value, const sem::ResourceModifiers &modifiers) {
    // Only a resource that is a value with an identity can be locked by that value: a handle and
    // a foreign resource. A variable or an object is a cell of the frame, and an ambient resource
    // is noted where its name is added (addAmbientUse).
    if (cls != sem::ResourceClass::Handle && cls != sem::ResourceClass::Foreign) {
        return;
    }
    walk.touches.push_back(
        BodyReach::Touch{
            .cls       = cls,
            .name      = name,
            .mode      = mode,
            .modifiers = modifiers,
            .value     = value,
            .node      = walk.current});
}

void Builder::EffectAnalysis::handleAccessKey(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t value, std::string_view resourceName, camel::core::sem::AccessMode mode,
    const sem::ResourceModifiers &modifiers) {
    // A handle access names a value, not a parameter of this body
    // (docs/design/evaluation/resources.cn.md 1): the key is the container that value belongs to,
    // read off it (handleKeyOf), and it is read before any port test, because a handle this body
    // made itself is no port of the caller and still has to meet the other operations on the one
    // box it names. A value the walk cannot pin to one handle pushes an empty key, which the record
    // reads as reaching any resource of its class (design principles 3.3) rather than as reaching
    // nothing.
    //
    // a handle taken from a draft is an access to the draft, not to its value, so the
    // draft's one key stands here instead of the handle's (draftKeyOf). `erase(n)` inside a
    // callback and `commit(d)` beside it then name one resource and are ordered by it. The draft
    // is one resource in the body, and the access goes through no reference value of this body.
    std::string key;
    draft_node_ref_t root  = 0;
    const bool draftAccess = resourceName == kDraftResourceName;
    const bool keyed       = draftAccess ? draftKeyOf(walk, graph, transaction, value, key)
                                         : handleKeyOf(walk, graph, transaction, value, key, &root);
    walk.valueKeys.push_back(keyed ? std::move(key) : std::string());
    walk.valueModes.push_back(mode);
    walk.valueClasses.push_back(ResourceClass::Handle);
    walk.valueModifiers.push_back(modifiers);
    walk.valueRoots.push_back(
        keyed && !draftAccess ? std::optional<draft_node_ref_t>(root) : std::nullopt);
}

bool Builder::EffectAnalysis::placeOfHandedBack(
    const runtime::GraphTransaction &transaction, draft_node_ref_t value, draft_node_ref_t &place) {
    // A `var` parameter is a value handed in and handed back (design principles 3.5): what a call
    // hands back for one of its `var` arguments is the caller's own place, not a value the callee
    // made. The builder knows the place -- it is the node the call received for that argument --
    // and records it when the call is built (handedBackPlaces_), because nothing in the returned
    // value says which argument it came from: it is a part of the call's pack, and a pack part of a
    // `var` argument reads as a value made here unless it is read back as the place it is.
    //
    // Followed to the end of the chain: `g(r)` then `h(r)` hands the same place back twice, and a
    // body that reads it after either call reads the parameter.
    const auto &draft   = transaction.graph();
    draft_node_ref_t at = value;
    bool followed       = false;
    for (size_t hops = 0; hops < 64 && draft.alive(at); ++hops) {
        const auto found = host_->handedBackPlaces_.find(draft.ref(at));
        if (found == host_->handedBackPlaces_.end()) {
            break;
        }
        at       = nodeIdOf(found->second);
        followed = true;
    }
    place = at;
    return followed;
}

bool Builder::EffectAnalysis::handleKeyOf(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t value, std::string &key, draft_node_ref_t *root) {
    // The resource a handle value names (docs/design/evaluation/resources.cn.md 1: the key is the
    // handle's value). The value is followed through the nodes that only name the same handle again
    // -- a gate, a copy, and a result the operator says is the operand it was handed -- until it
    // lands on a parameter of this body, on one of its captures, or on a node that made the handle
    // itself. Two uses with one key reach one box; two uses with two keys are two references, whose
    // operations keep no order between them. A key a body received is the handle's type rather
    // than its position (handleOrderKeyOf): two same-typed names may name one box, and the body
    // cannot prove they do not.
    const auto &draft = transaction.graph();
    std::unordered_set<draft_node_ref_t> seen;
    while (draft.alive(value) && seen.insert(value).second) {
        if (const auto port = walk.ports.find(value); port != walk.ports.end()) {
            key = handleOrderKeyOf(nodeTypeOf(draft.ref(value)), std::format("p{}", port->second));
            if (root != nullptr) {
                *root = value;
            }
            return true;
        }
        if (walk.captured.contains(value)) {
            const auto at = walk.capturePositions.find(value);
            if (at == walk.capturePositions.end()) {
                return false;
            }
            key = handleOrderKeyOf(
                nodeTypeOf(draft.ref(value)),
                std::format("c{}", static_cast<unsigned>(at->second)));
            if (root != nullptr) {
                *root = value;
            }
            return true;
        }
        const node_handle_t node = draft.ref(value);
        if (nodeGraphOf(node) != graph) {
            // A value of a graph around this one: this body holds it in a capture port of its own.
            const node_handle_t port = host_->capturedCellIn(graph, node);
            const auto at =
                port == nullptr ? std::optional<uint8_t>() : host_->capturePositionOf(graph, port);
            if (!at.has_value()) {
                return false;
            }
            key =
                handleOrderKeyOf(nodeTypeOf(port), std::format("c{}", static_cast<unsigned>(*at)));
            if (root != nullptr) {
                *root = nodeIdOf(port);
            }
            return true;
        }
        const auto kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Gate || isCopyNode(node)) {
            const auto in = draft.normInputsOf(value);
            if (in.empty()) {
                return false;
            }
            value = in[0];
            continue;
        }
        // A value handed back for a `var` argument is the argument's place (a `var` parameter is a
        // value handed in and handed back): the box it names is the caller's, so the key is the
        // parameter's, not a key of a box the body made (placeOfHandedBack).
        if (draft_node_ref_t place = 0; placeOfHandedBack(transaction, value, place)) {
            value = place;
            continue;
        }
        const auto alias = resultAliasOf(graph, transaction, value);
        if (alias.has_value()) {
            if (alias->kind == sem::ResultAlias::Kind::Same ||
                alias->kind == sem::ResultAlias::Kind::View) {
                const auto in = draft.normInputsOf(value);
                if (alias->operand >= in.size()) {
                    return false;
                }
                value = in[alias->operand];
                continue;
            }
            if (alias->kind != sem::ResultAlias::Kind::Fresh) {
                // The result may be a value one of its operands holds, so this cannot say which
                // one handle it names.
                return false;
            }
        }
        key = std::format("h{}", static_cast<unsigned>(value));
        if (root != nullptr) {
            *root = value;
        }
        return true;
    }
    return false;
}

bool Builder::EffectAnalysis::draftKeyOf(
    BodyReach &, DraftGraphBuilder *, const runtime::GraphTransaction &, draft_node_ref_t,
    std::string &key) {
    // "a read or a write on a handle taken from a draft is an access to the draft" --
    // so the resource is the draft, and one body has one draft it speaks of. Keying the access by
    // the handle's value instead (the `h<value>` `handleKeyOf` gives) made `erase(n)` inside a
    // callback and `commit(d)` beside it two resources: the draft was committed before the
    // callback's edit ran, and `graph.erase` answered "the draft was committed or aborted already"
    // that way. The handle a statement took from the draft
    // is a node handle, and which draft it came from cannot be proved once it has been through a
    // callback parameter, so the one key stands for the draft of this body. Two drafts open in one
    // body are then read as one: that is the conservative side (an order edge added, never one
    // dropped), the side an undeclared operator already takes.
    key = "d";
    return true;
}

void Builder::EffectAnalysis::recordNodeResources(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t id, const runtime::NodeResources &read) {
    const auto &draft   = transaction.graph();
    const auto previous = walk.current;
    walk.current        = id;
    const auto process  = [&](const runtime::NodeAccess &access) {
        if (access.global) {
            // The "global" reading: the `*` entry of a callee's clause, or the conservative reading
            // of an operator that declares nothing (`[*, var *]`). It names no class and no
            // resource, so the reach carries it as the one `anyResource` promise, with the access
            // the reading gave it: a call of `uses var *` writes every resource and is not a read
            // of every one.
            walk.reach.anyResource = walk.reach.anyResource.has_value()
                                         ? sem::uniteAccess(*walk.reach.anyResource, access.mode)
                                         : std::optional<sem::AccessMode>(access.mode);
            walk.reach.external = true;
            return;
        }
        if (read.unknownAll && (access.anyValue || access.open)) {
            return;
        }
        if (access.anyValue) {
            if (access.open) {
                addAnyUse(walk.openCallbackReach.anyOf, access.resource.cls, access.mode);
            } else {
                addAnyUse(walk.reach.anyOf, access.resource.cls, access.mode);
            }
            return;
        }
        if (access.resource.cls == sem::ResourceClass::Ambient) {
            addAmbientUse(walk, access.resource.name, access.mode, access.modifiers);
            return;
        }
        draft_node_ref_t operand = access.value;
        if (operand == runtime::kInvalidNodeRef) {
            addAnyUse(walk.reach.anyOf, access.resource.cls, access.mode);
            return;
        }
        if (draft_node_ref_t place = 0; placeOfHandedBack(transaction, operand, place)) {
            operand = place;
        }
        if (access.resource.cls == sem::ResourceClass::Handle) {
            handleAccessKey(
                walk,
                graph,
                transaction,
                operand,
                access.resource.name,
                access.mode,
                access.modifiers);
        }
        if (access.resource.cls == sem::ResourceClass::Variable &&
            !walk.captured.contains(operand)) {
            std::string key;
            draft_node_ref_t root = 0;
            const bool keyed      = handleKeyOf(walk, graph, transaction, operand, key, &root);
            walk.valueKeys.push_back(keyed ? std::move(key) : std::string());
            walk.valueModes.push_back(access.mode);
            walk.valueClasses.push_back(ResourceClass::Variable);
            walk.valueModifiers.push_back(access.modifiers);
            walk.valueRoots.push_back(keyed ? std::optional<draft_node_ref_t>(root) : std::nullopt);
            return;
        }
        noteValueTouch(
            walk,
            access.resource.cls,
            access.resource.name,
            access.mode,
            operand,
            access.modifiers);
        if (walk.captured.contains(operand)) {
            if (const auto variable = moduleVariableOf(transaction, operand);
                variable.has_value()) {
                addAmbientUse(walk, *variable, access.mode, access.modifiers);
                return;
            }
            if (const auto position = walk.capturePositions.find(operand);
                position != walk.capturePositions.end()) {
                walk.reach.captures.push_back(position->second);
                return;
            }
            if (nodeGraphOf(draft.ref(operand)) != graph) {
                walk.unplaceable = true;
            }
            return;
        }
        const auto port = walk.ports.find(operand);
        if (port == walk.ports.end()) {
            if (access.resource.cls == sem::ResourceClass::Handle &&
                access.resource.name == kDraftResourceName) {
                addDraftUseThroughHandles(walk, transaction, access.mode, access.modifiers);
            }
            return;
        }
        addParamUse(
            walk,
            port->second,
            access.resource.cls,
            access.resource.name,
            access.mode,
            access.modifiers);
    };
    for (const std::string &what : read.unknown) {
        walk.unknown.push_back({.node = id, .what = what});
    }
    walk.reach.spelling = walk.reach.spelling || read.spelling;
    if (read.usedOpenCallback) {
        walk.usedOpenCallback = true;
    }
    if (read.unknownAll) {
        if (read.unknownOpen && read.usedOpenCallback) {
            // Handing an open function argument: the runtime's argument sink (`openCallback`)
            // replaces the callee's unknown classes with the argument's and marks the reading, and
            // reading it as the four classes it wrote is answered the same way by the walker
            // (`openCallbackReach`), so both sides say the same.
            for (const sem::ResourceClass cls :
                 {sem::ResourceClass::Object,
                  sem::ResourceClass::Foreign,
                  sem::ResourceClass::Ambient,
                  sem::ResourceClass::Handle}) {
                addAnyUse(walk.openCallbackReach.anyOf, cls, sem::AccessMode::ReadModifyWrite);
            }
            walk.openCallbackReach.external = true;
        } else if (
            read.unknownOpen && graph->funcType() != nullptr &&
            camel::core::type::hasOpenFunctionParameter(graph->funcType())) {
            // A call through a value that names no clause in a body that has an open function slot
            // of its own: the runtime reads it as the caller's open callback ("the value is the
            // caller's open callback, so what it reaches is the caller's count and not this body's
            // promise"). It joins the open-callback reach, which the body's own part does not
            // include, and is named the way the walker names what it cannot name: `Unknown`, with
            // an effect outside the program not ruled out.
            addAnyUse(
                walk.openCallbackReach.anyOf,
                sem::ResourceClass::Unknown,
                sem::AccessMode::ReadModifyWrite);
            walk.openCallbackReach.external = true;
        } else {
            // The runtime's walk reads what it cannot name as one class, `Unknown`, with an effect
            // outside the program not ruled out (a call through a value whose type promises
            // nothing, an open stream's pull): the room for one class the clause language has no
            // word for, not a sum of four. A signature that wrote the four named classes instead
            // was refused against the very footprint it was measured from.
            addAnyUse(
                walk.reach.anyOf,
                sem::ResourceClass::Unknown,
                sem::AccessMode::ReadModifyWrite);
            walk.reach.external = true;
        }
    }
    if (read.external && !read.openExternal && !read.unknownOpen) {
        walk.reach.external = true;
    }
    if (read.openExternal || (read.unknownOpen && read.unknownAll)) {
        walk.openCallbackReach.external = true;
    }
    for (const runtime::NodeAccess &observed : read.observedReads) {
        if (observed.resource.cls == sem::ResourceClass::Ambient &&
            observed.mode != sem::AccessMode::Write) {
            host_->diags_->of(SemanticDiag::ObservedResourceRead)
                .atOrigin(draft.nodeOrigin(id))
                .commit(sem::resourceDisplayName(observed.resource.name));
        }
        process(observed);
    }
    for (const runtime::NodeAccess &access : read.accesses) {
        process(access);
    }
    walk.current = previous;
}

std::optional<camel::core::sem::ResourceSignature> Builder::EffectAnalysis::nodeReachOf(
    DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only, NodeOrdering *ordering,
    std::optional<draft_node_ref_t> regionOwner, bool withoutOpenCallback,
    const runtime::ResourceOwner *ownerOverride) {
    // A single node, or the nodes of the regions `regionOwner` owns: the runtime's per-node
    // reading (runtime::resourcesOf) is the one walk; this assembles that reading for a violation
    // report or an ordering question. A whole body is read by runtime::footprintOf.
    FunctionType *type = graph->funcType();
    if (type == nullptr) {
        return std::nullopt; // the body did not build (an error was reported)
    }
    const runtime::GraphTransaction &transaction = graph->transaction();
    const auto &draft                            = transaction.graph();
    BodyReach walk;
    walk.reach.mode = ResourceSignature::Mode::Concrete;
    numberBodyPorts(walk, graph, transaction, *type);
    const runtime::ResourceOwner owner =
        ownerOverride != nullptr ? *ownerOverride : host_->resourceOwner();
    const auto walkNode = [&](draft_node_ref_t id) {
        const runtime::NodeResources read = runtime::resourcesOf(owner, draft, id);
        recordNodeResources(walk, graph, transaction, id, read);
        return !walk.unplaceable;
    };
    if (only.has_value()) {
        if (!draft.alive(*only) || !walkNode(*only)) {
            return std::nullopt;
        }
        // A call to a cached graph with no recorded or measured summary -- an instance or
        // subgraph of a hit unit, or a placeholder the record left without facts -- touches every
        // resource: the call site reads it as a write of everything, never as pure.
        if (host_ != nullptr && nodeKindOf(draft.ref(*only)) == runtime::GCNodeKind::Func) {
            const compile_graph_ptr_t callee = graph->funcTarget(draft.ref(*only));
            if (callee != nullptr && !bodyFactsGraphs_.contains(callee.get()) &&
                !effectfulGraphs_.contains(callee.get())) {
                const bool placeholder =
                    host_->graphBodyPlace(callee.get()) == runtime::GraphBodyPlace::Record;
                const ModuleUnit *owner = host_->ownerUnitOfGraph(callee.get());
                if (placeholder || (owner != nullptr && owner->servedFromCache)) {
                    walk.reach.anyResource = sem::uniteAccess(
                        walk.reach.anyResource.value_or(sem::AccessMode::Read),
                        sem::AccessMode::Write);
                }
            }
        }
    }
    if (regionOwner.has_value()) {
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            // A region's nodes are the operations it runs; its owner node is the operation that
            // starts it and is not a member.
            for (uint32_t region = draft.nodeRegion(id); region != 0;
                 region          = draft.region(region).parent) {
                if (draft.region(region).owner == *regionOwner) {
                    if (!walkNode(id)) {
                        return std::nullopt;
                    }
                    break;
                }
            }
        }
    }
    if (!only.has_value() && !regionOwner.has_value()) {
        return std::nullopt; // a whole body is read by runtime::footprintOf
    }
    if (walk.unplaceable) {
        return std::nullopt; // see addParamUse: nothing here is measured, rather than too little
    }
    // The resources this walk named by value (docs/design/evaluation/resources.cn.md 1) and the
    // laws and reference values their accesses came with are not part of the signature -- a
    // signature names its resources by parameter and keeps no law -- and only the ordering of the
    // effects on one resource reads them. The law of each parameter is sorted with it below, so
    // the two lists stay in step.
    {
        std::vector<std::pair<ResourceSignature::ParamUse, sem::ResourceModifiers>> laws;
        laws.reserve(walk.reach.params.size());
        for (size_t at = 0; at < walk.reach.params.size(); ++at) {
            laws.emplace_back(
                walk.reach.params[at],
                at < walk.paramModifiers.size() ? walk.paramModifiers[at]
                                                : sem::ResourceModifiers{});
        }
        std::sort(laws.begin(), laws.end(), [](const auto &left, const auto &right) {
            if (left.first.index != right.first.index) {
                return left.first.index < right.first.index;
            }
            if (left.first.cls != right.first.cls) {
                return static_cast<int>(left.first.cls) < static_cast<int>(right.first.cls);
            }
            return left.first.name < right.first.name;
        });
        for (size_t at = 0; at < laws.size(); ++at) {
            walk.reach.params[at]   = laws[at].first;
            walk.paramModifiers[at] = laws[at].second;
        }
        walk.paramModifiers.resize(laws.size());
    }
    if (ordering != nullptr) {
        ordering->keys           = std::move(walk.valueKeys);
        ordering->modes          = std::move(walk.valueModes);
        ordering->classes        = std::move(walk.valueClasses);
        ordering->modifiers      = std::move(walk.valueModifiers);
        ordering->roots          = std::move(walk.valueRoots);
        ordering->paramModifiers = std::move(walk.paramModifiers);
    }
    std::sort(
        walk.reach.ambient.begin(),
        walk.reach.ambient.end(),
        [](const auto &a, const auto &b) { return a.name < b.name; });
    sortAnyUses(walk.reach.anyOf);
    std::sort(walk.reach.captures.begin(), walk.reach.captures.end());
    walk.reach.captures.erase(
        std::unique(walk.reach.captures.begin(), walk.reach.captures.end()),
        walk.reach.captures.end());
    if (!withoutOpenCallback &&
        (!walk.openCallbackReach.anyOf.empty() || walk.openCallbackReach.external)) {
        for (const sem::AnyUse &use : walk.openCallbackReach.anyOf) {
            addAnyUse(walk.reach.anyOf, use.cls, use.mode);
        }
        walk.reach.external = walk.reach.external || walk.openCallbackReach.external;
        sortAnyUses(walk.reach.anyOf);
    }
    return walk.reach;
}

void Builder::EffectAnalysis::resolveRepetitionStreamResources(
    const compile_graph_ptr_t &graph, bool early) {
    // Pulling the stream a repetition delivers runs its space, its body and its condition. Its
    // resources are therefore the union of what those reach, whether the body touches a named
    // resource or nothing at all, and whether the stream is consumed here or only returned. Only a
    // parameter or a captured value cannot be named by a stream type; leaving the stream open is
    // then the conservative reading, while named ambient resources and classes are carried.
    //
    // The body and condition are measured after the bodies they call are built. The construction
    // that just built one repetition settles that node through `settleRepetitionStreamNode`; the
    // walk here fills what the early pass left open, for every function before its clause is
    // checked. A JOIN runs its segments and is filled the same way.
    if (graph == nullptr) {
        return;
    }
    const auto &draft = graph->transaction().graph();
    std::vector<runtime::gc_node_ref_t> candidates;
    for (runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        node_handle_t node = graph->view().ref(id);
        if (node == nullptr) {
            continue;
        }
        const runtime::GCNodeKind kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Loop || kind == runtime::GCNodeKind::Each ||
            kind == runtime::GCNodeKind::Join) {
            candidates.push_back(id);
        }
    }
    // Inner producers first: a body footprint walks a nested repetition through its stream
    // type, and a nested stream still open would read as reaching any class. Ordering by the
    // depth of the region the producer sits in resolves what a body contains before its owner.
    std::sort(
        candidates.begin(),
        candidates.end(),
        [&](runtime::gc_node_ref_t left, runtime::gc_node_ref_t right) {
            const auto depth = [&](runtime::gc_node_ref_t id) {
                uint32_t at = 0;
                for (uint32_t region = draft.nodeRegion(id); region != 0;
                     region          = draft.region(region).parent) {
                    ++at;
                }
                return at;
            };
            const uint32_t leftDepth  = depth(left);
            const uint32_t rightDepth = depth(right);
            return leftDepth != rightDepth ? leftDepth > rightDepth : left < right;
        });
    bool changed = true;
    while (changed) {
        changed = false;
        for (runtime::gc_node_ref_t id : candidates) {
            if (settleRepetitionStreamNode(graph, graph->view().ref(id), early)) {
                changed = true;
            }
        }
    }
}

bool Builder::EffectAnalysis::settleRepetitionStreamNode(
    const compile_graph_ptr_t &graph, node_handle_t node, bool early) {
    if (graph == nullptr || node == nullptr) {
        return false;
    }
    Type *type = nodeTypeOf(node);
    if (type == nullptr || type->code() != TypeCode::Stream) {
        return false;
    }
    auto *out = tt::as_ptr<StreamType>(type);
    if (out->resources().mode != sem::ResourceSignature::Mode::Generic) {
        return false;
    }
    const runtime::GCNodeKind kind  = nodeKindOf(node);
    const auto &draft               = graph->transaction().graph();
    const runtime::gc_node_ref_t id = nodeIdOf(node);
    sem::ResourceSignature resources;
    if (kind == runtime::GCNodeKind::Join) {
        // A JOIN runs both segments. Measuring it after the producers inside its segments settled
        // reads the receiver's pull and the function's answer together.
        const auto measured = nodeReachOf(graph.get(), std::nullopt, nullptr, id);
        if (!measured || measured->mode != sem::ResourceSignature::Mode::Concrete ||
            !measured->params.empty() || !measured->captures.empty()) {
            return false;
        }
        if (early && !measured->anyOf.empty()) {
            return false;
        }
        resources = *measured;
    } else {
        bool hasStreamSpace = false;
        const auto inputs   = draft.normInputsOf(id);
        if (!inputs.empty()) {
            Type *spaceType = nodeTypeOf(graph->view().ref(inputs.front()));
            if (spaceType == nullptr) {
                return false;
            }
            if (spaceType->code() == TypeCode::Stream) {
                const auto *space                        = tt::as_ptr<StreamType>(spaceType);
                const sem::ResourceSignature &spaceReach = space->resources();
                if (spaceReach.mode != sem::ResourceSignature::Mode::Concrete ||
                    !spaceReach.params.empty() || !spaceReach.captures.empty()) {
                    return false;
                }
                if (early && !spaceReach.anyOf.empty()) {
                    return false;
                }
                resources      = spaceReach;
                hasStreamSpace = true;
            }
        }
        const auto measured = nodeReachOf(graph.get(), std::nullopt, nullptr, id);
        if (!measured || measured->mode != sem::ResourceSignature::Mode::Concrete ||
            !measured->params.empty() || !measured->captures.empty()) {
            return false;
        }
        if (early && !measured->anyOf.empty()) {
            return false;
        }
        resources = hasStreamSpace ? uniteReach(resources, *measured) : *measured;
    }
    sem::ambientCarriesExternal(resources);
    Type *filled = narrowStreamByDeclaration(out, out, &resources);
    setNodeType(node, filled);
    return true;
}

void Builder::EffectAnalysis::resolveOpenReturnStream(const compile_graph_ptr_t &graph) {
    if (graph == nullptr || graph->funcType() == nullptr) {
        return;
    }
    Type *exitType = graph->funcType()->exitType();
    if (exitType == nullptr || exitType->code() != TypeCode::Stream) {
        return;
    }
    const auto *open = tt::as_ptr<StreamType>(exitType);
    // An open stream is the one that wrote no resource clause at all. A stream that names a
    // capability while leaving its resources open is not a resource variable to fill from a body.
    const sem::ResourceSignature &declared = open->resources();
    if (declared.mode != sem::ResourceSignature::Mode::Generic || !declared.params.empty() ||
        !declared.captures.empty() || !declared.ambient.empty() || !declared.anyOf.empty() ||
        declared.external || declared.spelling || containsTypeVar(open->elemType())) {
        return;
    }
    const auto &view                      = graph->view();
    const runtime::gc_node_ref_t returned = view.returnNode();
    if (returned == runtime::kInvalidNodeRef) {
        return;
    }
    node_handle_t value = host_->behindSyncGate(view.ref(returned));
    if (value == nullptr) {
        return;
    }
    // The resources of the stream a value produces: a concrete stream already names them. A
    // repetition's stream reaches what pulling it runs -- the node and the regions it owns. A
    // branch's stream joins what every arm produces, whichever arm the selector takes, and a
    // nested branch is read the same way. A value whose producer cannot be measured keeps the open
    // signature.
    const auto &draft = graph->transaction().graph();
    const auto resourcesOfStream =
        [&](auto &&self, node_handle_t node) -> std::optional<sem::ResourceSignature> {
        if (node == nullptr) {
            return std::nullopt;
        }
        node       = host_->behindSyncGate(node);
        Type *type = nodeTypeOf(node);
        if (type == nullptr || type->code() != TypeCode::Stream) {
            return std::nullopt;
        }
        const auto *stream = tt::as_ptr<StreamType>(type);
        if (stream->resources().mode == sem::ResourceSignature::Mode::Concrete) {
            // The value already names the resources its pull reaches: a stream parameter the call
            // adopted, or the result of a call whose own exit was resolved.
            return stream->resources();
        }
        const runtime::GCNodeKind kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Each || kind == runtime::GCNodeKind::Loop ||
            kind == runtime::GCNodeKind::Join) {
            // Pulling a returned repetition runs the regions it owns, so its stream reaches what
            // its input pull reaches (the node itself) and what those regions do. A JOIN's stream
            // reaches what both of its segments run, and those segments are the regions the JOIN
            // owns: measuring the node walks them and the function the second segment calls.
            // Other statements of the function are outside this producer and are not part of the
            // stream.
            const bool outer           = measuredThroughOpenCallee_;
            measuredThroughOpenCallee_ = false;
            const auto measured = nodeReachOf(graph.get(), nodeIdOf(node), nullptr, nodeIdOf(node));
            const bool throughOpenCallee = measuredThroughOpenCallee_;
            measuredThroughOpenCallee_   = outer;
            if (throughOpenCallee || !measured.has_value() || !measured->params.empty() ||
                !measured->captures.empty() || !measured->anyOf.empty()) {
                return std::nullopt;
            }
            sem::ResourceSignature resources;
            resources.mode        = sem::ResourceSignature::Mode::Concrete;
            resources.ambient     = measured->ambient;
            resources.anyResource = measured->anyResource;
            resources.external    = measured->external;
            resources.spelling    = measured->spelling;
            sem::ambientCarriesExternal(resources);
            return resources;
        }
        if (kind == runtime::GCNodeKind::Pick) {
            const auto inputs   = draft.normInputsOf(nodeIdOf(node));
            const auto armCount = draft.armCountOf(nodeIdOf(node));
            if (armCount == 0 || inputs.size() < armCount) {
                return std::nullopt;
            }
            std::optional<sem::ResourceSignature> united;
            for (size_t i = inputs.size() - armCount; i < inputs.size(); ++i) {
                auto arm = self(self, view.ref(inputs[i]));
                if (!arm) {
                    return std::nullopt;
                }
                if (united) {
                    *united = sem::both(*united, *arm);
                } else {
                    united = *arm;
                }
            }
            return united;
        }
        return std::nullopt;
    };
    auto resolved = resourcesOfStream(resourcesOfStream, value);
    if (!resolved) {
        return;
    }
    const sem::ResourceSignature resources = *resolved;
    StreamType *filled = StreamType::create(open->elemType(), resources, open->terminalType());
    graph->setExitType(filled);
    const auto retypeOpenStream = [&](runtime::gc_node_ref_t id) {
        if (id == runtime::kInvalidNodeRef) {
            return;
        }
        node_handle_t node = view.ref(id);
        if (node == nullptr) {
            return;
        }
        Type *type = nodeTypeOf(node);
        if (type == nullptr || type->code() != TypeCode::Stream) {
            return;
        }
        const auto *stream = tt::as_ptr<StreamType>(type);
        if (stream->resources().mode != sem::ResourceSignature::Mode::Generic) {
            return;
        }
        // Only the resources are filled here. The terminal is the value's own: a `T..` written
        // on the function's return narrows how callers read the answer, and is not a type the
        // producer carries. A delivering LOOP keeps the state its stream ends with.
        setNodeType(node, narrowStreamByDeclaration(open, stream, &resources));
    };
    // The output and exit nodes carry the returned stream too; a sync-block GATE is not the
    // producer, and leaving its type open would keep the old reading in the body's own graph.
    retypeOpenStream(view.outputNode());
    retypeOpenStream(view.exitNode());
    retypeOpenStream(returned);
    retypeOpenStream(nodeIdOf(value));
}

bool Builder::EffectAnalysis::recordResourceConflict(
    const camel::core::type::Type &left, const camel::core::type::Type &right) {
    if (!host_->declaredFuncTypes_.contains(&left) && !host_->declaredFuncTypes_.contains(&right)) {
        // Neither side is a declaration of this build: no body here decides their resources, so
        // there is nothing that settles -- the type layer keeps the reading it had.
        return false;
    }
    for (const ResourceConflict &recorded : resourceConflicts_) {
        const bool sameOrder = recorded.left == &left && recorded.right == &right;
        const bool swapped   = recorded.left == &right && recorded.right == &left;
        if (sameOrder || swapped) {
            return true;
        }
    }
    const camel::core::sem::ResourceSignature *leftSignature  = signatureOf(&left);
    const camel::core::sem::ResourceSignature *rightSignature = signatureOf(&right);
    ResourceConflict conflict;
    conflict.left  = &left;
    conflict.right = &right;
    // Which side wrote no clause is read here, before the measurement is written onto both: after
    // that a settled set and a written clause print the same, and the repair is the side that wrote
    // none.
    conflict.leftUnwritten =
        leftSignature != nullptr &&
        leftSignature->mode == camel::core::sem::ResourceSignature::Mode::Generic;
    conflict.rightUnwritten =
        rightSignature != nullptr &&
        rightSignature->mode == camel::core::sem::ResourceSignature::Mode::Generic;
    resourceConflicts_.push_back(conflict);
    return true;
}

void Builder::EffectAnalysis::setBodies(const std::vector<ModuleUnit *> &group) {
    bodies_.clear();
    for (const ModuleUnit *unit : group) {
        for (const compile_graph_ptr_t &graph : unit->builtBodies) {
            bodies_.push_back(graph.get());
        }
    }
}

void Builder::EffectAnalysis::publishInferredResources(ModuleUnit &unit) {
    // What a body reaches is the runtime walk's answer (runtime/resources.cpp#FootprintWalk): its
    // fixpoint covers the callees of this unit and of earlier units, recursively. A body that
    // wrote no clause -- or only `uses only` -- carries that answer as its signature; a set that
    // names a class the clause language has no word for (`anyOf`) is written on an ordinary
    // function too, so two values whose sets differ keep distinct signatures and the instances
    // made from them stay distinct (design principles 7.2). A resource-generic template keeps its
    // signature open: its resources are the variables an instance fills, not a fixed set of this
    // body. A body with an open callback does not publish its caller-dependent reach.
    inProgressReachFor(*host_).clear();
    measuredThroughOpenCallee_ = false;
    const runtime::ResourceOwner owner = host_->resourceOwner();
    for (const compile_graph_ptr_t &graph : unit.builtBodies) {
        if (graph == nullptr || !inferredSignatures_.contains(graph.get())) {
            continue;
        }
        const runtime::GraphFootprint measured = runtime::footprintOf(owner, graph->view());
        if (measured.usedOpenCallback ||
            (!measured.anyOf().empty() &&
             (graph->funcType() == nullptr ||
              camel::core::type::hasOpenFunctionParameter(graph->funcType()) ||
              host_->bodyWrittenInPlace(graph.get())))) {
            continue;
        }
        // The capability is not published: it is not one of the resources a caller has to be
        // told about -- a caller reads it from the measurement or from the clause the declaration
        // wrote -- and a signature that showed `spelling` for a body that wrote no clause would be
        // a type claiming a promise its source never made (design principles 10.4). A set with a
        // class the clause language cannot name (`anyOf`) is still written on an ordinary
        // function: two values whose undetermined classes or other resources differ are different
        // values, and an instance made from one must not be shared with the other. A
        // resource-generic template keeps its signature open instead: its resources are the
        // variables an instance fills, not a fixed set this body reaches. So does a lambda
        // written in place: its signature is the one the position it stands in expects (design
        // principles 7.9), which the value and any other build of the same node share, so the
        // position's signature stays and the lambda's reach joins the enclosing body and the
        // argument it is handed as.
        camel::core::sem::ResourceSignature published =
            runtime::bodySignature(owner, graph->view());
        published.spelling = false;
        if (graph->funcType() != nullptr && graph->funcType()->resources().onlySet) {
            published.onlySet       = true;
            published.onlySelectors = graph->funcType()->resources().onlySelectors;
        }
        graph->setResources(published);
    }
    // A read of an `observed` resource is refused where it is read (design principles 3.3): the
    // call site that promises it, or the operator that makes it. The runtime walk keeps an
    // observed read out of the footprint -- it enters no set, orders nothing -- so the refusal is
    // asked of the per-node reading, the way every other node-level diagnostic is placed. The
    // footprint stays the walk's single answer; this only locates the read in a body.
    for (const compile_graph_ptr_t &graph : unit.builtBodies) {
        if (graph == nullptr || graph->funcType() == nullptr) {
            continue;
        }
        const auto &draft = graph->transaction().graph();
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const runtime::NodeResources read = runtime::resourcesOf(owner, draft, id);
            for (const runtime::NodeAccess &observed : read.observedReads) {
                if (observed.resource.cls == sem::ResourceClass::Ambient &&
                    observed.mode != sem::AccessMode::Write) {
                    host_->diags_->of(SemanticDiag::ObservedResourceRead)
                        .atOrigin(draft.nodeOrigin(id))
                        .commit(sem::resourceDisplayName(observed.resource.name));
                }
            }
        }
    }
}

const std::unordered_set<draft_node_ref_t> &
Builder::EffectAnalysis::neededNodesOf(DraftGraphBuilder *graph) {
    const auto found = neededNodes_.find(graph);
    if (found != neededNodes_.end()) {
        return found->second;
    }
    auto at           = neededNodes_.try_emplace(graph).first;
    auto &needed      = at->second;
    const auto &draft = graph->transaction().graph();
    std::vector<draft_node_ref_t> work;
    for (draft_node_ref_t root : {draft.outputNode(), draft.exitNode(), draft.returnNode()}) {
        if (root != runtime::kInvalidNodeRef && needed.insert(root).second) {
            work.push_back(root);
        }
    }
    while (!work.empty()) {
        const draft_node_ref_t id = work.back();
        work.pop_back();
        for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
            for (draft_node_ref_t input : inputs) {
                if (needed.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
        // A statement of a `sync` block is used by the one written after it (and the block's
        // value by its chain tail): liveness follows a sync edge as it follows a data input.
        for (draft_node_ref_t input : draft.syncInputsOf(id)) {
            if (needed.insert(input).second) {
                work.push_back(input);
            }
        }
    }
    return needed;
}

void Builder::EffectAnalysis::recordUnitFootprints(ModuleUnit &unit) {
    const runtime::ResourceOwner owner = host_->resourceOwner();
    for (const compile_graph_ptr_t &graph : unit.builtBodies) {
        if (graph == nullptr || graph->funcType() == nullptr) {
            continue;
        }
        unitFootprints_[graph.get()] = runtime::footprintOf(owner, graph->view());
    }
}

bool Builder::EffectAnalysis::graphIsEffectful(DraftGraphBuilder *graph) {
    const auto found = neededNodes_.find(graph);
    if (found == neededNodes_.end() || found->second.empty()) {
        return false;
    }
    const auto &draft = graph->transaction().graph();
    for (draft_node_ref_t id : found->second) {
        if (draft.alive(id) && isEffectNode(graph, draft.ref(id))) {
            return true;
        }
    }
    return false;
}

void Builder::EffectAnalysis::settleEffects() {
    // Whether a call is an effect depends on its callee's body, which may be written later,
    // in another module, or be the caller itself: the set of effectful graphs is the least
    // fixpoint over the bodies, and only then are the warnings issued, per module, in the order
    // its bodies were built. A body's needed nodes and its effect nodes are asked again until no
    // body joins the set; a callee that becomes effectful is seen at the next round.
    neededNodes_.clear();
    // The effectful set is the program's published fact: what earlier groups settled stays, and
    // this group's answers are computed again from its own bodies against it.
    for (DraftGraphBuilder *graph : bodies_) {
        effectfulGraphs_.erase(graph);
    }
    for (DraftGraphBuilder *graph : bodies_) {
        neededNodesOf(graph);
    }
    // The program root is not a unit body: its needed nodes are computed when the root is reported,
    // after the link has filled it.
    for (;;) {
        bool grew = false;
        for (DraftGraphBuilder *graph : bodies_) {
            if (effectfulGraphs_.contains(graph) || !graphIsEffectful(graph)) {
                continue;
            }
            effectfulGraphs_.insert(graph);
            grew = true;
        }
        if (!grew) {
            break;
        }
    }
}

bool Builder::EffectAnalysis::isEffectNode(DraftGraphBuilder *graph, node_handle_t node) {
    const runtime::ResourceOwner owner = host_->resourceOwner();
    // What a call touches is in the resources of the value's type, not in a flag on it: `sync` is
    // a property of a body block, not of a type (design principles 3.3, effects plan 5). A clause
    // that names a resource means the call touches it, `pure` means it writes nothing (what it
    // reads is a dependency, so a `pure` value still answers "not an effect" here).
    // A `var` parameter is not an effect of the call (design principles 3.1 and 3.5):
    // what it writes is a value passed in and handed back, written into the caller's
    // cell where the call stands, so the shape of a signature says nothing about anything outside
    // the program. An assignment is that shape as well -- its first parameter is a `var` cell --
    // and it is declared state-only for the same reason (builtin_semantics.cpp).
    const auto clauseSaysEffect = [](const FunctionType *func) {
        return func->resources().mode == sem::ResourceSignature::Mode::Concrete &&
               !func->resources().pure();
    };
    const auto calleeOf = [&](node_handle_t func) { return graph->funcTarget(func); };
    // Which reader a node's effect is asked by is the table's `effect` column and which region
    // owners are involved is its `ownedRegions` column (design principles 3.3): an operator's
    // clause, the graph a direct call names, the value a call runs, a loop's regions, the arms a
    // branch chooses from, an each's space. The two columns answer for the kind, and no switch of
    // kinds reads them.
    const runtime::KindFacts facts = runtime::kindFactsOf(nodeKindOf(node));
    switch (facts.effect) {
    case runtime::EffectContribution::Operator: {
        const oper_idx_ptr_t *op = graph->operTarget(node);
        // A call a pass wrote by URI alone records no declaration: the question "does this node
        // carry an effect" is answered "no" for it here, as it is for the other kind with no
        // clause to read.
        if (op == nullptr) {
            return false;
        }
        // A higher-order operator's accesses are the function operand's (design principles 3.3):
        // the same reading the Call case below makes of a value's type, at the
        // operand the declaration names. A value that is not there, or a type that writes no
        // clause, keeps the answer the table gives -- a `map` over a pure function is not an
        // effect, and one over a function that prints is.
        const auto &table = camel::core::OperatorTable::instance();
        const auto id     = table.lookup((*op)->uri());
        if (id.has_value()) {
            if (const auto *facts = table.semantics(*id);
                facts != nullptr && facts->resources && !facts->resources->functionSlots.empty()) {
                // The clause at the operand the declaration names, read through the builder's one
                // lookup (`functionValueAt`): the same lookup, and the same function, the Call case
                // below makes for a call's value. What the operator declares for itself is the
                // other half of this node's effect, and the two are united (design principles
                // 3.3): a `map` over a pure function is not an effect unless the operator itself
                // reaches outside the program.
                bool allKnown  = true;
                bool anyEffect = sem::declaresOutside(*facts->resources);
                for (const sem::ResourceBinding &slot : facts->resources->functionSlots) {
                    const auto at = runtime::functionValueAt(
                        owner,
                        graph->transaction().graph(),
                        nodeIdOf(node),
                        slot);
                    if (!at.has_value() || !at->site.clause.has_value()) {
                        allKnown = false;
                        break;
                    }
                    anyEffect = anyEffect || !at->site.clause->pure();
                }
                if (allKnown) {
                    return anyEffect;
                }
            }
        }
        // The record's answer: `Effectful` is the one that reaches outside the program, and an
        // operator nobody stated a clause for is read as one that reads and writes every resource
        // (design principles 3.3).
        const camel::core::sem::Effect effect = table.effectOf((*op)->uri());
        return effect == camel::core::sem::Effect::Effectful ||
               effect == camel::core::sem::Effect::Undeclared;
    }
    case runtime::EffectContribution::Callee: {
        // A call of a function this compiler has a body for is judged by that body first
        // (effectfulGraphs_); its signature is the summary of the same body, so a clause that
        // names a resource says the same thing. A signature with no clause is one the measuring
        // walk could not write down, which is not evidence of an effect.
        const auto callee = calleeOf(node);
        if (callee == nullptr) {
            return false;
        }
        if (effectfulGraphs_.contains(callee.get())) {
            return true;
        }
        // A cached graph with no recorded or measured summary -- an instance or subgraph of a
        // hit unit, or a placeholder the record left without facts -- is read as touching every
        // resource, not as pure: no summary is not evidence of no effect.
        const auto cachedWithoutSummary = [&](DraftGraphBuilder *candidate) {
            if (candidate == nullptr || host_ == nullptr || bodyFactsGraphs_.contains(candidate) ||
                effectfulGraphs_.contains(candidate)) {
                return false;
            }
            const bool placeholder =
                host_->graphBodyPlace(candidate) == runtime::GraphBodyPlace::Record;
            const ModuleUnit *owner = host_->ownerUnitOfGraph(candidate);
            return placeholder || (owner != nullptr && owner->servedFromCache);
        };
        if (cachedWithoutSummary(callee.get())) {
            return true;
        }
        const FunctionType *type = callee->funcType();
        return type != nullptr && clauseSaysEffect(type);
    }
    case runtime::EffectContribution::Call: {
        // A call through a function value: the value's type is all there is to read at this call,
        // and one that writes no clause promises nothing -- what it reaches is fixed by the
        // instantiation, which may write a cell or print -- so it is read conservatively. Only a
        // type that promises no write says the call is not an effect. The clause comes from
        // the builder's one lookup (`functionValueAt`), the same reading the ordering and the
        // runtime's footprint make of the same value.
        const auto at = runtime::functionValueAt(
            owner,
            graph->transaction().graph(),
            nodeIdOf(node),
            camel::core::sem::ResourceBinding{.kind = sem::ResourceBinding::Kind::With});
        if (!at.has_value()) {
            return false; // no value at `with` 0, or a value that is not a function
        }
        if (!at->site.clause.has_value()) {
            return true; // no clause written: the conservative answer, an effect
        }
        return !at->site.clause->pure();
    }
    case runtime::EffectContribution::Loop: {
        // A repetition whose value is a stream is a recipe (
        // docs/reference/streams.cn.md, 8): meeting it runs no round. Its space's pull and its
        // body's writes belong to the consumer that runs it, so the recipe itself is not an effect
        // of the region it is written in.
        if (valueTypeOf(nodeTypeOf(node))->code() == TypeCode::Stream) {
            return false;
        }
        // A loop whose space is a stream pulls it: the pull is the loop's own effect, beside what
        // its condition and body write.
        if (iterableStreamTouchesResource(node)) {
            return true;
        }
        // Each round runs the condition, the filter and the body: the regions the kind table says
        // a loop owns (`regionsOwnedBy`), which is the reading a reader of that table takes.
        const auto &draft = graph->transaction().graph();
        for (const uint32_t region : graph::regionsOwnedBy(draft.view(), nodeIdOf(node))) {
            for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                if (draft.alive(id) && draft.regionWithin(draft.nodeRegion(id), region) &&
                    isEffectNode(graph, draft.ref(id))) {
                    return true;
                }
            }
        }
        return false;
    }
    case runtime::EffectContribution::None:
        // A kind that adds no effect of its own: the question is what it owns. A direct call is
        // above (`Callee`); here are a branch's arms and an each's space, and the kinds that own
        // nothing (a merge, a gate, a value, a binding, a dead node) answer false.
        break;
    }
    if (facts.ownedRegions == runtime::OwnedRegions::Arms) {
        // The branch is an effect when what an arm gives depends on one inside the arm.
        const auto &draft = graph->transaction().graph();
        // The arms' values are the `ArmResults` port group; the arms' regions are the regions the
        // kind table says a branch owns, in the arms' order.
        const graph::GraphView &view = draft.view();
        const draft_node_ref_t join  = nodeIdOf(node);
        const std::span<const runtime::gc_node_ref_t> armValues =
            graph::portsOf(view, join, graph::PortGroupId::ArmResults);
        const std::vector<uint32_t> arms = graph::regionsOwnedBy(view, join);
        const auto inArms                = [&](draft_node_ref_t id) {
            const uint32_t region = draft.nodeRegion(id);
            return region != 0 && std::ranges::any_of(arms, [&](uint32_t arm) {
                       return draft.regionWithin(region, arm);
                   });
        };
        std::unordered_set<draft_node_ref_t> seen;
        std::vector<draft_node_ref_t> work(armValues.begin(), armValues.end());
        while (!work.empty()) {
            const draft_node_ref_t id = work.back();
            work.pop_back();
            if (!inArms(id) || !seen.insert(id).second) {
                continue;
            }
            if (isEffectNode(graph, draft.ref(id))) {
                return true;
            }
            for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
                work.insert(work.end(), inputs.begin(), inputs.end());
            }
            // A sync edge carries "used" (docs/design/evaluation/evaluation.cn.md 2).
            work.insert(work.end(), draft.syncInputsOf(id).begin(), draft.syncInputsOf(id).end());
        }
        return false;
    }
    if (facts.ownedRegions == runtime::OwnedRegions::BodyAndCondition) {
        // `each` is a consumer: its space is a stream, and pulling it is the node's own effect.
        // (A loop owns the same two regions and is answered above, by its own `effect`.)
        return iterableStreamTouchesResource(node);
    }
    return false;
}

bool Builder::EffectAnalysis::writesOutsideAtLoad(DraftGraphBuilder *graph, node_handle_t node) {
    const runtime::ResourceOwner owner = host_->resourceOwner();
    // A module's top level is refused for a **write**, not for having an effect (design principles
    // 14.1 and 10.1). The two are not the same question: an operator declared not pure for the
    // ordering it takes -- `state::get` is the one that matters -- has an effect and writes
    // nothing, and a box the module declares for its own functions is a value, not a statement to
    // move into a function. So the answer for an operator is the kernel's own "is this a write a
    // region owes" (`sem::writesForTheRegion`, resource_semantics.h): a write of a resource that
    // reaches outside the program or of a `Handle`, and neither a read nor the allocation of a
    // fresh resource -- allocation is a graph fact beside the accesses, not an access in the
    // signature (resource_semantics.h, `ResourceSignature`), so `state::ref` passes as the shape
    // of the rule and not as an exception to it. A call asks the same write question of the
    // signature it runs: a callee that only reads an ambient resource -- a pass reading the graph
    // it is told about, for one -- is a value the top level may build, although the wider effect
    // question (`isEffectNode`) answers that it has an effect. The effect orders the call; a write
    // is what the top level cannot run at load. A loop or a branch keeps the wider answer.
    const runtime::GCNodeKind kind = nodeKindOf(node);
    if (kind == runtime::GCNodeKind::Func) {
        const compile_graph_ptr_t callee = graph->funcTarget(node);
        if (callee == nullptr) {
            return false;
        }
        const FunctionType *type = callee->funcType();
        if (type != nullptr && type->resources().mode == sem::ResourceSignature::Mode::Concrete) {
            return sem::writesForTheRegion(type->resources());
        }
        // A signature the builder could not write down is not evidence of a read-only body.
        return isEffectNode(graph, node);
    }
    if (kind == runtime::GCNodeKind::Call) {
        const auto at = runtime::functionValueAt(
            owner,
            graph->transaction().graph(),
            nodeIdOf(node),
            camel::core::sem::ResourceBinding{.kind = sem::ResourceBinding::Kind::With});
        if (!at.has_value()) {
            return false; // no value at `with` 0, or a value that is not a function
        }
        if (!at->site.clause.has_value()) {
            return true; // no clause written: the conservative answer, a write
        }
        return sem::writesForTheRegion(*at->site.clause);
    }
    if (kind != runtime::GCNodeKind::Oper) {
        return isEffectNode(graph, node);
    }
    const oper_idx_ptr_t *op = graph->operTarget(node);
    // A node a pass wrote by URI alone records no declaration; it writes nothing this build can
    // name, which is the same answer the effect summary gives it.
    if (op == nullptr) {
        return false;
    }
    const auto &table = camel::core::OperatorTable::instance();
    const auto id     = table.lookup((*op)->uri());
    if (id.has_value()) {
        if (const auto *facts = table.semantics(*id); facts != nullptr) {
            // A higher-order operator reaches whatever the value it is handed reaches: the clause
            // at the operand the declaration names, read through the builder's one lookup
            // (`functionValueAt`), the same reading the effect summary makes of the same value.
            // What the operator declares for itself is the other half, and a write on either side
            // is a write.
            if (facts->resources && !facts->resources->functionSlots.empty()) {
                bool anyWrites = facts->writesForTheRegion();
                for (const sem::ResourceBinding &slot : facts->resources->functionSlots) {
                    const auto at = runtime::functionValueAt(
                        owner,
                        graph->transaction().graph(),
                        nodeIdOf(node),
                        slot);
                    if (!at.has_value() || !at->site.clause.has_value()) {
                        // A value that writes no clause promises nothing: the conservative answer
                        // is a write, as it is for the effect summary.
                        return true;
                    }
                    anyWrites = anyWrites || sem::writesForTheRegion(*at->site.clause);
                }
                return anyWrites;
            }
            return facts->writesForTheRegion();
        }
    }
    // An operator nobody declared is read as reading and writing every resource (design principles
    // 3.3).
    const camel::core::sem::Effect effect = table.effectOf((*op)->uri());
    return effect == camel::core::sem::Effect::Effectful ||
           effect == camel::core::sem::Effect::Undeclared;
}

namespace {

/// The reader the shared chain walk (`camel/graph/graph_placement.h`, `ChainStatementWalk`) reads
/// this compiler's bodies through. The callee of a direct call is the body the builder recorded for
/// it (`DraftGraphBuilder::funcTarget`); the memo and the recursion set are the effect analysis's
/// own (`freelyArrangedGraphs_`, `freelyArrangedActive_`), the facts the `freelyArranged` cache
/// reads and writes; "the declaration names an effect" is the analysis's Func answer
/// (`effectfulGraphs_` and the signature's clause); and "finished" is `Builder::BodyState::Built`,
/// handed in as a callback because the analysis, not this reader, may name that state.
struct CompilerChainReader {
    using Body = DraftGraphBuilder *;
    using Node = node_handle_t;

    std::unordered_map<DraftGraphBuilder *, bool> *freelyArranged = nullptr;
    std::unordered_set<DraftGraphBuilder *> *active               = nullptr;
    const std::unordered_set<DraftGraphBuilder *> *effectful      = nullptr;
    std::function<bool(Body)> isBuilt;

    Body calleeOf(Body body, Node node) const { return body->funcTarget(node).get(); }
    bool calleeIsReady(Body callee) const { return isBuilt(callee); }
    bool calleeDeclaresEffect(Body callee) const {
        const bool effectfulKnown = effectful->contains(callee);
        const FunctionType *type  = callee->funcType();
        const bool concreteNonPure =
            type != nullptr && type->resources().mode == sem::ResourceSignature::Mode::Concrete &&
            !type->resources().pure();
        if (effectfulKnown) {
            return true;
        }
        return concreteNonPure;
    }
    std::optional<bool> freelyArrangedOf(Body callee) const {
        const auto known = freelyArranged->find(callee);
        return known != freelyArranged->end() ? std::optional<bool>(known->second) : std::nullopt;
    }
    void setFreelyArranged(Body callee, bool free) const { (*freelyArranged)[callee] = free; }
    bool enterActive(Body callee) const { return active->insert(callee).second; }
    void leaveActive(Body callee) const { active->erase(callee); }
    std::vector<Node> bodyNodes(Body body) const {
        const auto &draft = body->transaction().graph();
        std::vector<Node> nodes;
        nodes.reserve(draft.nodeSlotCount());
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (draft.alive(id)) {
                nodes.push_back(draft.ref(id));
            }
        }
        return nodes;
    }
    runtime::GCNodeKind kindOf(Body, Node node) const { return nodeKindOf(node); }
    bool operatorIsChain(Body body, Node node) const {
        return runtime::isChainStatement(body->transaction().graph(), nodeIdOf(node));
    }
};

} // namespace

bool Builder::EffectAnalysis::callIsChainStatement(
    DraftGraphBuilder *currentGraph, node_handle_t node) {
    // What a `sync` block's chain carries is decided by what a call runs (design principles 3.4:
    // "调用按被调函数推出的事实判：函数体含可能出故障的计算、或函数是递归的（递归可能超过深度上限）
    // 就算可能出故障"). Everything but a direct call is asked of the node itself by the kernel's
    // kind-and-graph reading: an operator that is not pure, a cast that may fail, a call through a
    // function value, a branch or a loop that carries a region.
    if (!nodeIsKind(node, runtime::GCNodeKind::Func)) {
        return runtime::isChainStatement(*nodeDraftOf(node), nodeIdOf(node));
    }
    // A direct call: the shared walk reads the callee the builder recorded and the rules that
    // apply to it (declaration, body, recursion, unfinished body), with this analysis's memo and
    // recursion set. The declaration is the whole truth a call site reads (design principles 3.3):
    // a clause that names a resource, or a `var` parameter, says that a call of this reaches
    // something which is not the graph -- and the body may well touch nothing, which is the
    // promise the clause makes to its callers. `test/cases/effects/declared.cml` is that shape:
    // `consume` writes the handle its clause names and its body only returns 0.
    CompilerChainReader reader;
    reader.freelyArranged = &freelyArrangedGraphs_;
    reader.active         = &freelyArrangedActive_;
    reader.effectful      = &effectfulGraphs_;
    reader.isBuilt        = [this](DraftGraphBuilder *graph) {
        const auto state = host_->bodyStates_.find(graph);
        return state != host_->bodyStates_.end() && state->second == BodyState::Built;
    };
    runtime::ChainStatementWalk<CompilerChainReader> walk(reader);
    return walk.directCallCarriesChain(currentGraph, node);
}

bool Builder::EffectAnalysis::calleeIsFreelyArranged(DraftGraphBuilder *callee) {
    // The entry the `freelyArranged` fact cache asks (`builder_cache.cpp`): the same reader and the
    // same walk `callIsChainStatement` uses, over this analysis's memo and recursion set. A body
    // that is not finished holds code this walk cannot see yet, so nothing is claimed about it
    // (this is the recursive call, seen from inside the body it calls). A body the walk reaches a
    // second time is one that reaches itself: that is a recursion, which may go deeper than the
    // depth limit, so it is a call that may fault (design principles 3.4). Neither answer is
    // memoized -- the first is about a body that is not finished, and the second is about this walk
    // and not about the graph it names.
    CompilerChainReader reader;
    reader.freelyArranged = &freelyArrangedGraphs_;
    reader.active         = &freelyArrangedActive_;
    reader.effectful      = &effectfulGraphs_;
    reader.isBuilt        = [this](DraftGraphBuilder *graph) {
        const auto state = host_->bodyStates_.find(graph);
        return state != host_->bodyStates_.end() && state->second == BodyState::Built;
    };
    runtime::ChainStatementWalk<CompilerChainReader> walk(reader);
    return walk.calleeIsFreelyArranged(callee);
}

bool Builder::EffectAnalysis::writesForRegionOf(DraftGraphBuilder *graph, node_handle_t node) {
    const runtime::gc_node_ref_t id = nodeIdOf(node);
    if (const auto known = regionWrites_.find(id); known != regionWrites_.end()) {
        return known->second;
    }
    // The answer is the node's *effect as it is declared or inferred*, never the operator's name
    // (an operator, a call, a branch and a loop alike), and it is
    // asked through the node's effect contribution, because the three contributions answer it from
    // different places. Read once per node: the tables do not change while a body is laid out.
    const auto answer = [&](bool writes) {
        regionWrites_.emplace(id, writes);
        return writes;
    };
    switch (runtime::kindFactsOf(nodeKindOf(node)).effect) {
    case runtime::EffectContribution::Operator: {
        // The operator's declaration, which is the effect inference for an operator: what its
        // access list itemizes, and the conservative reading for one that declares an effect and
        // itemizes nothing (`OperatorSemantics::writesForTheRegion`, and the same call the
        // withdrawn region roots made -- reading it from the *body's promise* instead would answer
        // the wrong question: `nodeReachOf(graph, id)` places an access only when the written value
        // is one of the body's own ports, so a write to a box the body computed would be missed,
        // and `set` on an array element is exactly that).
        const oper_idx_ptr_t *op = graph->operTarget(node);
        // A call a pass wrote by URI alone names no declaration here, and what writes for a region
        // is read off the declaration: nothing is claimed for that node.
        const auto &table = camel::core::OperatorTable::instance();
        return answer(op != nullptr && table.writesForTheRegion((*op)->uri()));
    }
    case runtime::EffectContribution::Callee:
    case runtime::EffectContribution::Call: {
        // A call is answered by the **signature of the function it calls** -- the clause it wrote,
        // or, when it wrote none, the set its body was measured to reach (design principles 3.3).
        // The *body's footprint* would answer a different question: `runtime::footprintOf`
        // places an access only when the written value is one of this body's own ports, so a call
        // that writes a box this body computed reads as writing nothing -- `state::set(c, 7)` on a
        // `let c = state::ref(0)` is exactly that (`test/cases/compile/ref/refwrite_shapes.cml`).
        const runtime::GraphTransaction &transaction = graph->transaction();
        const auto &draft                            = transaction.graph();
        compile_graph_ptr_t callee;
        if (graph->hasFuncTarget(draft.ref(id))) {
            callee = graph->funcTarget(draft.ref(id));
        }
        if (callee != nullptr && callee->funcType() != nullptr) {
            const auto &declared = callee->funcType()->resources();
            if (declared.mode == camel::core::sem::ResourceSignature::Mode::Concrete) {
                return answer(camel::core::sem::writesForTheRegion(declared));
            }
            // A signature that is not concrete -- no clause at all, or one a type parameter leaves
            // open -- is read conservatively, and *only* from the declaration: the set the callee's
            // body reaches is the link step's answer and is
            // not there yet for a module that has not been built, so reading it here made the same
            // program lay different graphs depending on the order the modules loaded
            // (`perf_fib_smoke`: the summary line `...->format<...>->println` printed or did not,
            // and the 20 rounds and the summary were 21 lines in one run and 20 in the next).
            // Design principles 3.3 puts the conservative reading first, and it is deterministic.
            return answer(true);
        }
        const auto reach = nodeReachOf(graph, id);
        // A call whose callee this builder never registered is a node a **rewrite** made; the
        // footprint of the body it stands in cannot place its accesses (they are the callee's), so
        // the conservative reading is taken rather than "writes nothing" (design principles 3.3:
        // an operator nobody declared is read conservatively). A module's body-less kernel is this
        // shape, and `state::set` on a box is a write of a handle -- a write of the region it is
        // written in (`test/cases/compile/ref/refwrite_shapes.cml`, line 53).
        return answer(true);
    }
    case runtime::EffectContribution::None:
    case runtime::EffectContribution::Loop:
        // A branch, a loop and an EACH are writes of the region they are written in when the region
        // *they own* writes. That is not a fact about this node's own operands, so it is settled
        // over the region table once the whole body has been collected (`layRegionWriteEdges`),
        // not here.
        return answer(false);
    }
}

bool Builder::EffectAnalysis::graphReachesAtomic(const compile_graph_ptr_t &graph) const {
    std::unordered_set<const DraftGraphBuilder *> visited;
    std::function<bool(const compile_graph_ptr_t &)> walk;
    walk = [&](const compile_graph_ptr_t &callee) {
        if (callee == nullptr || !visited.insert(callee.get()).second) {
            return false;
        }
        const auto &calleeDraft = callee->transaction().graph();
        for (uint32_t region = 1; region < calleeDraft.regionCount(); ++region) {
            if (calleeDraft.region(region).kind == runtime::GCRegionKind::Atomic) {
                return true;
            }
        }
        // One judgment of "does this graph have a body", the same one the owner's `bodyFacts`
        // hook and `Resolver::callBodyFacts` read (Builder::graphBodyPlace): never by counting
        // nodes -- a declaration graph is made with a port node for every parameter.
        switch (host_->graphBodyPlace(callee.get())) {
        case runtime::GraphBodyPlace::Record: {
            // A graph a hit left as a placeholder answers from the facts its record carried; a
            // record that does not name the fact is not a hit, so the placeholder without one is
            // the compiler's own defect.
            const auto facts = bodyFactsGraphs_.find(callee.get());
            if (facts != bodyFactsGraphs_.end()) {
                return facts->second.reachesAtomic;
            }
            host_->reportInternalError(
                nullptr,
                std::format(
                    "The cached graph '{}' of unit '{}' has no body and no recorded atomic "
                    "fact: a record that does not name the fact is not a hit.",
                    callee->name(),
                    callee->cachedPlaceholderUnit()));
            return false;
        }
        case runtime::GraphBodyPlace::NativeDeclaration:
            // A body-less declaration -- a native function's declaration or a rule's binding graph
            // -- has no atomic region of its own, and the calls it makes are its
            // implementation's, not a graph's.
            return false;
        case runtime::GraphBodyPlace::Here:
            break;
        }
        for (draft_node_ref_t id = 0; id < calleeDraft.nodeSlotCount(); ++id) {
            if (!calleeDraft.alive(id) ||
                runtime::kindFactsOf(nodeKindOf(calleeDraft.ref(id))).effect !=
                    runtime::EffectContribution::Callee) {
                continue;
            }
            if (walk(callee->funcTarget(calleeDraft.ref(id)))) {
                return true;
            }
        }
        return false;
    };
    return walk(graph);
}

void Builder::EffectAnalysis::settleAtomicBlock(AtomicBlock &block) {
    DraftGraphBuilder *graph = block.graph.get();
    FunctionType *type       = graph->funcType();
    if (type == nullptr) {
        return; // the body did not build; its error is reported already
    }
    runtime::GraphTransaction &transaction = graph->transaction();
    const auto &draft                      = transaction.graph();
    const auto originOf = [&](draft_node_ref_t id) { return draft.nodeOrigin(id); };
    // Whether a node is the block's own: in its region or in one inside it.
    const auto inside = [&](draft_node_ref_t id) {
        uint32_t region = draft.nodeRegion(id);
        for (uint32_t steps = 0; region != 0 && steps <= draft.regionCount(); ++steps) {
            if (region == block.region) {
                return true;
            }
            region = draft.region(region).parent;
        }
        return false;
    };
    // The direct-call half of the nesting rule: the callee is known at compile time, so its body's
    // atomic regions are read here and the call is refused where it stands. A wrapper is known too:
    // a direct call inside the callee reaches the same kind of region, so the reading follows the
    // calls whose target is known (a call through a function value has no target and stops the
    // reading). That other half is the runtime guard's: what a function value reaches is not known
    // until it runs, and the block's guard refuses the nested entry at run time. The reading is
    // `graphReachesAtomic`: a callee a hit left without a body answers from the facts its record
    // carried, so a cache hit refuses the same nested call the cold compile does.

    BodyReach walk;
    walk.reach.mode = sem::ResourceSignature::Mode::Concrete;
    numberBodyPorts(walk, graph, transaction, *type);
    const runtime::ResourceOwner owner = host_->resourceOwner();
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id) || !inside(id)) {
            continue;
        }
        const runtime::EffectContribution effect =
            runtime::kindFactsOf(nodeKindOf(draft.ref(id))).effect;
        if (effect == runtime::EffectContribution::None ||
            effect == runtime::EffectContribution::Loop) {
            continue;
        }
        const runtime::NodeResources read = runtime::resourcesOf(owner, draft, id);
        recordNodeResources(walk, graph, transaction, id, read);
        const bool placed = !walk.unplaceable;
        if (!placed) {
            walk.unknown.push_back(
                {.node = id, .what = "an operation whose resources cannot be placed"});
            walk.unplaceable = false;
        }
        if (placed && effect == runtime::EffectContribution::Callee &&
            graphReachesAtomic(graph->funcTarget(draft.ref(id)))) {
            host_->diags_->of(SemanticDiag::AtomicNested).atOrigin(originOf(id)).commit();
            return;
        }
    }
    if (!walk.unknown.empty()) {
        for (const BodyReach::Unknown &unknown : walk.unknown) {
            host_->diags_->of(SemanticDiag::AtomicUnknownFootprint)
                .atOrigin(originOf(unknown.node))
                .commit(unknown.what);
        }
        return;
    }

    // What the block touches: the ambient resources by name, and the handles by the key of the
    // value that names them -- the one key every ordering of effects on a resource uses.
    struct Ambient {
        sem::ResourceModifiers modifiers;
        draft_node_ref_t node = 0;
    };
    struct Held {
        std::string key;
        draft_node_ref_t root = 0;
    };
    std::map<std::string, Ambient> ambient;
    std::vector<Held> held;
    std::optional<draft_node_ref_t> unnamed;
    for (const BodyReach::Touch &touch : walk.touches) {
        if (touch.ambient) {
            Ambient &use  = ambient.try_emplace(touch.name, Ambient{{}, touch.node}).first->second;
            use.modifiers = sem::uniteModifiers(use.modifiers, touch.modifiers);
            continue;
        }
        std::string key;
        draft_node_ref_t root = 0;
        if (!handleKeyOf(walk, graph, transaction, *touch.value, key, &root)) {
            unnamed = touch.node;
            continue;
        }
        if (std::none_of(held.begin(), held.end(), [&](const Held &h) { return h.key == key; })) {
            held.push_back({key, root});
        }
    }

    std::vector<runtime::AtomicLock> locks;
    const auto lockOfHandle = [&](std::string name, draft_node_ref_t root) {
        runtime::AtomicLock lock;
        lock.name  = std::move(name);
        lock.value = root;
        lock.type  = nodeTypeOf(draft.ref(root));
        return lock;
    };
    const auto lockOfAmbient = [&](const std::string &key) {
        runtime::AtomicLock lock;
        lock.name    = sem::resourceDisplayName(key);
        lock.ambient = true;
        return lock;
    };

    if (block.written.empty()) {
        // The footprint is the lock set. A handle the block makes itself is the block's own and
        // locks nothing: no other round can hold it.
        if (unnamed.has_value()) {
            host_->diags_->of(SemanticDiag::AtomicUnknownFootprint)
                .atOrigin(originOf(*unnamed))
                .commit("a handle the compiler cannot tell from another");
            return;
        }
        for (const auto &[name, use] : ambient) {
            (void)use;
            locks.push_back(lockOfAmbient(name));
        }
        // A handle has no name of its own in the graph: it is shown by the resource it is, and
        // numbered when the block holds several of one.
        std::map<std::string, size_t> seen;
        for (const Held &h : held) {
            if (inside(h.root)) {
                continue;
            }
            std::string name = sem::handleResourceName(nodeTypeOf(draft.ref(h.root)));
            const size_t at  = seen[name]++;
            locks.push_back(lockOfHandle(at == 0 ? name : name + "#" + std::to_string(at), h.root));
        }
    } else {
        // A group written in the list is several entries sharing one place: it is untouched only
        // when none of its members is.
        std::map<camel::source::origin_id_t, bool> touchedAt;
        for (size_t i = 0; i < block.written.size(); ++i) {
            const GCT::AtomicLock &written = block.written[i];
            bool touched                   = false;
            if (!written.resource.empty()) {
                touched = ambient.contains(written.resource);
                locks.push_back(lockOfAmbient(written.resource));
            } else {
                const node_handle_t value = block.values[i];
                // The handle is the list's, kept from where the block was written, and an entry is
                // refused here when it is not a node whose type this reading can use: the handle is
                // empty, it names a node of another graph, or what it names is not a handle type.
                // The first two questions are asked before the type is read, so an empty handle
                // reaches the diagnostic instead of ending on `nodeTypeOf`'s guard.
                if (value == nullptr || nodeGraphOf(value) != graph ||
                    !sem::isHandleType(nodeTypeOf(value))) {
                    host_->diags_->of(SemanticDiag::AtomicEntryNotAResource)
                        .atOrigin(written.origin)
                        .commit(written.text);
                    continue;
                }
                std::string key;
                draft_node_ref_t root = nodeIdOf(value);
                const bool keyed      = handleKeyOf(walk, graph, transaction, root, key, &root);
                touched = unnamed.has_value() ||
                          (keyed && std::any_of(held.begin(), held.end(), [&](const Held &h) {
                               return h.key == key;
                           }));
                locks.push_back(lockOfHandle(written.text, root));
            }
            touchedAt[written.origin] = touchedAt[written.origin] || touched;
        }
        std::set<camel::source::origin_id_t> warned;
        for (const GCT::AtomicLock &written : block.written) {
            if (!touchedAt[written.origin] && warned.insert(written.origin).second) {
                host_->diags_->of(SemanticDiag::AtomicListedUntouched)
                    .atOrigin(written.origin)
                    .commit(written.text);
            }
        }
        }
    runtime::setAtomicLocks(transaction.edit(), block.region, locks);
}

// ---- the builder's queries forward to the program's one analysis -------------------------------
// The walk is defined here and nowhere else. These forwarders keep the call sites that ask a
// builder; each sets the unit builder whose records and helpers the query reads.

bool Builder::isEffectNode(DraftGraphBuilder *graph, node_handle_t node) const {
    return effects().withHost(*this).isEffectNode(graph, node);
}

bool Builder::writesOutsideAtLoad(DraftGraphBuilder *graph, node_handle_t node) const {
    return effects().withHost(*this).writesOutsideAtLoad(graph, node);
}

bool Builder::callIsChainStatement(node_handle_t node) {
    return effects().withHost(*this).callIsChainStatement(currGraph_.get(), node);
}

bool Builder::writesForRegionOf(DraftGraphBuilder *graph, node_handle_t node) const {
    return effects().withHost(*this).writesForRegionOf(graph, node);
}

std::optional<camel::core::sem::ResourceSignature> Builder::nodeReachOf(
    DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only, NodeOrdering *ordering,
    std::optional<draft_node_ref_t> regionOwner, bool withoutOpenCallback,
    const runtime::ResourceOwner *owner) const {
    return effects()
        .withHost(*this)
        .nodeReachOf(graph, only, ordering, regionOwner, withoutOpenCallback, owner);
}

void Builder::resolveOpenReturnStream(const compile_graph_ptr_t &graph) {
    effects().withHost(*this).resolveOpenReturnStream(graph);
}

void Builder::resolveOpenReturnMembers(const compile_graph_ptr_t &graph) {
    if (graph == nullptr || graph->funcType() == nullptr) {
        return;
    }
    Type *exitType = graph->funcType()->exitType();
    if (exitType == nullptr || !isOpenResource(exitType)) {
        return;
    }
    const auto &view                      = graph->view();
    const runtime::gc_node_ref_t returned = view.returnNode();
    if (returned == runtime::kInvalidNodeRef) {
        return;
    }
    node_handle_t value = behindSyncGate(view.ref(returned));
    if (value == nullptr) {
        return;
    }
    Type *returnedType = nodeTypeOf(value);
    if (returnedType == nullptr) {
        return;
    }
    // The returned value's own type fills the open members of the declared return: a returned
    // formal carries the instance the call fixed, a returned join carries what either arm
    // carries, and a value still open leaves the return open.
    Type *filled = fillOpenResources(exitType, returnedType);
    if (filled == nullptr || filled == exitType) {
        return;
    }
    graph->setExitType(filled);
    const auto retype = [&](runtime::gc_node_ref_t id) {
        if (id == runtime::kInvalidNodeRef) {
            return;
        }
        node_handle_t node = view.ref(id);
        if (node == nullptr) {
            return;
        }
        Type *type = nodeTypeOf(node);
        if (type == nullptr || !isOpenResource(type)) {
            return;
        }
        Type *nodeFilled = fillOpenResources(type, returnedType);
        if (nodeFilled != nullptr && nodeFilled != type) {
            setNodeType(node, nodeFilled);
        }
    };
    retype(view.outputNode());
    retype(view.exitNode());
    retype(returned);
    retype(nodeIdOf(value));
}

void Builder::resolveRepetitionStreamResources(const compile_graph_ptr_t &graph, bool early) {
    effects().withHost(*this).resolveRepetitionStreamResources(graph, early);
}

void Builder::writeRepetitionResultType(node_handle_t node, Type *type) {
    if (node == nullptr) {
        return;
    }
    if (type != nullptr && nodeTypeOf(node) != type) {
        setNodeType(node, type);
    }
    effects().withHost(*this).settleRepetitionStreamNode(currGraph_, node, /*early=*/true);
}

bool Builder::recordResourceConflict(
    const camel::core::type::Type &left, const camel::core::type::Type &right) {
    return effects().withHost(*this).recordResourceConflict(left, right);
}

} // namespace camel::compile::gir
