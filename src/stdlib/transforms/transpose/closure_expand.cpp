// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The closure-call rule of skeleton 6.1, written once: a call of a closure is a call of its code
 * with the captures as leading ordinary parameters. `closure_expand.h` says what it answers and
 * why the graph is a copy in a group of its own; this file builds the copy and keeps the cache the
 * probes share.
 */

#include "transpose/closure_expand.h"

#include "transpose/cotangent.h"

#include "camel/core/type/composite/func.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

namespace rt = camel::runtime;

struct ExpansionCache {
    std::map<std::string, std::unique_ptr<ClosureExpansion>> entries;

    const ClosureExpansion *find(const std::string &key) const {
        const auto known = entries.find(key);
        return known != entries.end() ? known->second.get() : nullptr;
    }
    const ClosureExpansion *add(const std::string &key, std::unique_ptr<ClosureExpansion> made) {
        const ClosureExpansion *answer = made.get();
        entries.emplace(key, std::move(made));
        return answer;
    }
};

std::shared_ptr<ExpansionCache> makeExpansionCache() { return std::make_shared<ExpansionCache>(); }

namespace {

std::string pointerKey(const void *value) {
    return std::to_string(reinterpret_cast<std::uintptr_t>(value));
}

ExpansionCache &cacheOf(TransposeState &state) {
    if (!state.expansions) {
        state.expansions = makeExpansionCache();
    }
    return *state.expansions;
}

/// The ports of `code` that carry its `captures` captured values. A code only ever used as a value
/// keeps them as closure ports; a code a direct call parameterized (`captures.cpp`) has them as
/// `with` ports after its declared ones. One reading for the two shapes.
bool capturePortsOf(
    const rt::GCGraph *code, size_t captures, std::vector<gc_node_ref_t> &capturePorts,
    std::string &why) {
    const FunctionType *const type = code->funcType();
    const size_t declaredWiths     = type != nullptr ? type->withTypesCount() : 0;
    const std::vector<gc_node_ref_t> closure(
        code->closureNodes().begin(),
        code->closureNodes().end());
    const std::vector<gc_node_ref_t> withs(code->withPorts().begin(), code->withPorts().end());
    if (captures == 0) {
        if (!closure.empty()) {
            why = "the-closure-has-captures-the-call-does-not-name";
            return false;
        }
        return true;
    }
    if (closure.size() == captures && withs.size() == declaredWiths) {
        capturePorts.assign(closure.begin(), closure.end());
        return true;
    }
    if (closure.empty() && withs.size() == declaredWiths + captures) {
        capturePorts.assign(
            withs.begin() + static_cast<std::ptrdiff_t>(declaredWiths),
            withs.end());
        return true;
    }
    why = "the-closure-has-no-port-for-its-captures";
    return false;
}

/// The declared `with` and ordinary ports of `code`, with the captures removed from the list they
/// stood in, in the order the signature names them. The signature and its port lists agree one to
/// one; a code that declares a `()` parameter has no port for it and is refused rather than read
/// one place off.
bool declaredPortsOf(
    const rt::GCGraph *code, std::vector<gc_node_ref_t> &normPorts,
    std::vector<gc_node_ref_t> &withPorts, std::string &why) {
    const FunctionType *const type = code->funcType();
    normPorts.assign(code->normPorts().begin(), code->normPorts().end());
    withPorts.assign(code->withPorts().begin(), code->withPorts().end());
    const size_t declaredWiths = type != nullptr ? type->withTypesCount() : 0;
    if (withPorts.size() > declaredWiths) {
        withPorts.resize(declaredWiths);
    }
    if (normPorts.size() != (type != nullptr ? type->normTypesCount() : 0)) {
        why = "the-closure-declares-a-unit-parameter";
        return false;
    }
    if (withPorts.size() != declaredWiths) {
        why = "the-closure-has-no-port-for-a-with-parameter";
        return false;
    }
    return true;
}

/// True when a node of `code` calls `code` itself. A recursive call names the original code, and
/// the copy -- whose signature leads with the captures -- would not be the function the call names,
/// so the expansion is refused by name instead of answering for a different function.
bool callsItself(TransposeState &state, const rt::GCGraph *code) {
    for (size_t at = 0; at < code->nodeCount(); ++at) {
        const gc_node_ref_t ref      = static_cast<gc_node_ref_t>(at);
        const rt::GCNode *const node = code->node(ref);
        if (node == nullptr ||
            (node->kind != rt::GCNodeKind::Func && node->kind != rt::GCNodeKind::Bind)) {
            continue;
        }
        if (code->calleeIdOf(ref) == code->id()) {
            return true;
        }
        if (node->kind == rt::GCNodeKind::Func && !rt::isValid(code->calleeIdOf(ref)) &&
            state.program != nullptr) {
            const rt::GCGraph *const named =
                state.program->calleeOf(state.program->enclosingTable(*code), *code, ref);
            if (named == code) {
                return true;
            }
        }
    }
    return false;
}

/// The signature of the copy: the code's `with` parameters and result, the captures as leading
/// ordinary parameters, the code's own ordinary parameters after them.
FunctionType *expandedTypeOf(const FunctionType *source, const std::vector<Type *> &captures) {
    camel::core::type::param_vec_t withParams;
    for (size_t i = 0; i < source->withTypesCount(); ++i) {
        withParams.emplace_back(source->withTypeAt(i), source->withIsVarAt(i));
    }
    camel::core::type::param_vec_t normParams;
    for (Type *const type : captures) {
        normParams.emplace_back(type, false);
    }
    for (size_t i = 0; i < source->normTypesCount(); ++i) {
        normParams.emplace_back(source->normTypeAt(i), source->normIsVarAt(i));
    }
    return FunctionType::create(withParams, normParams, source->exitType());
}

/// The capture types of `code`'s capture ports, refusing a capture that has no value to carry.
bool captureTypesOf(
    const rt::GCGraph *code, size_t captures, std::vector<Type *> &types, std::string &why) {
    std::vector<gc_node_ref_t> capturePorts;
    if (!capturePortsOf(code, captures, capturePorts, why)) {
        return false;
    }
    if (capturePorts.size() != captures) {
        why = "the-closure-has-no-port-for-its-captures";
        return false;
    }
    for (const gc_node_ref_t port : capturePorts) {
        const rt::GCNode *const node = code->node(port);
        Type *const type = node != nullptr ? const_cast<Type *>(node->dataType()) : nullptr;
        if (type == nullptr || isUnitType(type)) {
            why = "the-capture-is-a-unit";
            return false;
        }
        types.push_back(type);
    }
    return true;
}

/// Registers the clone's graph-level facts the plain clone leaves to the caller (the plain clone
/// copies the nodes, the references and the regions, and not the entry, exit or flags).
void finishCopy(
    rt::GraphDraft &draft, const rt::GCGraph *source, const rt::DraftGraphCloneResult &cloned) {
    if (cloned.entryNode != rt::kInvalidNodeRef) {
        draft.setEntryNode(cloned.entryNode);
    }
    if (cloned.exitNode != rt::kInvalidNodeRef) {
        draft.setExitNode(cloned.exitNode);
    }
    if (cloned.outputNode != rt::kInvalidNodeRef) {
        draft.setOutputNode(cloned.outputNode);
    }
    if (cloned.returnNode != rt::kInvalidNodeRef) {
        draft.setReturnNode(cloned.returnNode, cloned.returnKind);
    }
    draft.setClosureType(nullptr);
    draft.setFlags(source->flags());
    draft.setDeclarationFacts(source->declarationFacts());
}

} // namespace

