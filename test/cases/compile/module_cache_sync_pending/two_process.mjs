#!/usr/bin/env node
/**
 * A library module whose functions include `sync` ones and whose interface carries a `Match`
 * record of its rule is compiled cold by one process, and the next process compiles the same
 * program from the container the first wrote: both print the same answer, the container is the
 * bytes the first process wrote, and the second run hits it. Two iterations of one process over a
 * cache root of its own do the same.
 *
 * A record that does not read back is no declaration: a container whose declared interface no
 * longer matches the fingerprint its record names is compiled from the unit's source, the run
 * prints the answer without an error, the container is rewritten to the bytes the cold run wrote,
 * and a second iteration in the same process over the same cache reads the rewritten record. A
 * source the record was not written for is compiled from its source too.
 *
 * Usage: node two_process.mjs --camel <camel>
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'
import { parseRecord, readContainer, replaceRecord } from '../../../tools/unit-cache-record.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`two_process.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-sync-pending-'))
const fixture = path.join(HERE)
for (const name of ['match_lib.cml', 'main.cml']) {
    fs.copyFileSync(path.join(fixture, name), path.join(work, name))
}
const program = path.join(work, 'main.cml')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** The end of a stream, for a failure line: a diagnostic is short, a phase report is not. */
function tail(text, limit = 500) {
    const trimmed = String(text).trim()
    return trimmed.length > limit ? `...${trimmed.slice(-limit)}` : trimmed
}

/** One run of the fixture entry: the cache root named on the command line, the passes after it. */
function run(cacheDir, extra, passes) {
    const proc = spawnSync(
        CAMEL,
        ['--cache-root-only', '--cache-dir', cacheDir, ...extra, program, ...passes],
        { cwd: work, encoding: 'utf8', env, timeout: 180000 },
    )
    return { status: proc.status, stdout: proc.stdout ?? '', stderr: proc.stderr ?? '' }
}

/** The report a `--timeit` run prints, in the JSON diagnostic format; null when it printed none. */
function timeitReport(stdout) {
    try {
        return JSON.parse(stdout.slice(stdout.indexOf('{')))
    } catch {
        return null
    }
}

/** `iterations` of one process over `cacheDir`: the report it printed and the cache rows. */
function timeitRun(cacheDir, iterations) {
    const proc = spawnSync(
        CAMEL,
        ['--cache-root-only', '--cache-dir', cacheDir, '--diag-format', 'json', '--timeit',
            `std::nvm/${iterations}`, '--time-phases', program],
        { cwd: work, encoding: 'utf8', env, timeout: 240000 },
    )
    return { status: proc.status, report: timeitReport(proc.stdout ?? ''), stderr: proc.stderr ?? '' }
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The rows the `--time-phases` report a run prints holds for one phase of one unit. */
function reportedRows(stderr, name, detail) {
    const at = stderr.indexOf('{"schema":1,')
    if (at < 0) return null
    try {
        const report = JSON.parse(stderr.slice(at))
        return (report.phases ?? []).filter((row) => row.name === name && row.detail === detail)
    } catch {
        return null
    }
}

/** The cache rows a `--time-phases` run records for a unit: `cache.<outcome>`, unit and detail. */
const CACHE_OUTCOMES = new Set([
    'cache.hit',
    'cache.recordonly',
    'cache.disabled',
    'cache.miss',
    'cache.unreadable',
    'cache.badmagic',
    'cache.badversion',
    'cache.keymismatch',
    'cache.keyunavailable',
    'cache.badrecord',
])

/** The cache rows a run recorded for the library unit (`match_lib` or `match_lib <why>`). */
function libRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            CACHE_OUTCOMES.has(row.name) &&
            (row.detail === 'match_lib' || row.detail.startsWith('match_lib ')),
    )
}

/** The containers written for the library, by the name its unit stem gives it. */
function containers(cacheDir) {
    if (!fs.existsSync(cacheDir)) return {}
    const entries = {}
    for (const name of fs.readdirSync(cacheDir).sort()) {
        if (name.startsWith('match_lib-') && name.endsWith('.cmc')) {
            entries[name] = fs.readFileSync(path.join(cacheDir, name))
        }
    }
    return entries
}

function libContainer(cacheDir) {
    const all = containers(cacheDir)
    const names = Object.keys(all)
    return names.length === 1 ? all[names[0]] : null
}

/** The library runs a fresh cache directory cold and returns the bytes it wrote. */
function coldWrite(cacheDir) {
    const cold = run(cacheDir, ['--time-phases'], ['std::nvm'])
    return { cold, bytes: libContainer(cacheDir) }
}

/** A container whose record names a fingerprint its declared interface no longer matches. */
function tampered(cacheDir) {
    const bytes = libContainer(cacheDir)
    if (bytes === null) return false
    const name = Object.keys(containers(cacheDir))[0]
    const container = readContainer(bytes)
    const record = parseRecord(container.record)
    record.declaredInterfaceFingerprint = '0'.repeat(64)
    fs.writeFileSync(path.join(cacheDir, name), replaceRecord(bytes, record))
    return true
}

