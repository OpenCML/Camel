#!/usr/bin/env node
/**
 * A direct call of a function that declares a `#impl` kernel is a call of that kernel in a cold run
 * and in a warm one: the graph a warm run builds is the graph the cold run built, item for item.
 *
 * A function's native kernel is an interface fact (units.cn.md 4.1, design principles 8.8): the
 * record row of a non-generic `#impl` function states the kernel's name, URI, signature and
 * declaring module, and a unit declared from the facts of its record has no declaration text to read
 * the tag from. The program here calls three generic `#impl` functions of `math` (`sqrt`, `exp`,
 * `log`, one operator each: `math:sqrt_d`, `math:exp_d`, `math:log_d`) and the non-generic
 * `#impl` function `impl_body_within` of the test-side module `impl_body_ok`
 * (`impl_body_ok:op/impl_body_within_div_d`). Its first run, given a cache directory of its own,
 * writes the records; the second reads them; with `std::gir std::nop` both dump the graph they
 * built. The nodes (label, type and value type) and the edges (both ends written as their nodes,
 * label and type) are compared as multisets, and the item of each of the four kernel operators is
 * named on both sides. The warm run's log says `impl_body_ok` is declared from the fact rows of its
 * record, so the comparison reads the read-back path and not a declaration the warm run parsed.
 *
 * Red direction: a warm run that calls the body graph instead of the kernel adds a FUNC item and a
 * body graph, and drops the kernel's OPER item; a warm run that registers a kernel of another
 * signature or module answers another value than the cold run, which the third run checks.
 *
 * Usage: node test_impl_kernel_readback.mjs <camel> (`--camel`, which the plan passes).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`test_impl_kernel_readback.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the plan did not pass the camel executable')
    process.exit(1)
}

const TEST_MODULES = path.join(REPO_ROOT, 'build', 'test-modules')
for (const name of ['impl_body_ok.cmo', 'impl_body_ok.cml']) {
    if (!fs.existsSync(path.join(TEST_MODULES, name))) {
        console.log(`FAIL ${name} is not in ${TEST_MODULES}: the test channel wrote no module there`)
        process.exit(1)
    }
}
const home = process.env.CAMEL_HOME || path.dirname(path.dirname(camel))
const packages = [process.env.CAMEL_PACKAGES, TEST_MODULES].filter(Boolean).join(path.delimiter)

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'impl-kernel-readback-'))
process.on('exit', () => {
    fs.rmSync(work, { recursive: true, force: true })
})
const cacheDir = path.join(work, 'cache')
const program = path.join(work, 'impl_kernel_readback.cml')
fs.writeFileSync(
    program,
    `import math
import { impl_body_within as t } from impl_body_ok

func main() sync {
    let a = math::sqrt(4.0)
    let b = math::exp(1.0)
    let c = math::log(1.0)
    let k = t(2.0, 2.0)
    '{} {} {} {}'->format<a, b, c, k>->println
}
`
)

const RUN_TIMEOUT_MS = 180000
/** One run of the program under the given arguments, its streams trimmed to LF lines. */
function run(args) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf8',
        env: { ...process.env, CAMEL_HOME: home, CAMEL_PACKAGES: packages },
        timeout: RUN_TIMEOUT_MS
    })
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n'),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n')
    }
}
const graphArgs = ['--cache-dir', cacheDir, '--cache-root-only', program, 'std::gir', 'std::nop']

// The cold run writes the records; the warm run reads them and logs which unit was declared from its
// record's facts (`-vv`: the log goes to stderr, the graph dump to stdout).
const cold = run(graphArgs)
if (cold.status !== 0) {
    console.log(`FAIL the cold run wrote no graph: exit ${cold.status}\n      stderr: ${JSON.stringify(cold.stderr.trim())}`)
    process.exit(1)
}
const warm = run(['-vv', ...graphArgs])
if (warm.status !== 0) {
    console.log(`FAIL the warm run wrote no graph: exit ${warm.status}\n      stderr: ${JSON.stringify(warm.stderr.trim())}`)
    process.exit(1)
}
if (!/Module 'impl_body_ok' is declared from the \d+ fact row\(s\) of its record\./.test(warm.stderr)) {
    console.log(
        'FAIL the warm run did not declare impl_body_ok from the fact rows of its record, so it did not read the kernel back\n' +
            `      stderr: ${JSON.stringify(warm.stderr.trim().slice(0, 600))}`
    )
    process.exit(1)
}
console.log('PASS the warm run declares impl_body_ok from the fact rows of its record')