const ClosureExpansion *expandedClosureCode(
    TransposeState &state, const rt::GCGraph *code, size_t captures, std::string &why) {
    if (code == nullptr || code->funcType() == nullptr) {
        why = "the-closure-has-no-code";
        return nullptr;
    }
    if (code->lineage() != rt::kInvalidGraphId) {
        why = "the-closure-is-a-lifted-function";
        return nullptr;
    }
    ExpansionCache &cache = cacheOf(state);
    const std::string key = "code|" + pointerKey(code) + "|" + std::to_string(captures);
    if (const ClosureExpansion *known = cache.find(key); known != nullptr) {
        return known;
    }
    if (callsItself(state, code)) {
        why = "the-closure-calls-itself";
        return nullptr;
    }
    auto expansion = std::make_unique<ClosureExpansion>();
    if (!captureTypesOf(code, captures, expansion->captures, why)) {
        return nullptr;
    }
    std::vector<gc_node_ref_t> capturePorts;
    if (!capturePortsOf(code, captures, capturePorts, why)) {
        return nullptr;
    }
    std::vector<gc_node_ref_t> normPorts;
    std::vector<gc_node_ref_t> withPorts;
    if (!declaredPortsOf(code, normPorts, withPorts, why)) {
        return nullptr;
    }
    auto group             = std::make_unique<rt::GraphDraftGroup>(state.context, state.program);
    const std::string name = std::string(code->name()) + "__closure";
    const GraphId id       = group->reserve(name, name, code->nameComesFromSource());
    rt::DraftGraphCloneResult cloned;
    {
        auto &transaction = group->transaction(id);
        auto &draft       = transaction.edit();
        cloned            = rt::cloneRuntimeGraphIntoDraft(transaction, code);
        draft.setFuncType(expandedTypeOf(code->funcType(), expansion->captures));
        for (const gc_node_ref_t port : capturePorts) {
            draft.appendNormPort(port);
            // A capture the code kept as a closure port is now a leading ordinary parameter: it is
            // no longer a capture the copied graph would read from its environment.
            draft.removeClosureNode(port);
        }
        for (const gc_node_ref_t port : normPorts) {
            draft.appendNormPort(port);
        }
        for (const gc_node_ref_t port : withPorts) {
            draft.appendWithPort(port);
        }
        finishCopy(draft, code, cloned);
    }
    group->encode();
    // The group keeps the graph alive for the cache's lifetime; the walk transposes a graph and
    // reads it the way every callee graph is read (`entry.cpp` returns the encoded graph the same
    // way, the draft's view being the only one that holds it).
    expansion->graph   = const_cast<rt::GCGraph *>(group->encoded(id));
    expansion->program = group->program();
    if (expansion->graph == nullptr) {
        why = "the-expansion-did-not-encode";
        return nullptr;
    }
    expansion->group = std::move(group);
    return cache.add(key, std::move(expansion));
}

