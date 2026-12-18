// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's read and write sides, as a run shows them: the container beside a unit's
 * source is read after the unit is declared, and the `--time-phases` report says what it answered.
 *
 * A function-only unit is written as a body and taken on the next run: the warm run has a
 * `cache.hit` for the imported unit and no `gir` row for it, while the entry module still compiles
 * from source and misses. A unit with a top-level value is compiled from source and misses with the
 * reason named; this slice does not carry a top-level segment. The run's own output does not move
 * between cold, warm and `--no-cache`.
 *
 * The key checks are done against the container a real run wrote, one field at a time, so they see
 * the reader's order (the source key in both stages, then imports, compiler, graph format and
 * options) without this script having to know the build's fingerprints. A test that writes a
 * container of its own still uses the same shape `unit_cache.cpp` reads.
 *
 * Run with `node test/tools/unit-cache-readback.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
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
    process.stdout.write(`unit-cache-readback: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`)
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}
function skipped(name, reason) {
    checks.push({ name, holds: true, detail: '', skipped: reason })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'unit-cache-'))

const LIB = `func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * 3
}
`
const MAIN = `import { scale } from lib

func main() sync {
    println(scale(7))
}
`
const VALUE_LIB = `let factor: int = 3

func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
const VALUE_MAIN = `import { scale } from value_lib

func main() sync {
    println(scale(7))
}
`
const EXPECTED_STDOUT = '42\n'

function writeCase() {
    fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
    fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
    fs.writeFileSync(path.join(work, 'value_lib.cml'), VALUE_LIB)
    fs.writeFileSync(path.join(work, 'value_main.cml'), VALUE_MAIN)
}
writeCase()

/** The container, one field per line, exactly the shape `unit_cache.cpp` reads. */
function container(fields) {
    const one = (name, value) => `${name} ${value}`
    return (
        [
            `CAMELCMC ${fields.version ?? 1}`,
            one('graph', fields.graph ?? 0),
            one('options', fields.options ?? '00000000'),
            one('size', fields.size ?? 0),
            one('mtime', fields.mtime ?? 0),
            one('digest', fields.digest ?? '-'),
            one('imports', fields.imports ?? '-'),
            one('compiler', fields.compiler ?? '-'),
            one('payload', fields.payload ?? 0),
            '',
        ].join('\n')
    )
}

// Cache bytes are binary: a body is read and written byte for byte, so the test reads the file as
// latin1 (one character per byte) rather than UTF-8, which would rewrite bytes it cannot decode.
function putCache(text) {
    const directory = path.join(work, '__cmc__')
    fs.mkdirSync(directory, { recursive: true })
    fs.writeFileSync(path.join(directory, 'lib.cmc'), text, 'latin1')
}

function putNamedCache(stem, text) {
    const directory = path.join(work, '__cmc__')
    fs.mkdirSync(directory, { recursive: true })
    fs.writeFileSync(path.join(directory, `${stem}.cmc`), text, 'latin1')
}

function clearCache() {
    fs.rmSync(path.join(work, '__cmc__'), { recursive: true, force: true })
}

