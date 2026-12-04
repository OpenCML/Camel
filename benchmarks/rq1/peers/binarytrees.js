// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A2 binary-trees, the Node peer: the CLBG workload, single-threaded, the same algorithm and shape as
// this repository's Python and C++ ports of it (`benchmarks/rq1/crosslang/patches/
// energy-binarytrees.{python,cpp}.patch`) and as `benchmarks/rq1/binary-trees/model.cml`.
//
// This is an **in-tree reimplementation, not the published program**: the CLBG JavaScript entry for
// this row is published as a web page with no algorithm body to call, so the published artifact is
// measured by the readings lane's own driver when it can be taken, and this file is the reimplementation
// the table can always run. The two are not placed side by side in one column, and nothing here is
// copied from the published source -- it is written from the row's definition.
//
// One stretch tree one level deeper than the long-lived one, one line per depth from four upward in
// steps of two where the number of trees doubles as the depth falls, then the long-lived tree. Each
// line's check is the node count of the trees on it. `binaryTreesChecks(n)` answers those six counts
// in the order the program prints them; `binaryTrees(n)` answers their sum, which is the entry the
// row times, so every tree is built and walked exactly once. `n` is `max_depth` from the matrix
// table's `bench_args` (`max_depth=11`), not from here.

const MIN_DEPTH = 4

// A tree of the given depth: an empty array at depth 0, two subtrees otherwise.
function bottomUpTree(depth) {
    if (depth <= 0) return []
    return [bottomUpTree(depth - 1), bottomUpTree(depth - 1)]
}

// The node count of a tree: one for the node, plus the two subtrees' counts.
function itemCheck(tree) {
    if (tree.length === 0) return 1
    return 1 + itemCheck(tree[0]) + itemCheck(tree[1])
}

function binaryTreesChecks(n) {
    const maxDepth = Math.max(MIN_DEPTH + 2, n)
    const stretchDepth = maxDepth + 1
    const checks = [itemCheck(bottomUpTree(stretchDepth))]
    for (let depth = MIN_DEPTH; depth <= maxDepth; depth += 2) {
        const iterations = 2 ** (maxDepth - depth + MIN_DEPTH)
        let total = 0
        for (let i = 0; i < iterations; i += 1) total += itemCheck(bottomUpTree(depth))
        checks.push(total)
    }
    checks.push(itemCheck(bottomUpTree(maxDepth)))
    return checks
}

function binaryTrees(n) {
    let total = 0
    for (const check of binaryTreesChecks(n)) total += check
    return total
}
