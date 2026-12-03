// The branch structure of `cases/opt/generic/equal_branch_values.cml`, asserted as a comparison of
// the branches themselves rather than as counts of BRCH and multiply nodes.
//
// The source has three conditional expressions (and the `??` that defaults the environment read, which is left out). Each must still be one branch, recognized by the
// values its arms join over and by its condition being the runtime `env:get_env` read (a folded
// condition, a swapped arm, an extra branch and a lost branch all fail), and the two effects of the
// first branch's arms must still be controlled by that branch. The BRCH total follows from
// that classification; it is not the assertion.
//
// What the pipeline does to the first branch's value is the property that separates the entries:
// `std::cxx::inline` (and `std::cxx::inline std::cxx::cse`) keep the source's arithmetic, so the value the
// branch prints is its product with itself; `std::opt` folds the equal arms' product into the
// constant 4.0 and keeps it ordered after the branch, leaves the branch whose arms differ (2.0,
// 3.0) its product, and passes the branch of signed zeros through the neutral law of `* 1.0`
// unchanged. The last dot-segment of `input.test_name` (`inline`, `cse` or `fold`) selects which of
// the two the run must show.

import fs from 'node:fs'

const input = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const assert = (condition, message) => {
    if (!condition) throw new Error(message)
}

const main = JSON.parse(input.normalized.stdout).graphs.find((graph) => graph.name === 'main')
assert(main, 'the main graph is missing from the JSON the pass printed')

const node = (id) => main.nodes.find((n) => n.id === id)
const inputs = (id, kind) =>
    main.edges
        .filter((edge) => edge.target === id && edge.kind === kind)
        .sort((a, b) => a.targetIndex - b.targetIndex)
        .map((edge) => node(edge.source))
const users = (id, kind) =>
    main.edges.filter((edge) => edge.source === id && edge.kind === kind).map((edge) => node(edge.target))

// The value an arm joins with. While the source's call is still a graph node the arm is a GATE that
// carries the arm's effect; once equal-branch folding moved that effect onto the join, the arm is
// the constant or the operator itself.
const armValue = (arm) => {
    let at = arm
    while (at && at.kind === 'GATE') {
        const below = inputs(at.id, 'normal')[0]
        if (!below) break
        at = below
    }
    return at
}

// The source's `x * x`: a product whose two operands are the branch's own value.
const productOf = (join) =>
    main.nodes
        .filter((n) => n.label === ':op/mul_d')
        .find((n) => {
            const operands = inputs(n.id, 'normal')
            return operands.length === 2 && operands[0].id === join.id && operands[1].id === join.id
        })

// The condition compares the value of the read, which `??` turns into a null test, a branch and a
// join; the read is found through them.
const findRead = (start) => {
    const seen = new Set()
    const work = [start]
    while (work.length) {
        const at = work.pop()
        if (!at || seen.has(at.id)) continue
        seen.add(at.id)
        if (at.label === 'env:get_env') return at
        for (const kind of ['normal', 'context']) work.push(...inputs(at.id, kind))
    }
    return undefined
}

const readOf = (branch) => {
    const condition = inputs(branch.id, 'normal')[0]
    assert(
        condition && condition.kind === 'OPER',
        `a branch condition is not an operator: ${condition && condition.label}`,
    )
    const read = findRead(condition)
    assert(read, `a branch is no longer over the runtime read: ${condition.label}`)
    return read
}

// The `??` of the read is a branch of its own: its condition is a null test.
const isDefault = (brch) => {
    const condition = inputs(brch.id, 'normal')[0]
    return condition && condition.label === ':op/tag_is_null'
}

const branches = main.nodes
    .filter((n) => n.kind === 'BRCH' && !isDefault(n))
    .map((brch) => {
        // The branch is one node: it reads its selector, then the value of each arm, and its value
        // is the value of the arm taken.
        const arms = inputs(brch.id, 'normal').slice(1).map(armValue)
        assert(
            arms.length === 2 && arms.every(Boolean),
            `a branch joins ${arms.length} values, not two`,
        )
        return {
            brch,
            join: brch,
            // The two arm values in the order the branch takes them (`then`, then `else`).
            arms: arms.map((n) => n.label).join('|'),
            read: readOf(brch),
        }
    })

