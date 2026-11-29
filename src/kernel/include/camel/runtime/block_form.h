// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The canonical form of a graph, for naming a block by what its body computes.
 *
 * Design principles 9.5 makes the default graph interface spelling-blind: canonical order is a
 * property of the structure, and names, source positions and creation order are spelling, read only
 * through the `spelling` resource. A block is named after its body, so the name must be a hash of
 * that spelling-free form and of nothing else.
 *
 * This is **not** `fact::portableGraphHash` and must not become it. That one is the key of a cache
 * and of the fact store: it has to tell two programs apart when anything about them differs, so it
 * hashes the graph's name, the node refs in creation order and the operator's traits as stored.
 * This one answers a different question -- "is this the same body?" -- and therefore hashes the
 * opposite: no names, no creation order, no positions; only the structure, read from the graph's
 * exit along its ports. Two contracts, two functions, each with the reader it is written for.
 *
 * What is hashed, and in what order:
 *
 *   - the graph's function type without its parameter names (mangled, which drops them), its port
 *     counts and its return kind;
 *   - then the exit node, and from it, depth first, ports in order (`normInputsOf`, then
 *     `withInputsOf`, then `ctrlInputsOf`), each node by its kind, flags, result type and numeric
 *     permissions -- so the parameters of the body are reached in the order the body first uses
 *     them, which is the order they appear in the sequence;
 *   - an operator by its URI and traits, a constant by its bits, a call by the canonical form of
 *     the graph it names (never by that graph's name), a loop by its kind;
 *   - a node that owns regions, after its ports: the regions in the order the region table names
 *     them (a branch's arms by arm number, a loop's condition before the body it guards), each by
 *     its kind, its number among its owner's regions, the signature of its form ports, every form
 *     port by its position in that region, and the value the region yields -- the statements a
 *     region's exit reads are reached through that value, so a difference that lives only inside a
 *     branch arm or a loop body is a difference in the name;
 *   - a graph already being hashed higher up contributes a marker and its distance, so a recursive
 *     body hashes in bounded time and two different recursive shapes still differ.
 *
 * Parameter identity stays the parameter's position in the signature: a parameter *name* is
 * spelling and does not enter, while `a - b` and `b - a` are two bodies and must not collide. A
 * region's form ports are named the same way, by their position in that region: the state values a
 * loop hands its condition are ports of the condition's region, and a condition that reads one of
 * them is not a condition that reads the other.
 *
 * A constant whose value has text is hashed by that text. A constant that has none -- a function
 * value -- is hashed by its content and by its place: the canonical form of the graph it names,
 * then each value it captured, by these same rules, and then the position the walk reached it at.
 * That position is the walk's, which the structure fixes; it is not the static area's, which the
 * allocator fixes, and the difference is the point: a block's identity is decided by its content
 * and by the position it takes in the canonical form, so an allocation coordinate is not part of
 * it -- the same program would otherwise become two blocks because an allocator placed the same
 * constant in a different slot.
 *
 * **The rule for content that cannot be read** -- a capture that reaches itself (the closure of a
 * self-recursive function) has no finite content, and a capture whose value is an identity rather
 * than a content (a resource handle and the like) has none either. Such a block:
 *
 *   1. keeps a name, made of its structure and its positions, marked as not comparable;
 *   2. is never judged equal to another block, so it takes no part in content deduplication.
 *
 * Read that as an instruction: if your body can capture a value nothing can read as content, expect
 * your block to be named but never merged, and read nothing into two equal names of two such blocks
 * -- the names say where the blocks are, not that they compute the same thing. A block takes part
 * in content deduplication only when every constant it holds, captures included, has readable
 * content.
 *
 * A region's own node list is never read: that list is in creation order, which is spelling. The
 * region is entered at its form ports and at its exit, which are the parts of it a reader can
 * address, and the statements are reached from the exit. What a region does not reach -- a pure
 * computation nothing reads -- is not part of the body's visible structure, and is hashed nowhere
 * else either.
 */

#pragma once

#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <cstdint>

namespace camel::runtime {

/// The hash of `graph`'s canonical form -- structure only, no names, no creation order -- as a
/// graph of `program`. The same body hashed twice, in two processes, under two module names or with
/// two spellings of its parameters, answers the same value; two bodies that differ structurally
/// answer different ones.
uint64_t blockFormHash(const Program &program, const GCGraph *graph);

/// The same question asked without the form cache: the answer `blockFormHash` gives for a graph on
/// its own, computed the slow way. It exists so a reader can compare the two rather than trust the
/// argument that a cached form is context-free -- a cached answer that depended on which caller
/// asked first would name a block after that caller, and the comparison is what would catch it.
/// Equal answers for every body of a program are the reading; a difference is a defect in the
/// cache.
uint64_t blockFormHashUncached(const Program &program, const GCGraph *graph);

/// How many graph forms the naming walks have computed and how many they took from the cache, since
/// the process started. A diagnostic, read by the block test: naming a body is linear in the graphs
/// it names, and a cached callee is what keeps a body with many constants from being quadratic.
struct BlockFormHashWork {
    std::uint64_t computed = 0;
    std::uint64_t cached   = 0;
};
BlockFormHashWork blockFormHashWork();

} // namespace camel::runtime