const errorsOf = (stderr) =>
    stderr
        .split('\n')
        .filter((line) => /cache entry cannot be loaded|error|Error|failed to|not declared/.test(line))
        .slice(0, 4)

// ---- (1) two processes over one cache root ----------------------------------------------------
const cacheDir = path.join(work, '__cache__')
const { cold, bytes: coldBytes } = coldWrite(cacheDir)
const coldRows = libRows(cold.stderr)
check(
    'cold: the first process compiles the library from source and prints its answer',
    cold.status === 0 && cold.stdout === '6\n' && coldRows.some((row) => row.name === 'cache.miss') &&
        !coldRows.some((row) => row.name === 'cache.hit') && coldBytes !== null,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${JSON.stringify(coldRows)}, stderr ${JSON.stringify(tail(cold.stderr))}`,
)

const warm = run(cacheDir, ['--time-phases'], ['std::nvm'])
const warmRows = libRows(warm.stderr)
const warmBytes = libContainer(cacheDir)
check(
    'warm: the second process compiles the program from the cache and prints the same answer',
    warm.status === 0 && warm.stdout === '6\n' && warm.stdout === cold.stdout &&
        warmRows.some((row) => row.name === 'cache.hit') &&
        warmRows.every((row) => row.name === 'cache.hit'),
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${JSON.stringify(warmRows)}, stderr ${JSON.stringify(tail(warm.stderr))}`,
)
check(
    'warm: the container is the bytes the first process wrote',
    coldBytes !== null && warmBytes !== null && coldBytes.equals(warmBytes),
    `cold ${coldBytes?.length} bytes, warm ${warmBytes?.length} bytes`,
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    errorsOf(warm.stderr).length === 0 &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `lines ${JSON.stringify(errorsOf(warm.stderr))}`,
)
// The declaration rows a hit reads are parsed before the declaration and kept: one parse of each
// group, charged to `cache.pending.parse`, and no read-back trial of its own.
const warmPendingRows = reportedRows(warm.stderr, 'cache.pending', 'match_lib') ?? []
const warmParseRows = reportedRows(warm.stderr, 'cache.pending.parse', 'match_lib') ?? []
const warmValidateRows = reportedRows(warm.stderr, 'cache.pending.validate', 'match_lib') ?? []
check(
    'warm: the declaration rows are parsed once -- one parse of each group, none for a trial read-back',
    warm.status === 0 && warmValidateRows.length === 0 && warmParseRows.length >= 1 &&
        warmParseRows.length === warmPendingRows.length,
    `pending ${warmPendingRows.length}, parse ${warmParseRows.length}, validate ${warmValidateRows.length}, rows ${JSON.stringify(phaseRows(warm.stderr).filter((row) => row.detail === 'match_lib').slice(0, 20))}`,
)

