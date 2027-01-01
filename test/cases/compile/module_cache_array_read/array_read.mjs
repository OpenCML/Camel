// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A cached unit that uses a numeric array's `+` without importing `tensor`: the operators belong to
 * the module that declares them, and a unit that uses one reads that module's interface (design
 * principles 7.7). The read is a dependency of the unit like an import: it is in the unit's cache
 * key and closure, the record keeps it as a `read` line, and a warm run replays the read before it
 * computes the key -- otherwise the warm run of the unit would key without `tensor` and miss.
 *
 * The fixture sits under `test/cases/compile/module_cache_array_read/` and is copied to a scratch
 * directory. `lib` compiles its `plus` and `count` graphs from source on the cold run and writes
 * its container with the statement `read tensor` and no import of `tensor`; the warm run takes `lib`
 * from the cache with the same output, and a run with the cache off prints it too. The entry
 * `main` is not cached (entry units never are): the read belongs to `lib` alone.
 *
 * Run with `node test/cases/compile/module_cache_array_read/array_read.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'

const fixtureDir = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(fixtureDir, '..', '..', '..', '..')
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-array-read: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-array-read-'))
for (const relative of ['main.cml', 'lib.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const cacheDir = path.join(work, '__cache__')
const want = '[5, 7, 9] 3'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments, its streams trimmed to LF lines. */
function run(extra) {
    const r = spawnSync(camel, [...extra, path.join(work, 'main.cml'), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout, stderr }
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

/** The cache rows a run recorded for the unit named `lib` (`lib` or `lib <why>`). */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' ||
                row.name === 'cache.miss' ||
                row.name === 'cache.keymismatch') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

/** The containers a run wrote under the cache root for the unit stem `lib`. */
function libContainers(dir) {
    if (!fs.existsSync(dir)) return []
    return fs.readdirSync(dir).filter((name) => name.startsWith('lib-') && name.endsWith('.cmc'))
}

/** The record of the container a run wrote: the unit it names and the statements its imports replay. */
function recordOf(dir, fileName) {
    return parseRecord(readContainer(fs.readFileSync(path.join(dir, fileName))).record)
}

const readsTensorOnly = (record) => JSON.stringify(record.imports) === JSON.stringify(['read\ttensor'])

// `--cache-root-only` keeps every container under the scratch cache, so the cache directory is the
// whole cache the run can read.
const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
const coldLib = libCacheRows(cold.stderr)
const coldFiles = libContainers(cacheDir)
const coldRecord = coldFiles.length === 1 ? recordOf(cacheDir, coldFiles[0]) : null

check(
    'cold: the program prints what the helper computes with numeric arrays from source',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)
check(
    'cold: the `lib` unit is named as a miss and its container is written',
    coldLib.length > 0 &&
        coldLib.every((row) => row.name === 'cache.miss') &&
        coldFiles.length === 1,
    `lib rows ${JSON.stringify(coldLib)}, lib containers ${JSON.stringify(coldFiles)}`
)
check(
    'cold: the `lib` container is the helper unit',
    coldRecord !== null && coldRecord.unit.endsWith('/lib.cml'),
    `unit ${coldRecord?.unit}`
)
check(
    'cold: the `lib` record carries the read of `tensor` and no import of it',
    coldRecord !== null && readsTensorOnly(coldRecord),
    `import statements ${JSON.stringify(coldRecord?.imports)}`
)
check(
    'cold: the read loads `tensor` without declaring it a unit of the program',
    phaseRows(cold.stderr).every(
        (row) =>
            !(
                (row.name === 'gir' && row.detail === 'tensor') ||
                ((row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
                    (row.detail === 'tensor' || row.detail.startsWith('tensor ')))
            )
    ),
    `tensor rows ${JSON.stringify(phaseRows(cold.stderr).filter((row) => row.detail.startsWith('tensor')))}`
)
check(
    'cold: the entry `main` is not a cached unit, so only the helper has a container',
    coldFiles.length === 1 &&
        !fs
            .readdirSync(cacheDir)
            .some((name) => name.startsWith('main-') && name.endsWith('.cmc')),
    `cache files ${JSON.stringify(fs.existsSync(cacheDir) ? fs.readdirSync(cacheDir) : [])}`
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
const warmFiles = libContainers(cacheDir)
const warmRecord = warmFiles.length === 1 ? recordOf(cacheDir, warmFiles[0]) : null

check(
    'warm: the program prints the same values from the cache',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: the `lib` unit is taken from the cache and misses nothing',
    warmLib.length > 0 &&
        warmLib.some((row) => row.name === 'cache.hit') &&
        !warmLib.some((row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch'),
    `lib rows ${JSON.stringify(warmLib)}`
)
// The ambient prelude is a unit no program names: in a cache root of its own it declares its
// functions and builds none of their bodies, so it writes no record there (a record of declarations
// alone would not carry the bodies an installed prelude record has), and every run of this root
// compiles it from source and names the refusal. The helper is the only unit this fixture caches.
const warmRows = phaseRows(warm.stderr).filter(
    (row) => row.name === 'gir' || row.name === 'cache.miss' || row.name === 'cache.keymismatch'
)
const warmPreludeRefusal = (row) =>
    row.name === 'cache.miss' &&
    row.detail.startsWith('prelude (') &&
    row.detail.includes('its declared function graphs have bodies the unit did not build here')
check(
    'warm: the helper is taken from the cache and only the entry and the ambient prelude are built from source',
    warmRows.filter(
        (row) => row.detail === 'main' || row.detail.startsWith('main ') || warmPreludeRefusal(row)
    ).length === warmRows.length && warmRows.some(warmPreludeRefusal),
    `rows ${JSON.stringify(warmRows)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)
check(
    'warm: the hit replays the read, so the helper keeps its read line and no import of `tensor`',
    warmRecord !== null &&
        warmRecord.unit === coldRecord?.unit &&
        readsTensorOnly(warmRecord),
    `unit ${warmRecord?.unit}, import statements ${JSON.stringify(warmRecord?.imports)}`
)

const off = run(['--no-cache'])
check(
    'cache off: the program prints the same values as the cold and warm runs',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-array-read: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-array-read: ok\n' : 'module-cache-array-read: failed\n')
process.exit(failed === 0 ? 0 : 1)
