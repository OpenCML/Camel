// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's read side, as a run shows it: the container beside a unit's source is read,
 * and the `--time-phases` report says what it answered.
 *
 * The writer exists and is wired to the step that builds a unit, and it writes nothing: a container
 * is written only when a read of the same build would take it, and this build computes the
 * compiler's fingerprint and the front-end options and neither the imports' fingerprints nor the
 * graph format's version. So every answer below is a miss. The checks are the ones a reader can be
 * held to -- that a missing file is a miss, that a file which is not a container, is of another
 * version, or describes another source is a miss too and never an error, and that a run prints what
 * it printed before -- and one for the write side: that a compile of a unit leaves no container
 * beside it and says which key stopped the write. The container is written by hand for the key
 * checks, so they run in the order the reader compares them
 * (`camel/compile/cache/unit_cache.h`), and the source key in both of its stages: the size and the
 * time first, the content only once one of them moved.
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

const LIB = `let factor: int = 3

func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
const MAIN = `import { scale } from lib

func main() sync {
    println(scale(7))
}
`
const EXPECTED_STDOUT = '42\n'

function writeCase() {
    fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
    fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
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

function putCache(text) {
    const directory = path.join(work, '__cmc__')
    fs.mkdirSync(directory, { recursive: true })
    fs.writeFileSync(path.join(directory, 'lib.cmc'), text)
}

function clearCache() {
    fs.rmSync(path.join(work, '__cmc__'), { recursive: true, force: true })
}

/** One run of the two-unit program, with the phase report on standard error. */
function run(extraArgs) {
    const result = spawnSync(camel, [...extraArgs, path.join(work, 'main.cml'), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    return result
}

/** The `cache.*` rows of the report: one per unit the loader asked about. */
function cacheRows(stderr) {
    const rows = []
    const pattern = /"name":"(cache\.[a-z]+)","detail":"([^"]*)"/g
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

// --- the ordinary run: nothing beside the sources -------------------------------------------------

clearCache()
const plain = run(['--time-phases'])
const plainRows = cacheRows(plain.stderr)
check(
    'a run with no cache file compiles every unit and says so',
    plain.status === 0 &&
        plain.stdout === EXPECTED_STDOUT &&
        plainRows.length >= 2 &&
        allNamed(plainRows, 'cache.miss'),
    `exit ${plain.status}, stdout ${JSON.stringify(plain.stdout)}, rows ${describe(plainRows)}`
)
check(
    'no row claims a unit was read back',
    !plainRows.some((row) => row.name === 'cache.hit'),
    describe(plainRows)
)
check(
    'every row names the unit it is about',
    plainRows.length > 0 && plainRows.every((row) => row.detail.length > 0),
    describe(plainRows)
)

// --- the write side: wired, and refused while a key this build cannot compute ----------------------

// A compile asks the cache, misses, builds the unit, and then asks the writer whether a container it
// could write would ever be read back. This build computes the compiler's fingerprint and the
// front-end options and neither the imports' fingerprints nor the graph format's version, so the
// answer is no and nothing is left beside the unit: a container that can never be taken is a file
// that looks like a cache and is not one, and a read of it would spend a read to learn that.
const cacheDir = path.join(work, '__cmc__')
check(
    'a compile leaves no container beside a unit while a key it cannot compute is missing',
    !fs.existsSync(cacheDir),
    `${cacheDir} ${fs.existsSync(cacheDir) ? 'exists' : 'was not created'}`
)

// That check holds both for a writer the gate keeps from writing and for a tree with no writer at
// all, so the sentence is what tells the two apart: it is the gate's own answer, printed by the step
// that would have written the container. A run that never asked the writer cannot print it.
const refused = run(['--log-level', 'info'])
const refusalLine = refused.stderr
    .split('\n')
    .find((line) => line.includes('is not cached'))
const namedTheKey = Boolean(refusalLine) && refusalLine.includes("the imports' interface fingerprints")
check(
    "the step that would write the container says why it left none: the gate's sentence reaches the log",
    refused.status === 0 && refused.stdout === EXPECTED_STDOUT && namedTheKey,
    `exit ${refused.status}, stdout ${JSON.stringify(refused.stdout)}, the log's line about the write: ${JSON.stringify(refusalLine ?? null)}`
)

// --- the switch -----------------------------------------------------------------------------------