const off = run(cacheDir, ['--no-cache'], ['std::nvm'])
check(
    'cache off: the program prints the same answer',
    off.status === 0 && off.stdout === '6\n',
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`,
)

// ---- (2) two iterations of one process ----------------------------------------------------------
const cacheInProc = path.join(work, '__cache_timeit__')
const inProc = timeitRun(cacheInProc, 2)
const inProcRows = libRows(inProc.stderr)
const inProcBytes = libContainer(cacheInProc)
check(
    'two iterations of one process: both compile the program and complete',
    inProc.status === 0 && inProc.report !== null &&
        Array.isArray(inProc.report.samples_ms) && inProc.report.samples_ms.length === 2 &&
        !inProc.report.failed && errorsOf(inProc.stderr).length === 0,
    `exit ${inProc.status}, report ${JSON.stringify(inProc.report)}, stderr ${JSON.stringify(tail(inProc.stderr))}`,
)
check(
    'two iterations of one process: the first writes the library container and the second hits it',
    inProcRows.some((row) => row.name === 'cache.miss') &&
        inProcRows.some((row) => row.name === 'cache.hit') &&
        !inProcRows.some((row) => row.name === 'cache.keymismatch'),
    `rows ${JSON.stringify(inProcRows)}`,
)
check(
    'two iterations of one process: the container is the bytes the cold process wrote',
    coldBytes !== null && inProcBytes !== null && coldBytes.equals(inProcBytes),
    `cold ${coldBytes?.length} bytes, in-process ${inProcBytes?.length} bytes`,
)

// ---- (3) a record that does not read back compiles from source, without an error ----------------
const cacheBad = path.join(work, '__cache_unreadable__')
const coldBad = coldWrite(cacheBad)
const tamperOk = tampered(cacheBad)
const fallback = run(cacheBad, ['--time-phases', '-v'], ['std::nvm'])
const fallbackRows = libRows(fallback.stderr)
const fallbackBytes = libContainer(cacheBad)
check(
    'unreadable record: the run compiles the library from source and prints the answer with no error',
    tamperOk && fallback.status === 0 && fallback.stdout === '6\n' &&
        errorsOf(fallback.stderr).length === 0 &&
        !fallbackRows.some((row) => row.name === 'cache.hit') && fallbackRows.length > 0,
    `tampered ${tamperOk}, exit ${fallback.status}, stdout ${JSON.stringify(fallback.stdout)}, rows ${JSON.stringify(fallbackRows)}, lines ${JSON.stringify(errorsOf(fallback.stderr))}, stderr ${JSON.stringify(tail(fallback.stderr))}`,
)
check(
    'unreadable record: the container is rewritten to the bytes the cold run wrote',
    coldBad.bytes !== null && fallbackBytes !== null && coldBad.bytes.equals(fallbackBytes),
    `cold ${coldBad.bytes?.length} bytes, fallback ${fallbackBytes?.length} bytes`,
)
const afterFallback = run(cacheBad, ['--time-phases'], ['std::nvm'])
check(
    'unreadable record: the next process hits the rewritten container',
    afterFallback.status === 0 && afterFallback.stdout === '6\n' &&
        libRows(afterFallback.stderr).some((row) => row.name === 'cache.hit'),
    `exit ${afterFallback.status}, stdout ${JSON.stringify(afterFallback.stdout)}, rows ${JSON.stringify(libRows(afterFallback.stderr))}`,
)

const cacheBadInProc = path.join(work, '__cache_unreadable_timeit__')
coldWrite(cacheBadInProc)
const tamperInProc = tampered(cacheBadInProc)
const badInProc = timeitRun(cacheBadInProc, 2)
const badInProcRows = libRows(badInProc.stderr)
const badAfter = run(cacheBadInProc, ['--time-phases'], ['std::nvm'])
check(
    'unreadable record in two iterations of one process: both compile the program and the next round hits',
    tamperInProc && badInProc.status === 0 && badInProc.report !== null &&
        Array.isArray(badInProc.report.samples_ms) && badInProc.report.samples_ms.length === 2 &&
        !badInProc.report.failed && errorsOf(badInProc.stderr).length === 0 &&
        badInProcRows.some((row) => row.name !== 'cache.hit') &&
        badInProcRows.some((row) => row.name === 'cache.hit') &&
        badAfter.status === 0 && badAfter.stdout === '6\n' &&
        libRows(badAfter.stderr).some((row) => row.name === 'cache.hit'),
    `tampered ${tamperInProc}, exit ${badInProc.status}, report ${JSON.stringify(badInProc.report)}, rows ${JSON.stringify(badInProcRows)}, after ${JSON.stringify(badAfter.stdout)}, stderr ${JSON.stringify(tail(badInProc.stderr))}`,
)

// ---- (4) a source the record was not written for ------------------------------------------------
const cacheStale = path.join(work, '__cache_stale__')
const coldStale = coldWrite(cacheStale)
const sourcePath = path.join(work, 'match_lib.cml')
fs.writeFileSync(
    sourcePath,
    fs.readFileSync(sourcePath, 'utf8').replace('return a + 5', 'return a + 6'),
)
const stale = run(cacheStale, ['--time-phases', '-v'], ['std::nvm'])
const staleRows = libRows(stale.stderr)
const staleBytes = libContainer(cacheStale)
check(
    'stale source: the run compiles the new source and prints its answer with no error',
    stale.status === 0 && stale.stdout === '7\n' && errorsOf(stale.stderr).length === 0 &&
        !staleRows.some((row) => row.name === 'cache.hit') && staleRows.length > 0,
    `exit ${stale.status}, stdout ${JSON.stringify(stale.stdout)}, rows ${JSON.stringify(staleRows)}, stderr ${JSON.stringify(tail(stale.stderr))}`,
)
check(
    'stale source: the container is rewritten for the new source',
    coldStale.bytes !== null && staleBytes !== null && !coldStale.bytes.equals(staleBytes),
    `cold ${coldStale.bytes?.length} bytes, stale ${staleBytes?.length} bytes`,
)
const staleAgain = run(cacheStale, ['--time-phases'], ['std::nvm'])
check(
    'stale source: the next process hits the rewritten container',
    staleAgain.status === 0 && staleAgain.stdout === '7\n' &&
        libRows(staleAgain.stderr).some((row) => row.name === 'cache.hit'),
    `exit ${staleAgain.status}, stdout ${JSON.stringify(staleAgain.stdout)}, rows ${JSON.stringify(libRows(staleAgain.stderr))}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const entry of checks) {
    if (!entry.holds) failed += 1
    process.stdout.write(`${entry.holds ? 'ok  ' : 'FAIL'}  ${entry.name}${entry.holds ? '' : `\n      ${entry.detail}`}\n`)
}
process.stdout.write(`module-cache-sync-pending: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
