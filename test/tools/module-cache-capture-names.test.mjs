// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two modules named `lib` export the same-named top-level value `bias`: `one/lib.cml` declares 3
 * and `one/x/lib.cml` declares 7. The cached unit `one.one` captures both values -- its `run` graph
 * reads its own `lib`, and the `x.x::bias_plus` instance it builds reads the `lib` that `x.x`
 * imports. Both captures are shown as `lib::bias`; a cache body that records that shown name
 * records the same text twice, and a reader that has to pick a `lib` out of a program with two of
 * them either refuses the body or builds the wrong value on the warm run.
 *
 * The fixture sits under `test/cases/compile/module_cache_capture_names/` and is copied to a
 * scratch directory. The cold run writes the `one` container; its body names each capture of a
 * top-level value by the value's module identity (`<module identity>::bias`), while the interface
 * facts keep the shown name `lib::bias`. The warm run hits the unit and prints what the cold run
 * and the cache-off run print; a run with the cache off prints it too.
 *
 * Run with `node test/tools/module-cache-capture-names.test.mjs`. It needs an install (this tree's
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
        `module-cache-capture-names: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_cache_capture_names')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-capture-names-'))
for (const relative of ['main.cml', 'one/one.cml', 'one/lib.cml', 'one/x/x.cml', 'one/x/lib.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const cacheDir = path.join(work, '__cache__')
const want = ['3', '7', '0'].join('\n')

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

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

/** The cache rows a run recorded for the modules named `lib`: both units share the detail text. */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

/** The containers a run wrote for units of one stem under the cache root. */
function containersOf(dir, stem) {
    if (!fs.existsSync(dir)) return []
    return fs.readdirSync(dir).filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
}

/** The unit a container names and the bytes of its body, which follow the record. */
function readContainer(dir, fileName) {
    const bytes = fs.readFileSync(path.join(dir, fileName))
    const headerEnd = bytes.indexOf(Buffer.from('\n\n'))
    const fields = {}
    const header = bytes.subarray(0, headerEnd).toString('latin1')
    for (const line of header.split('\n')) {
        if (!line || line.startsWith('CAMELCMC ')) continue
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    const recordBytes = Number(fields.record ?? 0)
    const payloadBytes = Number(fields.payload ?? 0)
    const recordStart = headerEnd + 2
    const record = bytes.subarray(recordStart, recordStart + recordBytes).toString('latin1')
    const body = bytes.subarray(recordStart + recordBytes, recordStart + recordBytes + payloadBytes)
    const unit = record
        .split('\n')
        .find((line) => line.startsWith('unit '))
    return { unit: unit === undefined ? '' : unit.slice(5), body }
}

/**
 * The fixed-width text entries of a string in a body: a capture name of a graph block is written
 * with a four-byte little-endian count before it, the way every string of the format is.
 */
function hasText(body, text) {
    const count = Buffer.alloc(4)
    count.writeUInt32LE(Buffer.byteLength(text), 0)
    return body.includes(Buffer.concat([count, Buffer.from(text)]))
}

// `--cache-root-only` keeps every container under the scratch cache, so the cache directory is the
// whole cache the run can read.
const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
const coldLib = libCacheRows(cold.stderr)
const coldOne = rowsOf(cold.stderr, 'one.one')
const coldLibFiles = containersOf(cacheDir, 'lib')
const coldOneFiles = containersOf(cacheDir, 'one')
const libRecords = coldLibFiles.map((name) => readContainer(cacheDir, name))
const libIdentities = libRecords.map((record) => record.unit).sort()
const oneRecord = coldOneFiles.length === 1 ? readContainer(cacheDir, coldOneFiles[0]) : null

check(
    'cold: the program prints both values and the instance call from source',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)
check(
    'cold: the `one` unit is named as a miss and its container is written',
    coldOne.some((row) => row.name === 'cache.miss') &&
        !coldOne.some((row) => row.name === 'cache.hit') &&
        coldOneFiles.length === 1,
    `one.one rows ${JSON.stringify(coldOne)}, one containers ${JSON.stringify(coldOneFiles)}`
)
check(
    'cold: the two `lib` units are named as misses and both containers are written',
    coldLib.length === 2 &&
        coldLib.every((row) => row.name === 'cache.miss') &&
        coldLibFiles.length === 2,
    `lib rows ${JSON.stringify(coldLib)}, lib containers ${JSON.stringify(coldLibFiles)}`
)
check(
    'cold: the two `lib` containers are two units, one per `bias` declaration',
    libIdentities.length === 2 &&
        libIdentities[0] !== libIdentities[1] &&
        libIdentities.some((unit) => unit.endsWith('/one/lib.cml')) &&
        libIdentities.some((unit) => unit.endsWith('/one/x/lib.cml')),
    `lib units ${JSON.stringify(libIdentities)}`
)

const idOwn = libIdentities.find((unit) => unit.endsWith('/one/lib.cml'))
const idOther = libIdentities.find((unit) => unit.endsWith('/one/x/lib.cml'))
check(
    'cold: the `one` body names each capture of a top-level value by the value\'s module identity',
    oneRecord !== null &&
        oneRecord.unit.endsWith('/one/one.cml') &&
        idOwn !== undefined &&
        idOther !== undefined &&
        hasText(oneRecord.body, `${idOwn}::bias`) &&
        hasText(oneRecord.body, `${idOther}::bias`),
    `unit ${oneRecord?.unit}, wanted ${idOwn}::bias and ${idOther}::bias in ${oneRecord?.body.length} body bytes`
)
check(
    'cold: the `one` body records no capture name as the shared module name `lib::bias`',
    oneRecord !== null && !hasText(oneRecord.body, 'lib::bias'),
    `body has a length-prefixed 'lib::bias' capture entry`
)
check(
    'cold: the interface facts of the `one` body still show the capture as `lib::bias`',
    oneRecord !== null &&
        oneRecord.body.includes(Buffer.from('uses=lib::bias')) &&
        !oneRecord.body.includes(Buffer.from('uses=@entry/')),
    'the interface facts of the body name the module, not its identity'
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
const warmOne = rowsOf(warm.stderr, 'one.one')

check(
    'warm: the program prints the same values from the cache',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: the `one` unit is taken from the cache and misses nothing',
    warmOne.some((row) => row.name === 'cache.hit') &&
        !warmOne.some((row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch'),
    `one.one rows ${JSON.stringify(warmOne)}`
)
check(
    'warm: both `lib` units are taken from the cache and neither misses',
    warmLib.length === 2 && warmLib.every((row) => row.name === 'cache.hit'),
    `lib rows ${JSON.stringify(warmLib)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)
const warmOneRecord = coldOneFiles.length === 1 ? readContainer(cacheDir, coldOneFiles[0]) : null
check(
    'warm: the hit left the `one` body naming both captures by their module identities',
    warmOneRecord !== null &&
        warmOneRecord.unit.endsWith('/one/one.cml') &&
        idOwn !== undefined &&
        idOther !== undefined &&
        hasText(warmOneRecord.body, `${idOwn}::bias`) &&
        hasText(warmOneRecord.body, `${idOther}::bias`),
    `unit ${warmOneRecord?.unit}`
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
process.stdout.write(`module-cache-capture-names: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-capture-names: ok\n' : 'module-cache-capture-names: failed\n')
process.exit(failed === 0 ? 0 : 1)