/** One run, with the phase report on standard error when asked. */
function run(extraArgs, entry = 'main.cml') {
    const result = spawnSync(camel, [...extraArgs, path.join(work, entry), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    return result
}

/** The `cache.*` rows of the report: one per unit the builder asked about. */
function cacheRows(stderr) {
    return phaseRows(stderr).filter((row) => row.name.startsWith('cache.'))
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function allNamed(rows, name) {
    return rows.length > 0 && rows.every((row) => row.name === name)
}

function describe(rows) {
    return rows.length === 0
        ? 'no cache row at all'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

function cacheFile(stem = 'lib') {
    return path.join(work, '__cmc__', `${stem}.cmc`)
}

function readCache(stem = 'lib') {
    return fs.readFileSync(cacheFile(stem), 'latin1')
}

/** The header fields of a container the test read, as the reader parses them. */
function fieldsOf(text) {
    const fields = {}
    const header = text.split('\n\n')[0]
    for (const line of header.split('\n')) {
        if (!line || line.startsWith('CAMELCMC ')) continue
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    return fields
}

/** The container a real run wrote, with one or more header fields replaced and its record and body kept. */
function withHeader(changes) {
    const split = real.indexOf('\n\n')
    const lines = real.slice(0, split).split('\n')
    for (const [name, value] of Object.entries(changes)) {
        const at = lines.findIndex((line) => line.startsWith(`${name} `))
        if (at < 0) throw new Error(`the container has no ${name} field`)
        lines[at] = `${name} ${value}`
    }
    return lines.join('\n') + real.slice(split)
}

// --- the ordinary run: cold writes a container, warm reads it, the switch turns both off --------

clearCache()
const cold = run([])
check(
    'a cold run compiles the program and prints its answer',
    cold.status === 0 && cold.stdout === EXPECTED_STDOUT,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr)}`
)
check(
    'the cold run leaves a container beside the function-only unit',
    fs.existsSync(cacheFile('lib')),
    `${cacheFile('lib')} ${fs.existsSync(cacheFile('lib')) ? 'exists' : 'was not created'}`
)
check(
    'a container is written only for a unit this slice can take',
    !fs.existsSync(cacheFile('main')),
    `${cacheFile('main')} ${fs.existsSync(cacheFile('main')) ? 'exists' : 'was not created'}`
)

const warm = run([])
check(
    'a warm run prints what the cold run printed, byte for byte',
    warm.status === 0 && warm.stdout === cold.stdout && warm.stderr === cold.stderr,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(warm.stderr)}`
)

const switchedOff = run(['--no-cache'])
check(
    'a run with --no-cache prints what the cold run printed, byte for byte',
    switchedOff.status === 0 &&
        switchedOff.stdout === cold.stdout &&
        switchedOff.stderr === cold.stderr,
    `exit ${switchedOff.status}, stdout ${JSON.stringify(switchedOff.stdout)}, stderr ${JSON.stringify(switchedOff.stderr)}`
)

// --- the phase report: the cold run misses every unit, the warm run hits the imported one -------

clearCache()
const coldPhases = run(['--time-phases'])
const coldRows = cacheRows(coldPhases.stderr)
check(
    'a cold run compiles every unit and says so',
    coldPhases.status === 0 &&
        coldPhases.stdout === EXPECTED_STDOUT &&
        coldRows.length >= 2 &&
        allNamed(coldRows, 'cache.miss'),
    `exit ${coldPhases.status}, stdout ${JSON.stringify(coldPhases.stdout)}, rows ${describe(coldRows)}`
)
check(
    'no cold row claims a unit was read back',
    !coldRows.some((row) => row.name === 'cache.hit'),
    describe(coldRows)
)
check(
    'every cache row names the unit it is about',
    coldRows.length > 0 && coldRows.every((row) => row.detail.length > 0),
    describe(coldRows)
)

const real = readCache('lib')
const realFields = fieldsOf(real)
const warmPhases = run(['--time-phases'])
const warmRows = cacheRows(warmPhases.stderr)
check(
    'a warm run takes the function-only unit from its body',
    warmPhases.status === 0 &&
        warmPhases.stdout === EXPECTED_STDOUT &&
        warmRows.some((row) => row.name === 'cache.hit' && row.detail.startsWith('lib')),
    `exit ${warmPhases.status}, rows ${describe(warmRows)}`
)
check(
    'the warm run does not build the imported unit: no gir row names it',
    !phaseRows(warmPhases.stderr).some((row) => row.name === 'gir' && row.detail === 'lib'),
    phaseRows(warmPhases.stderr)
        .filter((row) => row.name === 'gir')
        .map((row) => row.detail)
        .join(', ')
)
check(
    'the entry module is still compiled from source on a warm run',
    warmRows.some((row) => row.name === 'cache.miss' && row.detail.startsWith('main')),
    describe(warmRows)
)

// --- a top-level value is not in this slice's body: a miss whose reason is named -----------------

const value = run(['--time-phases'], 'value_main.cml')
const valueRows = cacheRows(value.stderr)
check(
    'a unit with a top-level value still runs and is not cached',
    value.status === 0 &&
        value.stdout === EXPECTED_STDOUT &&
        !fs.existsSync(cacheFile('value_lib')) &&
        valueRows.some(
            (row) =>
                row.name === 'cache.miss' &&
                row.detail.includes('value_lib') &&
                row.detail.includes('top level holds values')
        ),
    `exit ${value.status}, stdout ${JSON.stringify(value.stdout)}, rows ${describe(valueRows)}`
)
check(
    'no row claims the top-level-value unit was read back',
    !valueRows.some((row) => row.name === 'cache.hit' && row.detail.startsWith('value_lib')),
    describe(valueRows)
)

// --- the switch, in the phase report -----------------------------------------------------------

const offPhases = run(['--time-phases', '--no-cache'])
const offRows = cacheRows(offPhases.stderr)
check(
    '--no-cache turns the read off and the run still prints what it printed',
    offPhases.status === 0 &&
        offPhases.stdout === EXPECTED_STDOUT &&
        offRows.length > 0 &&
        allNamed(offRows, 'cache.disabled'),
    `exit ${offPhases.status}, stdout ${JSON.stringify(offPhases.stdout)}, rows ${describe(offRows)}`
)

// --- a file that is not a container, and a container of another version -------------------------

clearCache()
putCache('this is not a cache file\n')
const notContainers = run(['--time-phases'])
check(
    'a file beside the source that is not a container is a miss, not an error',
    notContainers.status === 0 &&
        notContainers.stdout === EXPECTED_STDOUT &&
        cacheRows(notContainers.stderr).some((row) => row.name === 'cache.badmagic'),
    `exit ${notContainers.status}, stdout ${JSON.stringify(notContainers.stdout)}, rows ${describe(cacheRows(notContainers.stderr))}`
)

putCache(real.replace('CAMELCMC 1', 'CAMELCMC 2'))
const otherVersion = run(['--time-phases'])
check(
    'a container of another version is a miss',
    otherVersion.status === 0 && cacheRows(otherVersion.stderr).some((row) => row.name === 'cache.badversion'),
    `exit ${otherVersion.status}, rows ${describe(cacheRows(otherVersion.stderr))}`
)

// --- the keys, in the order the reader compares them ---------------------------------------------

putCache(real)
const source = path.join(work, 'lib.cml')

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '-' }))
const sizeOnly = run(['--time-phases'])
check(
    'the source key comes first: a container written for another size and no digest is a miss',
    sizeOnly.status === 0 &&
        cacheRows(sizeOnly.stderr).some((row) => row.name === 'cache.keymismatch') &&
        !cacheRows(sizeOnly.stderr).some((row) => row.name === 'cache.hit'),
    `exit ${sizeOnly.status}, rows ${describe(cacheRows(sizeOnly.stderr))}`
)

