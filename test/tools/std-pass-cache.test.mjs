// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The standard library's callable passes, as an empty and a warm cache show them.
 *
 * `std.cml` declares each pass as a body-less function with a `from` URI. A compilation makes an
 * operator record for each declaration, with the purity the declaration states, and a cached body
 * keeps the operators it names by URI so a later process can install those records from the
 * declarations before it reads the body. This checks both halves: every callable pass of `std.cml`
 * has a record whose purity is its declaration's under an empty cache and under a warm one, and a
 * warm run of a program that uses a pass takes the cached `std` body instead of compiling its
 * functions from source. Both roots are read with `--cache-root-only`: an install pre-generates the
 * std cache beside the installed source, and a run under a root would otherwise read that one
 * instead of the root the test names.
 *
 * Run with `node test/tools/std-pass-cache.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(`std-pass-cache: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`)
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'std-pass-cache-'))
const emptyCache = path.join(work, 'empty')
const warmCache = path.join(work, 'warm')
fs.mkdirSync(emptyCache)
fs.mkdirSync(warmCache)

const stdSource = fs.readFileSync(path.join(repoRoot, 'src', 'stdlib', 'std.cml'), 'utf8')
const registryAll = path.join(repoRoot, 'test', 'cases', 'modules', 'stdlib', 'registry_all.cml')
const jgirCase = path.join(repoRoot, 'test', 'cases', 'compile', 'pass_call', 'jgir_canonical_from_a_call.cml')

// Every callable pass of std.cml is an exported native function shaped `(f: F) => F!` whose
// declaration names the pass's operator URI. The second pattern holds the first to every such
// declaration in the file, so a declaration this reader stops understanding is a failed check and
// not a pass silently left out of the inventory.
const declarationPattern =
    /^export native func (\w+)::<F>\(f: F\) => F!\s+(.*?)\s+when is_function::<F>\(\) from '(std:[^']+)'/gm
const passLines = stdSource.match(/^export native func .*=> F!.*\bfrom 'std:[^']+'/gm) ?? []
const passes = []
for (const found of stdSource.matchAll(declarationPattern)) {
    const [, name, clause, uri] = found
    passes.push({ name, uri, declaredPure: /\bpure\b/.test(clause) })
}
check(
    'every exported pass declaration of std.cml is read',
    passes.length > 0 && passes.length === passLines.length,
    `read ${passes.length} of ${passLines.length} declarations`
)
check(
    'the callable pass names and URIs are distinct',
    new Set(passes.map((one) => one.name)).size === passes.length &&
        new Set(passes.map((one) => one.uri)).size === passes.length,
    passes.map((one) => one.uri).join(', ')
)

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function run(args, cwd = repoRoot) {
    return spawnSync(camel, args, {
        cwd,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
}

function inspectOps(cacheRoot) {
    const result = run([
        '--time-phases',
        `--cache-dir=${cacheRoot}`,
        // The cache root is the whole cache this inspection sees: the install pre-generates its
        // standard library's cache beside the installed sources, which a run under a root would
        // otherwise read on a miss there, and then neither root would be the cache it names.
        '--cache-root-only',
        'inspect',
        '--ops',
        registryAll,
    ])
    const ops = []
    for (const line of result.stdout.split(/\r?\n/)) {
        if (!line.startsWith('OPERATOR ')) continue
        try {
            ops.push(JSON.parse(line.slice('OPERATOR '.length)))
        } catch {
            // A malformed line is reported by the checks below as a missing record.
        }
    }
    return { result, ops, rows: phaseRows(result.stderr) }
}

function checkRecords(label, ops) {
    const byUri = new Map(ops.filter((op) => typeof op.uri === 'string').map((op) => [op.uri, op]))
    for (const pass of passes) {
        const op = byUri.get(pass.uri)
        const expected = pass.declaredPure ? 'pure' : 'effectful'
        check(
            `${label}: ${pass.name} (${pass.uri}) has a record`,
            op !== undefined && op.record === true && op.purity !== 'undeclared',
            op === undefined ? 'the operator listing has no such URI' : JSON.stringify(op)
        )
        check(
            `${label}: ${pass.name} (${pass.uri}) has purity ${expected} as declared`,
            op !== undefined && op.purity === expected,
            op === undefined ? 'the operator listing has no such URI' : `listing says ${op.purity}`
        )
    }
}

// --- An empty cache: the declarations themselves make every record ------------------------------

const cold = inspectOps(emptyCache)
check(
    'an empty cache lists the standard library operators',
    cold.result.status === 0 && cold.ops.length > 0,
    `exit ${cold.result.status}, ${cold.ops.length} operators, stderr ${JSON.stringify(cold.result.stderr.slice(0, 300))}`
)
checkRecords('empty cache', cold.ops)

// --- The program that uses a pass: a warm cache seeded elsewhere, then a run that must hit std ---
//
// The jgir case alone does not write the std cache (the prelude is not a unit it writes); the
// registry program does, and that cache is the warm one. The seed run reads and writes only the
// cache root it names (`--cache-root-only`): an install pre-generates the std cache beside the
// installed source, and a run under a root reads that one on a miss there, so without the switch
// this run would hit the install's cache and write nothing into the root. The cold run for the
// stdout comparison uses the empty cache and compiles from source.

const seedRun = run([
    `--cache-dir=${warmCache}`,
    '--cache-root-only',
    registryAll,
    'std::nop',
])
const seededFiles = fs.readdirSync(warmCache)
check(
    'the warm cache seed compiles the registry program and writes the std body',
    seedRun.status === 0 && seededFiles.some((name) => name.startsWith('std-') && name.endsWith('.cmc')),
    `exit ${seedRun.status}, files ${JSON.stringify(seededFiles)}`
)
const coldRun = run([
    `--cache-dir=${emptyCache}`,
    '--cache-root-only',
    jgirCase,
    'std::jgir',
    'canonical=true',
    'std::nop',
])
const warmRun = run([
    '--time-phases',
    `--cache-dir=${warmCache}`,
    jgirCase,
    'std::jgir',
    'canonical=true',
    'std::nop',
])
const warmRows = phaseRows(warmRun.stderr)
const stdCacheRows = warmRows.filter(
    (row) => row.name.startsWith('cache.') && (row.detail === 'std' || row.detail.startsWith('std '))
)
const stdFallback = stdCacheRows.filter(
    (row) =>
        row.name === 'cache.miss' ||
        row.name === 'cache.keymismatch' ||
        row.name === 'cache.unreadable' ||
        row.name === 'cache.disabled'
)
check(
    'the warm run exits 0 and prints what the cold run printed',
    coldRun.status === 0 && warmRun.status === 0 && warmRun.stdout === coldRun.stdout,
    `cold exit ${coldRun.status}, warm exit ${warmRun.status}, warm stdout ${JSON.stringify(warmRun.stdout.slice(0, 200))}`
)
check(
    'the warm run takes the cached std body instead of compiling it from source',
    stdCacheRows.some((row) => row.name === 'cache.hit') &&
        stdFallback.length === 0 &&
        !warmRows.some((row) => row.name === 'gir' && row.detail === 'std'),
    `std rows ${JSON.stringify(stdCacheRows)}, gir rows ${JSON.stringify(
        warmRows.filter((row) => row.name === 'gir')
    )}, stderr ${JSON.stringify(warmRun.stderr.slice(0, 300))}`
)

// --- A warm cache: the listing is read through the hit, not by compiling std again --------------

const warm = inspectOps(warmCache)
const warmCacheRows = warm.rows.filter(
    (row) => row.name.startsWith('cache.') && (row.detail === 'std' || row.detail.startsWith('std '))
)
const warmFallback = warmCacheRows.filter(
    (row) =>
        row.name === 'cache.miss' ||
        row.name === 'cache.keymismatch' ||
        row.name === 'cache.unreadable' ||
        row.name === 'cache.disabled'
)
check(
    'the warm inspection takes the cached std body',
    warm.result.status === 0 &&
        warmCacheRows.some((row) => row.name === 'cache.hit') &&
        warmFallback.length === 0 &&
        !warm.rows.some((row) => row.name === 'gir' && row.detail === 'std'),
    `exit ${warm.result.status}, std rows ${JSON.stringify(warmCacheRows)}, gir rows ${JSON.stringify(
        warm.rows.filter((row) => row.name === 'gir')
    )}, stderr ${JSON.stringify(warm.result.stderr.slice(0, 300))}`
)
checkRecords('warm cache', warm.ops)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`std-pass-cache: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)