// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two directories hold a module named `lib`, each declaring types named `P` and `E` with
 * different shapes. Each `one` unit imports the `lib` beside it and reports the values its own
 * types make. A module cache that names a type's declaration by its module's name cannot tell the
 * two `lib` units apart, so neither unit (nor the rest of the program) was written to the cache;
 * and a cache that keys a unit by its module's name gives the second `lib` the first one's loaded
 * row, so its body never loads on a hit. Both keys are the module's identity
 * (`Context::moduleIdentity`), so both declarations and both bodies reach the run.
 *
 * Each `one` unit also reads its own `lib`'s top-level value (`lib::bias`), which a cached
 * function graph keeps as a capture named `module::value`. A capture's module part is resolved
 * through the modules the capturing unit imports or its imports lead to, so two modules named
 * `lib` do not make the capture ambiguous: a warm run that refused the body over the name would
 * print the right lines from source and still be a miss.
 *
 * The fixture sits under `test/cases/compile/module_cache_same_name/` and is copied to a scratch
 * directory: a cold run on a fresh cache, a warm run on the same cache and a run with the cache
 * off print the same lines, the cold run names both `lib` units as misses and writes their
 * containers, and the warm run takes both `lib` units and both `one` units from the cache (the
 * ambient prelude writes no record in a cache root of its own and is built from source again, its
 * unbuilt graphs refused; a cache entry refused and recompiled from source also prints the right
 * lines, and that is not the cache working).
 *
 * Run with `node test/tools/module-cache-same-name.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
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
    process.stdout.write(
        `module-cache-same-name: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_cache_same_name')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-same-name-'))
for (const relative of ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const cacheDir = path.join(work, '__cache__')
const want = [
    '{ n: 7 }',
    '7',
    'E::A(3)',
    '3',
    '{ text: hi, flag: true }',
    'true',
    'E::X(yo)',
    '9',
].join('\n')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments, its streams trimmed to LF lines. */
function run(extra) {
    const r = spawnSync(
        camel,
        [...extra, path.join(work, 'main.cml'), 'std::nvm'],
        {
            cwd: work,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        }
    )
    const stdouts = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout: stdouts, stderr }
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

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

/** The cache rows a run recorded for the modules named `lib`: both units share the detail text. */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

// `--cache-root-only` keeps every container under the scratch cache, so nothing lands beside the
// fixture and the cache directory is the whole cache the run can read.
const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
const coldContainers = fs.existsSync(cacheDir)
    ? fs.readdirSync(cacheDir).filter((name) => name.endsWith('.cmc'))
    : []
const coldLib = libCacheRows(cold.stderr)
const coldOneA = rowsOf(cold.stderr, 'a.one')
const coldOneB = rowsOf(cold.stderr, 'b.one')

check(
    'cold: the program prints its two reports from source',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)
check(
    'cold: both `lib` units are named as misses, not hits, and both containers are written',
    coldLib.length === 2 &&
        coldLib.every((row) => row.name === 'cache.miss') &&
        coldContainers.length >= 4,
    `rows ${JSON.stringify(coldLib)}, containers ${JSON.stringify(coldContainers)}`
)
check(
    'cold: both `one` units are named as misses, not hits',
    coldOneA.length > 0 &&
        coldOneB.length > 0 &&
        ![coldOneA, coldOneB].some((rows) => rows.some((row) => row.name === 'cache.hit')),
    `a.one ${JSON.stringify(coldOneA)}, b.one ${JSON.stringify(coldOneB)}`
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
const warmOneA = rowsOf(warm.stderr, 'a.one')
const warmOneB = rowsOf(warm.stderr, 'b.one')
const warmPrelude = rowsOf(warm.stderr, 'prelude')

check(
    'warm: the program prints the same report from the cache',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: both `lib` units are taken from the cache and neither misses',
    warmLib.length === 2 && warmLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmLib)}`
)
check(
    'warm: both `one` units are taken from the cache and neither misses',
    [warmOneA, warmOneB].every(
        (rows) =>
            rows.some((row) => row.name === 'cache.hit') &&
            !rows.some((row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch')
    ),
    `a.one ${JSON.stringify(warmOneA)}, b.one ${JSON.stringify(warmOneB)}`
)
// The ambient prelude is a unit no program names: in a cache root of its own it declares its
// functions and builds none of their bodies, so it writes no record there (a record of declarations
// alone would not carry the bodies an installed prelude record has), and every run of this root
// compiles it from source and names the refusal.
check(
    'warm: the ambient prelude writes no record in a private cache root and its unbuilt graphs are refused',
    warmPrelude.some(
        (row) =>
            row.name === 'cache.miss' &&
            row.detail.startsWith('prelude (') &&
            row.detail.includes('its declared function graphs have bodies the unit did not build here')
    ) &&
        !warmPrelude.some((row) => row.name === 'cache.keymismatch'),
    `prelude ${JSON.stringify(warmPrelude)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)

const off = run(['--no-cache'])
check(
    'cache off: the program prints the same report as the cold and warm runs',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-same-name: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-same-name: ok\n' : 'module-cache-same-name: failed\n')
process.exit(failed === 0 ? 0 : 1)
