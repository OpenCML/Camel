// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * One program run again on the same cache, in a private cache root that starts empty: the warm runs
 * take the imported unit and the type library from their records, name no unit as a miss but the
 * entry and the ambient prelude, and leave every record file the bytes and the modification time
 * the cold run wrote.
 *
 * The ambient prelude is compiled from its source on every run here: the program declares it and
 * never builds its functions, and a record is written whole or not at all, so a cache root that
 * starts empty never gets a container for it -- the refusal is the `cache.miss` row that says its
 * declared function graphs have bodies the unit did not build here. A standard library installed by
 * a build carries a whole prelude record beside its source (the build's pre-generation imports the
 * prelude and builds it); a run that reads the containers beside the sources takes the prelude's
 * declaration from that record as a hit.
 *
 * A rule-declaring unit was once left out of the declaration read, the rules it declares being
 * taken to come from the declarations alone. The record carries them by identity and the
 * declaration read checks those rows against the rules the module declares, as the body read does:
 * no unit is left out for declaring rules. A unit whose declarations are still pending publishes
 * the settled interface and arrangement fingerprints its record carries so the prelude's import
 * closure has both and the prelude's key is computable before the warm run reads it.
 *
 * The type library is declared from its facts and reads its rows on the first lookup of a name they
 * hold; those rows are counted as `cache.pending`, not as a miss.
 *
 * Run with `node test/tools/module-cache-declaration-hits.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that
 * never built the tree has measured nothing and a check that answers nothing must not read as a
 * pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import crypto from 'node:crypto'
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
        `module-cache-declaration-hits: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-declaration-hits-'))
const cacheDir = path.join(work, '__cache__')
const want = '42'

fs.writeFileSync(
    path.join(work, 'lib.cml'),
    `let factor: int = 3

func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
)
fs.writeFileSync(
    path.join(work, 'main.cml'),
    `import { scale } from lib

func main() sync {
    println(scale(7))
}
`
)

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the program on the cache root under the given arguments. */
function run(extra) {
    const r = spawnSync(camel, [...extra, path.join(work, 'main.cml'), 'std::nvm'], {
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

/** The unit a phase row names: the leading word of its detail. */
function unitOf(row) {
    return row.detail.split(' ')[0]
}

/** The cache rows a run recorded for one unit: its own cache fate, not its phases. */
function cacheRowsOf(stderr, unit) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' ||
                row.name === 'cache.miss' ||
                row.name === 'cache.keymismatch') &&
            unitOf(row) === unit
    )
}

/** The `.cmc` records under the cache root: each file's bytes, size and modification time. */
function records() {
    if (!fs.existsSync(cacheDir)) return []
    return fs
        .readdirSync(cacheDir)
        .filter((name) => name.endsWith('.cmc'))
        .sort()
        .map((name) => {
            const file = path.join(cacheDir, name)
            const bytes = fs.readFileSync(file)
            const stat = fs.statSync(file)
            return {
                name,
                size: stat.size,
                mtimeMs: stat.mtimeMs,
                sha256: crypto.createHash('sha256').update(bytes).digest('hex'),
            }
        })
}

const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
const coldRecords = records()
const warmOne = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmOneRecords = records()
const warmTwo = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmTwoRecords = records()
const off = run(['--no-cache'])

check(
    'cold: the program prints its answer from source and writes the imported unit’s record and the type library’s',
    cold.status === 0 &&
        cold.stdout === want &&
        coldRecords.length === 2 &&
        coldRecords.map((one) => one.name.replace(/-[0-9a-f]+\.cmc$/, '')).join(',') === 'lib,types' &&
        cacheRowsOf(cold.stderr, 'lib').some((row) => row.name === 'cache.miss') &&
        cacheRowsOf(cold.stderr, 'prelude').every((row) => row.name !== 'cache.hit') &&
        cacheRowsOf(cold.stderr, 'prelude').some(
            (row) =>
                row.name === 'cache.miss' &&
                row.detail.includes('its declared function graphs have bodies the unit did not build here')
        ),
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, records ${JSON.stringify(coldRecords.map((one) => one.name))}, lib ${JSON.stringify(cacheRowsOf(cold.stderr, 'lib'))}, prelude ${JSON.stringify(cacheRowsOf(cold.stderr, 'prelude'))}`
)

check(
    'cache off: the program prints the same answer',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

// The prelude is compiled from its source on every run of this program: the cache root starts
// empty and the program never builds the prelude's functions, so there is no record to take and
// none to write. Its declarations name 563 rows (475 whose facts are stated and 88 read from their
// text when a name they hold is first asked for), and the pending rows the program's own lookups
// read belong to the type library, not to it.
for (const [label, warm] of [
    ['warm', warmOne],
    ['warm again', warmTwo],
]) {
    const prelude = cacheRowsOf(warm.stderr, 'prelude')
    const lib = cacheRowsOf(warm.stderr, 'lib')
    const misses = phaseRows(warm.stderr).filter(
        (row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch'
    )
    const preludeRefusal = (rows) =>
        rows.some(
            (row) =>
                row.name === 'cache.miss' &&
                row.detail.includes('its declared function graphs have bodies the unit did not build here')
        )
    check(
        `${label}: the program prints the cold run’s answer`,
        warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
    )
    check(
        `${label}: the prelude unit is compiled from its source and writes no container`,
        preludeRefusal(prelude) &&
            prelude.every((row) => row.name !== 'cache.hit' && row.name !== 'cache.keymismatch'),
        `prelude ${JSON.stringify(prelude)}`
    )
    check(
        `${label}: the imported unit is taken from the cache and does not miss`,
        lib.some((row) => row.name === 'cache.hit') &&
            lib.every((row) => row.name !== 'cache.miss' && row.name !== 'cache.keymismatch'),
        `lib ${JSON.stringify(lib)}`
    )
    check(
        `${label}: the type library reads its pending rows and is not a miss`,
        phaseRows(warm.stderr).some(
            (row) => row.name === 'cache.pending' && row.detail === 'types'
        ) &&
            cacheRowsOf(warm.stderr, 'types').every(
                (row) => row.name !== 'cache.miss' && row.name !== 'cache.keymismatch'
            ),
        `types ${JSON.stringify(phaseRows(warm.stderr).filter((row) => unitOf(row) === 'types'))}`
    )
    check(
        `${label}: no unit other than the entry and the prelude is named as a miss, and none is a key mismatch`,
        misses.every((row) => unitOf(row) === 'main' || unitOf(row) === 'prelude') &&
            misses.every((row) => row.name !== 'cache.keymismatch') &&
            preludeRefusal(prelude),
        `misses ${JSON.stringify(misses)}`
    )
    check(
        `${label}: no cache entry was refused and recompiled from source`,
        !warm.stderr.includes('cache entry cannot be loaded') &&
            !phaseRows(warm.stderr).some((row) => row.name === 'cache.keymismatch'),
        `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
    )
}

const sameRecords = (left, right) => JSON.stringify(left) === JSON.stringify(right)
check(
    'warm runs write no record again: every record keeps its bytes and modification time',
    sameRecords(coldRecords, warmOneRecords) && sameRecords(warmOneRecords, warmTwoRecords),
    `cold ${JSON.stringify(coldRecords)}, warm ${JSON.stringify(warmOneRecords)}, warm again ${JSON.stringify(warmTwoRecords)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-declaration-hits: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(
    failed === 0
        ? 'module-cache-declaration-hits: ok\n'
        : 'module-cache-declaration-hits: failed\n'
)
process.exit(failed === 0 ? 0 : 1)
