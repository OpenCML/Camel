// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The enum a function-value family gets and the wrapper variants it gains are named and ordered by
 * the program: the family's first graph, then the first widening edge that asks for each wrapper.
 * The type table's ids are not part of that order, so a cold, warm and cache-off compile have to
 * produce one display graph and one canonical declaration list.
 *
 * `test/cases/opt/defun/wrap_order.cml` has three families: the parameter family of `apply` and
 * the two valued families `bool_g` and `ten_g` widened into it. `bool_g`'s graph and widening come
 * before `ten_g`'s; the parameter's enum therefore follows them and its wrapper variants follow in
 * that order. Each mode runs the case under `std::defunctionalize` and prints both the display
 * `std::jgir` and its canonical form in one run; the projections compare the enum names in graph
 * signatures and the graph order, and the canonical declaration variants (the wrapper tags
 * included). The warm run must take every unit the cache holds from the cache rather than recompile
 * it; the entry module itself is not cached, and the ambient prelude, whose declared functions this
 * program builds no body of, writes no record here and is named as a miss.
 *
 * Run with `node test/tools/defun-output-order.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { unexplainedMisses } from './module-cache-expectations.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `defun-output-order: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixture = path.join(repoRoot, 'test', 'cases', 'opt', 'defun', 'wrap_order.cml')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'defun-output-order-'))
const casePath = path.join(work, 'wrap_order.cml')
fs.copyFileSync(fixture, casePath)
const cacheDir = path.join(work, '__cache__')

const PASSES = [
    'std::defunctionalize',
    'report=false',
    'std::jgir',
    'std::jgir',
    'canonical=true',
    'std::nop',
]
const CACHE = ['--cache-root-only', '--cache-dir', cacheDir]

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments. */
function run(extra) {
    const r = spawnSync(camel, [...extra, casePath, ...PASSES], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

/**
 * The two documents one run prints, in their top-level order. Braces inside strings do not count.
 */
function splitDocuments(text) {
    const documents = []
    let start = -1
    let depth = 0
    let inString = false
    let escaped = false
    for (let i = 0; i < text.length; i++) {
        const c = text[i]
        if (inString) {
            if (escaped) {
                escaped = false
            } else if (c === '\\') {
                escaped = true
            } else if (c === '"') {
                inString = false
            }
            continue
        }
        if (c === '"') {
            inString = true
        } else if (c === '{') {
            if (depth === 0) start = i
            depth += 1
        } else if (c === '}') {
            depth -= 1
            if (depth === 0 && start >= 0) {
                documents.push(JSON.parse(text.slice(start, i + 1)))
                start = -1
            }
        }
    }
    return documents
}

/** The readings this test compares: the graph names and signatures, and the canonical variants. */
function project(result) {
    const documents = splitDocuments(result.stdout)
    const display = documents.find((doc) => doc.canonical !== true)
    const canonical = documents.find((doc) => doc.canonical === true)
    if (display === undefined || canonical === undefined) {
        return { error: `expected a display and a canonical document, got ${documents.length}` }
    }
    return {
        display: display.graphs.map((graph) => ({ name: graph.name, signature: graph.signature })),
        canonical: canonical.decls.map((decl) => ({
            variants: decl.variants.map((variant) => ({ name: variant.name, shape: variant.shape })),
        })),
    }
}

/** Every phase row a report holds: its name and its detail. */
function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

const off = run(['--no-cache'])
const cold = run([...CACHE])
const warm = run([...CACHE, '--time-phases', '-v'])

const readings = { off: project(off), cold: project(cold), warm: project(warm) }
for (const [name, result] of Object.entries({ off, cold, warm })) {
    check(
        `${name}: the case compiles and prints both documents`,
        result.status === 0 &&
            readings[name].error === undefined &&
            result.stdout.startsWith('{') &&
            result.stdout.endsWith('}'),
        `exit ${result.status}, stderr ${JSON.stringify(result.stderr.split('\n').slice(-4))}, ${readings[name].error ?? ''}`
    )
}

const expectedDisplay = [
    { name: '__root__', signature: '() => void' },
    { name: 'main', signature: '() => void uses var console' },
    { name: 'void_g', signature: '(x: int) => void uses var console' },
    { name: 'bool_g', signature: '(x: int) => bool pure' },
    { name: 'ten_g', signature: '(x: int) => int pure' },
    {
        name: 'apply<uses var console>',
        signature: '(f: FnValue_void_g_2, v: int) => void uses var console',
    },
    { name: 'apply<pure>', signature: '(f: FnValue_void_g_2, v: int) => void pure' },
    {
        name: 'void_g$wrap',
        signature: '(x: int, : FnValue_bool_g_0) => void pure',
    },
    {
        name: 'void_g$wrap',
        signature: '(x: int, : FnValue_ten_g_1) => void pure',
    },
]
const expectedCanonical = [
    { variants: [{ name: 'bool_g', shape: 'unit' }] },
    { variants: [{ name: 'ten_g', shape: 'unit' }] },
    {
        variants: [
            { name: 'void_g', shape: 'unit' },
            { name: 'wrap$1', shape: 'tuple' },
            { name: 'wrap$2', shape: 'tuple' },
        ],
    },
]

const offDisplay = readings.off.display
const coldDisplay = readings.cold.display
const warmDisplay = readings.warm.display
const offCanonical = readings.off.canonical
const coldCanonical = readings.cold.canonical
const warmCanonical = readings.warm.canonical

check(
    'off, cold and warm print one display graph: names, enum names and graph order agree',
    JSON.stringify(offDisplay) === JSON.stringify(coldDisplay) &&
        JSON.stringify(coldDisplay) === JSON.stringify(warmDisplay) &&
        JSON.stringify(offDisplay) === JSON.stringify(expectedDisplay),
    `off ${JSON.stringify(offDisplay)}, cold ${JSON.stringify(coldDisplay)}, warm ${JSON.stringify(warmDisplay)}`
)
check(
    'off, cold and warm print one canonical declaration list: the wrapper tags and enum order agree',
    JSON.stringify(offCanonical) === JSON.stringify(coldCanonical) &&
        JSON.stringify(coldCanonical) === JSON.stringify(warmCanonical) &&
        JSON.stringify(offCanonical) === JSON.stringify(expectedCanonical),
    `off ${JSON.stringify(offCanonical)}, cold ${JSON.stringify(coldCanonical)}, warm ${JSON.stringify(warmCanonical)}`
)

const warmRows = phaseRows(warm.stderr)
const warmMisses = unexplainedMisses(warmRows)
check(
    'warm: the cached units come from the cache; only the entry and the prelude are named as misses',
    warmRows.some((row) => row.name === 'cache.hit') && warmMisses.length === 0,
    `warm misses ${JSON.stringify(warmMisses)}, warm rows ${JSON.stringify(warmRows.filter((row) => row.name.startsWith('cache.')))}`
)

const label = (index) => (index === 0 ? 'off' : index === 1 ? 'cold' : 'warm')
for (const [index, reading] of [readings.off, readings.cold, readings.warm].entries()) {
    check(
        `${label(index)}: the enum and wrapper names in the display graph are the program's order`,
        JSON.stringify(reading.display) === JSON.stringify(expectedDisplay),
        JSON.stringify(reading.display)
    )
    check(
        `${label(index)}: the canonical enum declarations and wrapper tags are the program's order`,
        JSON.stringify(reading.canonical) === JSON.stringify(expectedCanonical),
        JSON.stringify(reading.canonical)
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`defun-output-order: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'defun-output-order: ok\n' : 'defun-output-order: failed\n')
process.exit(failed === 0 ? 0 : 1)
