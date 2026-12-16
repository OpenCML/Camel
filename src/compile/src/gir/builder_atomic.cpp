// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The `atomic` blocks of a program (design concurrency, layer 4): what each one locks, and what
 * it is refused for.
 *
 * A block is a region of the body it is written in (builder.cpp#visitExecNode opens it); what it
 * touches is read here, after the bodies are measured, because a call inside it reaches what its
 * callee settled at. The reading is the one every footprint takes (`BodyReach`, builder_resources
 * .cpp): an operator's declaration, a callee's signature, the signature of a function value.
 *
 * Without a list the block locks everything it touches. With a list it locks exactly the listed
 * resources: a listed one nothing touches is a warning, and an `exclusive` resource that is touched
 * and not listed is an error, because that resource must not interleave with another round whatever
 * the list says. An operator with no effect record in the block is an error: what it touches is not
 * known, and the block is not given a guess.
 */

#include "builder.h"
#include "builder_helpers.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/atomic_region.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace std;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

void Builder::checkAtomicBlocks() {
    for (AtomicBlock &block : atomicBlocks_) {
        if (block.unit != currentUnit() || block.region == 0) {
            continue;
        }
        // A body that did not build is not one this check can read; its error is reported already.
        const bool built = std::any_of(
            currentUnit()->builtBodies.begin(),
            currentUnit()->builtBodies.end(),
            [&](const compile_graph_ptr_t &body) { return body == block.graph; });
        if (!built) {
            continue;
        }
        settleAtomicBlock(block);
        block.region = 0; // settled: a later module's pass over the list leaves it alone
    }
}

void Builder::settleAtomicBlock(AtomicBlock &block) {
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

    BodyReach walk;
    walk.reach.mode = sem::ResourceSignature::Mode::Concrete;
    numberBodyPorts(walk, graph, transaction, *type);
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id) || !inside(id)) {
            continue;
        }
        walk.current = id;
        bool placed  = true;
        switch (nodeKindOf(draft.ref(id))) {
        case runtime::GCNodeKind::Oper:
            placed = reachOfOper(graph, transaction, walk, id);
            break;
        case runtime::GCNodeKind::Func:
            placed = reachOfFunc(graph, transaction, walk, id);
            break;
        case runtime::GCNodeKind::Call:
            placed = reachOfCall(graph, transaction, walk, id);
            break;
        default:
            break;
        }
        if (!placed) {
            walk.unknown.push_back(
                {.node = id, .what = "an operation whose resources cannot be placed"});
        }
    }
    if (!walk.unknown.empty()) {
        for (const BodyReach::Unknown &unknown : walk.unknown) {
            diags_->of(SemanticDiag::AtomicUnknownFootprint)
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
            diags_->of(SemanticDiag::AtomicUnknownFootprint)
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
        std::set<std::string> listedAmbient;
        // A group written in the list is several entries sharing one place: it is untouched only
        // when none of its members is.
        std::map<camel::source::origin_id_t, bool> touchedAt;
        for (size_t i = 0; i < block.written.size(); ++i) {
            const GCT::AtomicLock &written = block.written[i];
            bool touched                   = false;
            if (!written.resource.empty()) {
                listedAmbient.insert(written.resource);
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
                    diags_->of(SemanticDiag::AtomicEntryNotAResource)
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
                diags_->of(SemanticDiag::AtomicListedUntouched)
                    .atOrigin(written.origin)
                    .commit(written.text);
            }
        }
        for (const auto &[name, use] : ambient) {
            if (use.modifiers.exclusive && !listedAmbient.contains(name)) {
                diags_->of(SemanticDiag::AtomicUnlistedExclusive)
                    .atOrigin(originOf(use.node))
                    .commit(sem::resourceDisplayName(name));
            }
        }
    }
    runtime::setAtomicLocks(transaction.edit(), block.region, locks);
}

} // namespace camel::compile::gir