const ClosureExpansion *expandedCalleeOverBind(
    TransposeState &state, const rt::GCGraph *callee, bool atWith, size_t slot,
    const rt::GCGraph *code, size_t captures, std::string &why) {
    if (callee == nullptr || callee->funcType() == nullptr || code == nullptr ||
        code->funcType() == nullptr) {
        why = "the-closure-has-no-code";
        return nullptr;
    }
    if (code->lineage() != rt::kInvalidGraphId || callee->lineage() != rt::kInvalidGraphId) {
        why = "the-closure-is-a-lifted-function";
        return nullptr;
    }
    if (!callee->closureNodes().empty()) {
        why = "the-callee-is-a-closure-code";
        return nullptr;
    }
    if (callsItself(state, callee) || callsItself(state, code)) {
        why = "the-closure-calls-itself";
        return nullptr;
    }
    ExpansionCache &cache = cacheOf(state);
    const std::string key = std::string("bind|") + pointerKey(callee) + "|" + pointerKey(code) +
                            "|" + (atWith ? "w" : "n") + std::to_string(slot) + "|" +
                            std::to_string(captures);
    if (const ClosureExpansion *known = cache.find(key); known != nullptr) {
        return known;
    }
    auto expansion = std::make_unique<ClosureExpansion>();
    if (!captureTypesOf(code, captures, expansion->captures, why)) {
        return nullptr;
    }
    const FunctionType *const calleeType = callee->funcType();
    if (atWith ? slot >= calleeType->withTypesCount() : slot >= calleeType->normTypesCount()) {
        why = "the-bound-value-is-not-a-parameter";
        return nullptr;
    }
    if (callee->normPorts().size() != calleeType->normTypesCount() ||
        callee->withPorts().size() != calleeType->withTypesCount()) {
        why = atWith ? "the-callee-has-a-capture-with-parameter"
                     : "the-callee-declares-a-unit-parameter";
        return nullptr;
    }
    auto group             = std::make_unique<rt::GraphDraftGroup>(state.context, state.program);
    const std::string name = std::string(callee->name()) + "__with_" + code->name();
    const GraphId id       = group->reserve(name, name, callee->nameComesFromSource());
    rt::DraftGraphCloneResult cloned;
    {
        auto &transaction = group->transaction(id);
        auto &draft       = transaction.edit();
        cloned            = rt::cloneRuntimeGraphIntoDraft(transaction, callee);
        const std::vector<gc_node_ref_t> normPorts(
            cloned.normPorts.begin(),
            cloned.normPorts.end());
        const std::vector<gc_node_ref_t> withPorts(
            cloned.withPorts.begin(),
            cloned.withPorts.end());
        const gc_node_ref_t bound = atWith ? withPorts[slot] : normPorts[slot];
        std::vector<gc_node_ref_t> capturePorts;
        capturePorts.reserve(expansion->captures.size());
        for (Type *const type : expansion->captures) {
            capturePorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        }
        const gc_node_ref_t bind = draft.addBindNode(
            code->id(),
            const_cast<FunctionType *>(code->funcType()),
            capturePorts,
            draft.allocateRuntimeSlot(const_cast<FunctionType *>(code->funcType())));
        draft.addDependency(code->id());
        camel::core::type::param_vec_t withParams;
        for (size_t i = 0; i < calleeType->withTypesCount(); ++i) {
            if (atWith && i == slot) {
                continue;
            }
            withParams.emplace_back(calleeType->withTypeAt(i), calleeType->withIsVarAt(i));
        }
        camel::core::type::param_vec_t normParams;
        for (Type *const type : expansion->captures) {
            normParams.emplace_back(type, false);
        }
        for (size_t i = 0; i < calleeType->normTypesCount(); ++i) {
            if (!atWith && i == slot) {
                continue;
            }
            normParams.emplace_back(calleeType->normTypeAt(i), calleeType->normIsVarAt(i));
        }
        draft.setFuncType(FunctionType::create(withParams, normParams, calleeType->exitType()));
        // Every node that read the bound port reads the value it now stands for: the closure the
        // caller handed there, as a `Bind` of the code over the new leading parameters. The uses
        // are replaced through the draft's own replace-by-producer operations, so the edge kinds
        // they stand in (an argument, a `with` argument, an order or a value name) are the
        // semantic layer's to walk and not this file's to read.
        draft.replaceAllNormUses(bound, bind);
        draft.replaceAllWithUses(bound, bind);
        draft.replaceAllOrderUses(bound, bind);
        draft.replaceAllValueUses(bound, bind);
        for (const gc_node_ref_t port : capturePorts) {
            draft.appendNormPort(port);
        }
        for (size_t i = 0; i < normPorts.size(); ++i) {
            if (!atWith && i == slot) {
                continue;
            }
            draft.appendNormPort(normPorts[i]);
        }
        for (size_t i = 0; i < withPorts.size(); ++i) {
            if (atWith && i == slot) {
                continue;
            }
            draft.appendWithPort(withPorts[i]);
        }
        finishCopy(draft, callee, cloned);
        draft.eraseNode(bound);
    }
    group->encode();
    // The group keeps the graph alive for the cache's lifetime; the walk transposes a graph and
    // reads it the way every callee graph is read (`entry.cpp` returns the encoded graph the same
    // way, the draft's view being the only one that holds it).
    expansion->graph   = const_cast<rt::GCGraph *>(group->encoded(id));
    expansion->program = group->program();
    if (expansion->graph == nullptr) {
        why = "the-expansion-did-not-encode";
        return nullptr;
    }
    expansion->group = std::move(group);
    return cache.add(key, std::move(expansion));
}

} // namespace camel::transforms