const shape = branches
    .map((branch) => branch.arms)
    .sort()
    .join(' ; ')
assert(
    shape === '0.0|-0.0 ; 2.0|2.0 ; 2.0|3.0',
    `the branches are not the source's three conditional expressions: ${shape}`,
)
const reads = new Set(branches.map((branch) => branch.read.id))
assert(reads.size === 1, `the runtime read is duplicated: ${reads.size} env:get_env nodes`)

const equal = branches.find((branch) => branch.arms === '2.0|2.0')
const differing = branches.find((branch) => branch.arms === '2.0|3.0')
const zeros = branches.find((branch) => branch.arms === '0.0|-0.0')

// `if flag then left() else right()` prints in both arms: the branch must still carry both effects,
// whichever node the arm values ended up on.
const printText = (print) => (inputs(print.id, 'normal')[0] || {}).label
const armRegions = (main.regions || []).filter((r) => r.owner === equal.brch.id).map((r) => r.id)
// A node is in an arm when its region is one of the branch's arms or lies inside one (an inlined
// call stands in the region of the arm it was written in).
const regionById = new Map((main.regions || []).map((r) => [r.id, r]))
const insideAnArm = (id) => {
    for (let at = regionById.get(id); at; at = regionById.get(at.parent)) {
        if (armRegions.includes(at.id)) return true
    }
    return false
}
const armEffects = main.nodes
    .filter((n) => n.label === ':io/println' && insideAnArm(n.region))
    .map(printText)
    .sort()
assert(
    JSON.stringify(armEffects) === JSON.stringify(['left', 'right']),
    `the equal-armed branch no longer carries both arm effects: ${JSON.stringify(armEffects)}`,
)

const prints = main.nodes.filter((n) => n.label === ':io/println')
const printedBy = (value) => prints.find((n) => (inputs(n.id, 'normal')[0] || {}).id === value.id)

if (input.test_name.split('.').pop() === 'fold') {
    assert(!productOf(equal.join), 'the equal-armed product was not folded away')
    // The order the fold writes is the SYNC edge. The control edge was retired (`87efca5bc7` "Goldens:
    // the control edge is gone from the recorded graph dumps" and `6399694cd2` "Loops: effects stay
    // ordered and gates keep their waits after the control edge's retirement"), and a dump that keeps
    // asking for one asks for an edge the graph no longer has. The pair is still one: a control edge
    // that appears beside the SYNC order again is the retirement undone, so its return is the failure
    // this file now reports. The kinds are read from the JSON the pass prints, not from a record.
    const ordered = users(equal.join.id, 'sync')
    assert(
        ordered.length === 1,
        `the folded value is not the one effect ordered after its branch: ${ordered.length} effects`,
    )
    assert(
        users(equal.join.id, 'control').length === 0,
        'the control edge is back beside the order the fold writes',
    )
    const folded = inputs(ordered[0].id, 'normal')[0]
    assert(
        folded && folded.kind === 'DATA' && folded.label === '4.0',
        `the equal arms' product did not fold to 4.0: ${folded && folded.label}`,
    )
    assert(productOf(differing.join), 'the branch whose arms differ lost its product')
    assert(!productOf(zeros.join), 'a product of the signed-zero branch survived the neutral law')
    assert(
        printedBy(zeros.join),
        'the signed-zero branch is no longer passed to its print unchanged',
    )
} else {
    const product = productOf(equal.join)
    assert(product, 'the equal-armed branch value is no longer multiplied')
    assert(printedBy(product), 'the product of the equal-armed branch is no longer printed')
    assert(productOf(differing.join), 'the branch whose arms differ lost its product')
}