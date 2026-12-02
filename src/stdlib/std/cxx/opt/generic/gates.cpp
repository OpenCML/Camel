// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Move a forwarding gate's waits to its consumers without moving the value's producer. */

#include "camel/runtime/control.h"
#include "graph/graph_view.h"
#include "camel/runtime/effect_liveness.h"
#include "graph/graph_view.h"
#include "rewrite.h"

#include <algorithm>
#include <vector>

namespace camel::passes::generic {
using namespace camel::runtime;

bool bypassValueGate(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t id, size_t &edgeBudget) {
    auto &draft = transaction.edit();
    const auto *gate = draft.header(id);
if (!gate || gate->kind != GCNodeKind::Gate || !edgeBudget || !isReplaceable(transaction, id) ||
        draft.normInputsOf(id).size() != 1 || !draft.withInputsOf(id).empty()) {
        return false;
    }
    // What a gate carries is a wait (docs/design/effects/plan.cn.md 5.5, the enabling condition of
    // this rewrite): a gate with no wait is a plain forwarding node and has nothing to move. This is
    // a structural question, not the liveness answer: no gate is an effect of its own, so a gate
    // with a wait stands as `HasNoCredential` in `effectStandingOf` (camel/runtime/effect_liveness.h)
    // and that function cannot answer this. The wait is read here, in its two kinds, and the reading
    // says what it is -- `effectLivenessFacts` does not carry it, since one name spelled three ways
    // at four call sites hid what it meant.
    //
    // A wait is read in either kind (docs/design/effects/edges.cn.md 5.3): the control edge the
    // kind still exists under, and the sync edge that replaces it -- a GATE's wait is the chain's
    // tail, and the sync edge is what names it once the control edge is gone.
    const bool waitOnAChain = !draft.syncInputsOf(id).empty();
    const bool carriesWait  = !draft.ctrlInputsOf(id).empty() || waitOnAChain;
    if (!carriesWait) {
        return false;
    }
    // A gate that waits through the sync edge of a block's chain carries that chain: the statements
    // before it run because the graph's result is reached through them (docs/design/effects/
    // edges.cn.md 2 and 5.3), so moving its wait to its consumers steps over them. It stays, the
    // way the gate a function returns through stays (isFoldable, generic.cpp).
    if (waitOnAChain) {
        return false;
    }
    const size_t valueUses = draft.normUsersOf(id).size() + draft.withUsersOf(id).size();
    const size_t allUses   = valueUses + draft.ctrlUsersOf(id).size();
    // Unread gates have their own DCE rule. Bound both local inspection and potential fanout
    // before allocating scratch storage; retaining a shared barrier can be cheaper than
    // materializing the Cartesian product of waits and consumers.
    //
    // `valueUses == 0` is also the last-reader question this rewrite has to answer before it erases
    // anything, and the answer it gives is "not mine": a gate nobody reads is the only reader of
    // what it forwards, so this rewrite -- which moves the gate's waits to consumers that need not
    // exist -- would take that read away with the gate. It is left to the rule that dissolves
    // unordered gates (src/runtime/draft.cpp, `dissolveUnorderedGates`), which hands the place the
    // gate held to the node it read instead of dropping it.
    // The control inputs are counted for the fan-out bound: they multiply the waits this
    // rewrite moves to the consumers. They stop existing with the kind (see `carriesWait` above,
    // and docs/design/effects/plan.cn.md 5.5), and this bound goes with the rewrite above it.
    if (!valueUses || allUses > 64 || draft.ctrlInputsOf(id).size() > 64)
        return false;

    struct User {
        gc_node_ref_t id;
        bool control = false;
    };
    std::vector<User> users;
    const auto addUser = [&](gc_node_ref_t user, bool control) {
        auto it = std::ranges::find(users, user, &User::id);
        if (it == users.end())
            users.push_back({user, control});
        else
            it->control |= control;
    };
    for (auto inputs : {draft.normUsersOf(id), draft.withUsersOf(id)}) {
        for (auto user : inputs) {
            const auto *h = draft.header(user);
            // the merge's values are alternatives. A CTRL edge to merge would wait for a producer
            // in an unselected arm. Keep the gate until a branch-aware rewrite can place
            // that wait inside the right arm. BRCH context values are conservative too.
            if (!h || draft.view().kindOf(user) == camel::graph::NodeKind::Brch)
                return false;
            addUser(user, false);
        }
    }
    for (auto user : draft.ctrlUsersOf(id))
        addUser(user, true);
    const auto predecessors = controlFrontier(transaction, draft.ctrlInputsOf(id));
    const auto controlUsers = std::ranges::count_if(users, [](const auto &u) { return u.control; });
    const size_t cost       = predecessors.size() * users.size() + controlUsers;
    if (cost > 64 || cost > edgeBudget ||
        cost > draft.ctrlInputsOf(id).size() + controlUsers + 1 + 8)
        return false;

    const auto value = draft.normInputsOf(id).front();
    draft.replaceAllValueUses(id, value);
    for (const auto &user : users) {
        if (user.control) {
            draft.unlinkInput(DraftEdgeKind::Ctrl, user.id, id);
            // A control-only user also waited for value production, not just the gate's
            // explicit CTRL inputs. Keep that completion (and any fault in the producer).
            appendControlDependency(transaction, value, user.id);
        }
        // A wait the gate carried through the chain of its `sync` block is handed on in that kind:
        // the consumer that is a statement of the block follows the same predecessor through the
        // sync edge.
        for (gc_node_ref_t predecessor : draft.syncInputsOf(id)) {
            handOverSyncWait(transaction, predecessor, user.id);
        }
        for (auto predecessor : predecessors) {
            appendControlDependency(transaction, predecessor, user.id);
        }
    }
    draft.eraseNode(id);
    edgeBudget -= cost;
    return true;
}
} // namespace camel::passes::generic