const switchedOff = run(['--time-phases', '--no-cache'])
const offRows = cacheRows(switchedOff.stderr)
check(
    '--no-cache turns the read off and the run still prints what it printed',
    switchedOff.status === 0 &&
        switchedOff.stdout === EXPECTED_STDOUT &&
        offRows.length > 0 &&
        allNamed(offRows, 'cache.disabled'),
    `exit ${switchedOff.status}, stdout ${JSON.stringify(switchedOff.stdout)}, rows ${describe(offRows)}`
)

// --- a file that is not a container, and a container of another version -----------------------------

putCache('this is not a cache file\n')
const notContainers = run(['--time-phases'])
check(
    'a file beside the source that is not a container is a miss, not an error',
    notContainers.status === 0 &&
        notContainers.stdout === EXPECTED_STDOUT &&
        cacheRows(notContainers.stderr).some((row) => row.name === 'cache.badmagic'),
    `exit ${notContainers.status}, stdout ${JSON.stringify(notContainers.stdout)}, rows ${describe(cacheRows(notContainers.stderr))}`
)

putCache(container({ version: 2 }))
const otherVersion = run(['--time-phases'])
check(
    'a container of another version is a miss',
    otherVersion.status === 0 && cacheRows(otherVersion.stderr).some((row) => row.name === 'cache.badversion'),
    `exit ${otherVersion.status}, rows ${describe(cacheRows(otherVersion.stderr))}`
)

// --- the keys, in the order the reader compares them -----------------------------------------------

const source = path.join(work, 'lib.cml')
const stat = fs.statSync(source, { bigint: true })

putCache(container({ size: stat.size + 1n }))
const sizeMoved = run(['--time-phases'])
check(
    'the source key comes first: a container written for another size is a miss',
    sizeMoved.status === 0 &&
        cacheRows(sizeMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${sizeMoved.status}, rows ${describe(cacheRows(sizeMoved.stderr))}`
)

// The source key's second stage: a file whose size or time moved is compared by its content, and a
// container that carries the digest of what is there now is not refused for having been written
// before the file was touched. The digest is `sha256Hex` of the file's bytes, the spelling the
// writer stores, so this harness can compute the same number for itself.
const sourceDigest = crypto.createHash('sha256').update(fs.readFileSync(source)).digest('hex')

putCache(container({ size: stat.size + 1n, digest: sourceDigest }))
const contentStayed = run(['--time-phases'])
const contentStayedRows = cacheRows(contentStayed.stderr)
check(
    'a source whose size moved but whose content did not is read past the source key',
    contentStayed.status === 0 &&
        contentStayedRows.some((row) => row.name === 'cache.keyunavailable') &&
        !contentStayedRows.some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentStayed.status}, rows ${describe(contentStayedRows)}`
)

putCache(container({ size: stat.size + 1n, digest: '0'.repeat(64) }))
const contentMoved = run(['--time-phases'])
check(
    'a source whose content moved is refused by the content, not only by the size',
    contentMoved.status === 0 &&
        cacheRows(contentMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentMoved.status}, rows ${describe(cacheRows(contentMoved.stderr))}`
)

if (process.platform === 'linux') {
    // The reader compares `std::filesystem::last_write_time`'s ticks, which on this platform are
    // nanoseconds since the epoch -- the same number `mtimeNs` reads. On another clock the value
    // would not be comparable from here, and a check that guessed one would be measuring nothing.
    putCache(container({ size: stat.size, mtime: stat.mtimeNs }))
    const agreeThenStop = run(['--time-phases'])
    check(
        'a container whose source keys agree stops at the key this tree does not compute',
        agreeThenStop.status === 0 &&
            cacheRows(agreeThenStop.stderr).some((row) => row.name === 'cache.keyunavailable'),
        `exit ${agreeThenStop.status}, rows ${describe(cacheRows(agreeThenStop.stderr))}`
    )
} else {
    skipped(
        'a container whose source keys agree stops at the key this tree does not compute',
        `no comparable file time on ${process.platform}`
    )
}

// --- a stale container changes nothing a run prints ------------------------------------------------

putCache(container({ size: stat.size + 1n, mtime: stat.mtimeNs }))
const stale = run([])
check(
    'a stale container does not change what the run prints',
    stale.status === 0 && stale.stdout === plain.stdout,
    `exit ${stale.status}, stdout ${JSON.stringify(stale.stdout)} vs ${JSON.stringify(plain.stdout)}`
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