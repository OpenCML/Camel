// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The portable content hash of a graph (camel/runtime/graph_hash.h).

#include "camel/runtime/graph_hash.h"

#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/enum.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "fnv.h"

#include <queue>
#include <sstream>
#include <unordered_set>

namespace camel::runtime {

namespace {

std::string mangled(const camel::core::type::Type *type) { return type ? type->mangle() : ""; }

/// The value of a static constant: a scalar by its bits, an object by its printed form. Only an
/// enum has a printed form: `Variant::print` reads the value as a tagged value, and a function
/// value -- GC-traced like an enum, but with no tag to read -- stops it on its guard
/// (src/kernel/core/rtdata/variant.cpp). Anything else is hashed by the slot it holds, which is
/// what a non-GC value gets, so two such constants still differ.
void hashStatic(Fnv1a &h, const GCGraph &graph, const GCNode &node) {
    const camel::core::type::Type *type = node.dataType();
    const slot_t slot                   = graph.staticArea()->get<slot_t>(size_t(-node.dataIndex));
    if (type == nullptr || !type->isGCTraced() || asEnumType(type) == nullptr) {
        h.u64(static_cast<uint64_t>(slot));
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slot);
    if (object == nullptr) {
        h.str("null");
        return;
    }
    std::ostringstream text;
    object->print(text, type);
    h.str(text.str());
}

/// The content of one graph, with the graphs it refers to counted by their names.
uint64_t ownContentHash(const Program &program, const GCGraph &graph) {
    const auto &table = camel::core::OperatorTable::instance();
    const EnvTable *envTable = program.enclosingTable(graph);
    Fnv1a h;
    h.str(graph.name());
    h.str(mangled(graph.funcType()));
    h.str(camel::core::type::functionTypeNominalKey(graph.funcType()));
    h.refs(graph.normPorts());
    h.refs(graph.withPorts());
    h.refs(graph.closureNodes());
    h.u64(graph.exitNodeRef());
    h.u64(graph.outputNodeRef());
    h.u64(graph.returnNodeRef());
    h.u64(static_cast<uint64_t>(graph.returnKind()));
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode &node = *graph.node(ref);
        h.u64(static_cast<uint64_t>(node.kind));
        h.u64(node.flags);
        h.u64(static_cast<uint64_t>(static_cast<int64_t>(node.dataIndex)));
        h.str(mangled(node.dataType()));
        h.u64(graph.nodePermissions(ref));
        // Attributes by their identities (the interned ids differ between processes, and two keys
        // showing one name must stay two); nothing for a node without any, so that the hash of a
        // graph without attributes is unchanged.
        if (const uint32_t attrs = graph.nodeAttrs(ref); attrs != 0) {
            h.str("attrs:" + camel::core::attr::identityText(attrs));
        }
        h.refs(graph.normInputsOf(ref));
        h.refs(graph.withInputsOf(ref));
        // `viewKindOf(Dead)` answers `Data`, and this walk visits every slot a graph has, Dead
        // places among them: they are asked about first, so the `Data` arm below never reads a
        // removed place as a constant (and the static area it would hash).
        if (graph.view().contains(ref)) {
            switch (graph.view().kindOf(ref)) {
            case camel::graph::NodeKind::Oper: {
                const camel::core::OperId oper = graph.nodeBodyAs<GCOperBody>(ref)->oper;
                h.str(table.uri(oper));
                const auto key = table.key(oper);
                h.str(key ? key->toString() : "");
                const auto traits = table.find(oper);
                h.u64(camel::core::operatorTraitBits(traits));
                break;
            }
            case camel::graph::NodeKind::Func: {
                const GCGraph *callee = program.calleeOf(envTable, graph, ref);
                h.str(callee != nullptr ? callee->name() : "");
                break;
            }
            case camel::graph::NodeKind::Loop: {
                // All three fields of the payload are the loop: its form, where its elements come
                // from, and how many values it collects. Its body and condition are regions of this
                // graph and their nodes are hashed with it; these three are the loop's own bytes,
                // and hashing one of them would make two loops that differ in the others one graph
                // to the fact file.
                const auto *body = graph.nodeBodyAs<GCLoopRef>(ref);
                h.u64(static_cast<uint64_t>(body->kind));
                h.u64(static_cast<uint64_t>(body->iterableForm));
                h.u64(body->collectionCount);
                break;
            }
            case camel::graph::NodeKind::Each: {
                // Unlike a loop, an EACH has meaning outside its regions: the body region's nodes
                // say what a round computes, and nothing in them says how the rounds join
                // (positions, the elements the condition keeps, one round's result) or whether the
                // space is an array iterated by element or a range iterated by index. A loop's
                // `kind` is hashed here for the same reason, and leaving these bytes out made two
                // graphs that differ only in them one graph to the fact file.
                const auto *body = graph.nodeBodyAs<GCEachRef>(ref);
                h.u64(static_cast<uint64_t>(body->join));
                h.u64(body->spaceForm);
                // A batched EACH is a different graph from the EACH with the same join and space
                // whose rounds join into one array: the rows are one more axis of its value and a
                // round answers a row of every row's value. Only the set byte is hashed: an EACH
                // whose rounds join by position has to keep the hash it always had.
                if (body->batched != 0) {
                    h.u64(1);
                }
                break;
            }
            case camel::graph::NodeKind::Bind:
                h.u64(graph.withInputsOf(ref).size());
                break;
            case camel::graph::NodeKind::Pick:
                h.u64(graph.nodeBodyAs<GCPickBody>(ref)->armCount);
                break;
            case camel::graph::NodeKind::Call:
                h.u64(static_cast<uint64_t>(graph.nodeBodyAs<GCCallBody>(ref)->callKind));
                break;
            case camel::graph::NodeKind::Data:
                if (node.dataIndex < 0 && graph.staticArea() != nullptr) {
                    hashStatic(h, graph, node);
                }
                break;
            default:
                break;
            }
        }
    }
    // The tag set of a region is part of what the graph is: two graphs whose nodes and names are
    // the same but whose body or block says `gpu` and `cpu` are different graphs (the cache key
    // of docs/design/targets/gpu/compile.cn.md 7). A region without attributes adds nothing, so a
    // graph that has none keeps the hash it had.
    for (uint32_t r = 0; r < graph.regionCount(); ++r) {
        const GCRegion &region = *graph.region(r);
        if (region.attrs == 0) {
            continue;
        }
        h.u64(r);
        h.str("region_attrs:" + camel::core::attr::identityText(region.attrs));
    }
    return h.h;
}

} // namespace

uint64_t portableGraphHash(const Program &program, const GCGraph *graph) {
    // The graph and everything below it, each once, in the order the reference tables give.
    Fnv1a h;
    std::queue<const GCGraph *> work;
    std::unordered_set<const GCGraph *> seen;
    work.push(graph);
    seen.insert(graph);
    while (!work.empty()) {
        const auto *next = work.front();
        work.pop();
        h.u64(ownContentHash(program, *next));
        program.traceGraphs(*next, [&](GCGraph *ref) {
            if (seen.insert(ref).second) {
                work.push(ref);
            }
        });
    }
    return h.h;
}

} // namespace camel::runtime