const sourceDigest = crypto.createHash('sha256').update(fs.readFileSync(source)).digest('hex')
putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: sourceDigest }))
const contentStayed = run(['--time-phases'])
check(
    'a source whose size moved but whose content did not is read past the source key and hits',
    contentStayed.status === 0 &&
        cacheRows(contentStayed.stderr).some((row) => row.name === 'cache.hit') &&
        !cacheRows(contentStayed.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentStayed.status}, rows ${describe(cacheRows(contentStayed.stderr))}`
)

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '0'.repeat(64) }))
const contentMoved = run(['--time-phases'])
check(
    'a source whose content moved is refused by the content, not only by the size',
    contentMoved.status === 0 &&
        cacheRows(contentMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentMoved.status}, rows ${describe(cacheRows(contentMoved.stderr))}`
)

putCache(withHeader({ imports: 'imports:another-unit' }))
const importsMoved = run(['--time-phases'])
check(
    'an imported interface fingerprint that moved is a key mismatch',
    importsMoved.status === 0 &&
        cacheRows(importsMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${importsMoved.status}, rows ${describe(cacheRows(importsMoved.stderr))}`
)

putCache(withHeader({ compiler: 'compiler:another-build' }))
const compilerMoved = run(['--time-phases'])
check(
    'a compiler that is not the one that wrote the unit is a key mismatch',
    compilerMoved.status === 0 &&
        cacheRows(compilerMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${compilerMoved.status}, rows ${describe(cacheRows(compilerMoved.stderr))}`
)

putCache(withHeader({ graph: BigInt(realFields.graph) + 1n }))
const graphMoved = run(['--time-phases'])
check(
    'a graph format that moved is a key mismatch',
    graphMoved.status === 0 &&
        cacheRows(graphMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${graphMoved.status}, rows ${describe(cacheRows(graphMoved.stderr))}`
)

putCache(withHeader({ options: String(BigInt(realFields.options) + 1n) }))
const optionsMoved = run(['--time-phases'])
check(
    'front-end options that moved are a key mismatch',
    optionsMoved.status === 0 &&
        cacheRows(optionsMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${optionsMoved.status}, rows ${describe(cacheRows(optionsMoved.stderr))}`
)

// --- a stale container changes nothing a run prints ---------------------------------------------

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '-' }))
const stale = run([])
check(
    'a stale container does not change what the run prints',
    stale.status === 0 && stale.stdout === cold.stdout && stale.stderr === cold.stderr,
    `exit ${stale.status}, stdout ${JSON.stringify(stale.stdout)} vs ${JSON.stringify(cold.stdout)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    if (one.skipped) {
        process.stdout.write(`skip  ${one.name} (${one.skipped})\n`)
    } else {
        process.stdout.write(
            `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
        )
    }
}
process.stdout.write(`unit-cache-readback: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)