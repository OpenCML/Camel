// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The round of a loop copied into a repetition's body, and what a rewrite leaves behind once the
 * loop stands as a repetition.
 *
 * A rewrite that turns a loop into a repetition copies the nodes of the round's value, in the
 * order their inputs are copied, into the repetition's body region, reading the element and the
 * round number through the repetition's own ports. What the rewrites share is that order
 * (`coneOrdered`), the copy of one round (`copyRound`), and the sweep that erases the nodes the
 * rewrite left with no reader (`eraseWhenUnread`): the answers to "which node of the round comes
 * first" and "how many passes may erasing the dead take" are written once here, so `loop_to_each`
 * and the rewrites that follow it (`split`, `tail_loop`, `rule_expand`) do not each carry their
 * own. What stands the repetition in the loop's place is not here: the caller passes the
 * `EachRound` the repetition hands out and names, in its `At`, the node the repetition stands for.
 */

#pragma once

#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include "node_order.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

/// Orders `cone` as the dependency order of its nodes: a node comes after the nodes it reads.
/// `why` answers a node the order does not hold.
inline bool coneOrdered(
    const camel::runtime::GCGraph &source, const std::vector<camel::runtime::gc_node_ref_t> &cone,
    std::vector<camel::runtime::gc_node_ref_t> &order, const char *whyUnknown, std::string &why) {
    using camel::runtime::gc_node_ref_t;
    std::vector<char> seen(source.nodeCount(), 0);
    // Which nodes the cone names, by node number: one mark per node, so the walk below asks in
    // constant time instead of searching the cone for every node of the source.
    std::vector<char> inCone(source.nodeCount(), 0);
    for (const gc_node_ref_t r : cone) {
        if (r < inCone.size()) {
            inCone[r] = 1;
        }
    }
    for (const gc_node_ref_t r : dependencyOrderOf(source)) {
        if (r >= seen.size() || inCone[r] == 0) {
            continue;
        }
        seen[r] = 1;
        order.push_back(r);
    }
    for (const gc_node_ref_t r : cone) {
        if (r >= seen.size() || seen[r] == 0) {
            why = whyUnknown;
            return false;
        }
    }
    return true;
}

/// Copies the round's nodes into the repetition's body region, in the order their inputs are
/// copied, and answers the round's value there: a node outside the round stands where it is, the
/// loop's `elementPort` and `roundPort` read the repetition's element and round number (`round`),
/// and `roundValue` is answered through the same mapping. `why` answers a node the copy could not
/// write: `whyUnknown` when the round's value is not in the mapping, the copy's own text when a
/// node of the round was refused.
inline camel::runtime::gc_node_ref_t copyRound(
    camel::runtime::GraphTransaction &transaction, const camel::runtime::GCGraph &source,
    const camel::runtime::EachRound &round, camel::runtime::gc_node_ref_t elementPort,
    camel::runtime::gc_node_ref_t roundPort,
    const std::vector<camel::runtime::gc_node_ref_t> &order,
    camel::runtime::gc_node_ref_t roundValue, const char *whyUnknown, std::string &why) {
    using camel::runtime::gc_node_ref_t;
    using camel::runtime::kInvalidNodeRef;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> image;
    const auto mapped = [&](gc_node_ref_t r) -> gc_node_ref_t {
        if (r == elementPort) {
            return round.elements.front();
        }
        if (r == roundPort) {
            return round.count;
        }
        const auto it = image.find(r);
        return it != image.end() ? it->second : kInvalidNodeRef;
    };
    for (const gc_node_ref_t x : order) {
        if (x == elementPort || x == roundPort) {
            continue;
        }
        if (source.nodeRegion(x) == 0) {
            image[x] = x;
            continue;
        }
        const gc_node_ref_t made =
            transaction.copy(camel::runtime::At{.region = round.at.region}, source, x, mapped);
        if (made == kInvalidNodeRef) {
            why = "a node of the round was not copied";
            return kInvalidNodeRef;
        }
        image[x] = made;
    }
    const gc_node_ref_t value = mapped(roundValue);
    if (value == kInvalidNodeRef) {
        why = whyUnknown;
    }
    return value;
}

/// Erases what nothing reads any more among `dead`, in passes so that a node a pass could not
/// erase goes once the reader that stood after it in the list is gone. A node still read, or
/// named, stays.
inline void eraseWhenUnread(
    camel::runtime::GraphTransaction &transaction,
    const std::vector<camel::runtime::gc_node_ref_t> &dead) {
    using camel::runtime::gc_node_ref_t;
    using camel::runtime::kInvalidNodeRef;
    for (int pass = 0; pass < 8; ++pass) {
        bool any = false;
        for (const gc_node_ref_t x : dead) {
            if (x != kInvalidNodeRef &&
                transaction.erase(x) == camel::runtime::GraphTransaction::Refusal::None) {
                any = true;
            }
        }
        if (!any) {
            break;
        }
    }
}

} // namespace camel::transforms