/** The items of a `std::gir` dump: each node's label, type and value type; each edge's ends. */
function graphItems(text) {
    const nodes = new Map()
    const nodeItems = []
    const edgeItems = []
    const nodePattern = /^\s*(\w+) \[label="((?:[^"\\]|\\.)*)", type="([^"]*)"(.*)\];$/
    const edgePattern = /^\s*(\w+) -> (\w+) \[label="((?:[^"\\]|\\.)*)", type="([^"]*)"\];$/
    for (const line of text.split('\n')) {
        const edge = edgePattern.exec(line)
        if (edge) {
            const from = nodes.get(edge[1])
            const to = nodes.get(edge[2])
            edgeItems.push(`${from} -> ${to} | ${edge[3]} | ${edge[4]}`)
            continue
        }
        const node = nodePattern.exec(line)
        if (!node) {
            continue
        }
        const valueType = /, value_type="((?:[^"\\]|\\.)*)"/.exec(node[4])
        const item = `${node[2]} | ${node[3]} | ${valueType ? valueType[1] : '-'}`
        nodes.set(node[1], item)
        nodeItems.push(item)
    }
    return { nodeItems, edgeItems }
}
const coldItems = graphItems(cold.stdout)
const warmItems = graphItems(warm.stdout)
if (coldItems.nodeItems.length === 0 || coldItems.edgeItems.length === 0) {
    console.log('FAIL the cold dump holds no nodes or no edges, so there is no graph to compare')
    process.exit(1)
}

/** The items of one list as a multiset, compared item for item with the other list. */
function itemDifference(what, left, right) {
    const leftCounts = new Map()
    const rightCounts = new Map()
    for (const item of left) {
        leftCounts.set(item, (leftCounts.get(item) || 0) + 1)
    }
    for (const item of right) {
        rightCounts.set(item, (rightCounts.get(item) || 0) + 1)
    }
    const problems = []
    for (const [item, count] of leftCounts) {
        const other = rightCounts.get(item) || 0
        if (other !== count) {
            problems.push(`${item}: cold=${count} warm=${other}`)
        }
    }
    for (const [item, count] of rightCounts) {
        if (!leftCounts.has(item)) {
            problems.push(`${item}: cold=0 warm=${count}`)
        }
    }
    return problems.map((problem) => `${what}: ${problem}`)
}

const differences = [
    ...itemDifference('node', coldItems.nodeItems, warmItems.nodeItems),
    ...itemDifference('edge', coldItems.edgeItems, warmItems.edgeItems)
]
if (differences.length !== 0) {
    console.log(
        `FAIL the cold and warm graphs differ in ${differences.length} item(s), first ${Math.min(12, differences.length)}:\n` +
            differences
                .slice(0, 12)
                .map((line) => `      ${line}`)
                .join('\n')
    )
    process.exit(1)
}
console.log(
    `PASS the cold and warm graphs hold the same ${coldItems.nodeItems.length} node(s) and ${coldItems.edgeItems.length} edge(s) item for item`
)

// Each function's direct call is its kernel's operator, on both sides, and the generic instances of
// `math` and the non-generic function of `impl_body_ok` are the four the program reaches.
for (const kernel of [
    'math:sqrt_d',
    'math:exp_d',
    'math:log_d',
    'impl_body_ok:op/impl_body_within_div_d'
]) {
    const item = `${kernel} | OPER | float`
    if (!coldItems.nodeItems.includes(item) || !warmItems.nodeItems.includes(item)) {
        console.log(`FAIL the direct call is not one operator of ${kernel} on both sides: the item '${item}' is missing`)
        process.exit(1)
    }
}
console.log(
    'PASS each direct call is its kernel operator on both sides: math:sqrt_d, math:exp_d, math:log_d, impl_body_ok:op/impl_body_within_div_d'
)

// The values: the direct call answers the kernel's declaration (`sqrt 4 = 2`, `exp 1`, `log 1 = 0`,
// the divide answers 1.0 for (2, 2)), which the warm run reads back and the cold run computed.
const expected = '2.0 2.718281828459045 0.0 1.0'
const warmRun = run(['--cache-dir', cacheDir, '--cache-root-only', program, 'std::nvm'])
if (warmRun.status !== 0 || warmRun.stdout.trim() !== expected) {
    console.log(
        `FAIL the warm run did not print the kernels' answers: exit ${warmRun.status}\n` +
            `      expected: ${JSON.stringify(expected)}\n` +
            `      stdout: ${JSON.stringify(warmRun.stdout.trim())}`
    )
    process.exit(1)
}
console.log(`PASS the warm run answers the kernels' declarations: ${expected}`)
