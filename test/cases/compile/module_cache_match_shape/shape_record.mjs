#!/usr/bin/env node
/**
 * A library module that declares only a rule with a `const` parameter is written to its container
 * by one process, and the next process compiles a program whose `Match<library::rule>` names that
 * rule: the library's record carries the rule's shape (its fields and their types), the warm run
 * resolves the `Match` record from the shape the record carries without the rule's text being read
 * for the consumer, and both runs print the same answer. Two iterations of one process over a
 * cache root of its own do the same.
 *
 * Usage: node shape_record.mjs --camel <camel>
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`shape_record.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-match-shape-'))
for (const name of ['match_lib.cml', 'main.cml']) {
    fs.copyFileSync(path.join(HERE, name), path.join(work, name))
}
const program = path.join(work, 'main.cml')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}
function tail(text, limit = 500) {
    const trimmed = String(text).trim()
    return trimmed.length > limit ? `...${trimmed.slice(-limit)}` : trimmed
}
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
/** The cache rows a run records for a unit: `cache.<outcome>`, unit and detail. */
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
function libRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            CACHE_OUTCOMES.has(row.name) &&
            (row.detail === 'match_lib' || row.detail.startsWith('match_lib ')),
    )
}
function libContainers(cacheDir) {
    if (!fs.existsSync(cacheDir)) return {}
    const entries = {}
    for (const name of fs.readdirSync(cacheDir).sort()) {
        if (name.startsWith('match_lib-') && name.endsWith('.cmc')) {
            entries[name] = fs.readFileSync(path.join(cacheDir, name))
        }
    }
    return entries
}
function shapeRows(cacheDir) {
    const all = libContainers(cacheDir)
    const names = Object.keys(all)
    if (names.length !== 1) return null
    try {
        return parseRecord(readContainer(all[names[0]]).record).shapes ?? []
    } catch {
        return null
    }
}
const failures = (stderr) =>
    stderr
        .split('\n')
        .filter((line) => /no rule named|error|Error|cache entry cannot be loaded|does not declare/.test(line))
        .slice(0, 4)

// ---- cold: the library is read from its source and its record carries the rule's shape --------
const cacheDir = path.join(work, '__cache__')
const cold = run(cacheDir, ['--time-phases'], ['std::nvm'])
const coldShapes = shapeRows(cacheDir)
const coldContainer = libContainers(cacheDir)
const coldBytes = Object.values(coldContainer)[0] ?? null
const coldShape = coldShapes?.[0]
const fieldNames = coldShape?.fields?.map((field) => field.name) ?? []
const fieldKinds = coldShape?.fields?.map((field) => field.kind) ?? []
const constType = coldShape?.fields?.find((field) => field.name === 'k')?.type ?? ''
check(
    'cold: the library is compiled from its source and prints the answer',
    cold.status === 0 && cold.stdout === '1\n' && failures(cold.stderr).length === 0 &&
        coldBytes !== null,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, lines ${JSON.stringify(failures(cold.stderr))}, stderr ${JSON.stringify(tail(cold.stderr))}`,
)
check(
    'cold: the library record carries the shape of its rule: its fields and the const field type',
    coldShape !== undefined && coldShape.name === 'add_const' && coldShape.module.length > 0 &&
        coldShape.generic === false && fieldNames.join(',') === 'x,k' &&
        fieldKinds.join(',') === '0,1' && constType.length > 0,
    `shapes ${JSON.stringify(coldShapes)}`,
)

// ---- warm: the next process reads the shape from the record, not the rule's text ---------------
const warm = run(cacheDir, ['--time-phases', '-v'], ['std::nvm'])
const warmShapes = shapeRows(cacheDir)
const warmBytes = Object.values(libContainers(cacheDir))[0] ?? null
check(
    'warm: the next process resolves Match<library::rule> and prints the answer with no error',
    warm.status === 0 && warm.stdout === '1\n' && failures(warm.stderr).length === 0,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, lines ${JSON.stringify(failures(warm.stderr))}, rows ${JSON.stringify(libRows(warm.stderr))}, stderr ${JSON.stringify(tail(warm.stderr))}`,
)
check(
    'warm: the library is hit and its container is the bytes the cold run wrote',
    coldBytes !== null && warmBytes !== null && coldBytes.equals(warmBytes) &&
        warmShapes !== null && warmShapes.length === 1 &&
        libRows(warm.stderr).some((row) => row.name === 'cache.hit') &&
        libRows(warm.stderr).every((row) => row.name === 'cache.hit'),
    `cold ${coldBytes?.length} bytes, warm ${warmBytes?.length} bytes, rows ${JSON.stringify(libRows(warm.stderr))}`,
)

// ---- two iterations of one process --------------------------------------------------------------
const cacheInProc = path.join(work, '__cache_timeit__')
const inProc = timeitRun(cacheInProc, 2)
const inProcRows = libRows(inProc.stderr)
const inProcShapes = shapeRows(cacheInProc)
const inProcPlain = run(cacheInProc, ['--time-phases'], ['std::nvm'])
check(
    'two iterations of one process: both resolve the shape and complete, and the second hits the library',
    inProc.status === 0 && inProc.report !== null &&
        Array.isArray(inProc.report.samples_ms) && inProc.report.samples_ms.length === 2 &&
        !inProc.report.failed && failures(inProc.stderr).length === 0 &&
        inProcShapes !== null && inProcShapes.length === 1 &&
        inProcRows.some((row) => row.name === 'cache.miss') &&
        inProcRows.some((row) => row.name === 'cache.hit') &&
        inProcPlain.status === 0 && inProcPlain.stdout === '1\n',
    `exit ${inProc.status}, report ${JSON.stringify(inProc.report)}, rows ${JSON.stringify(inProcRows)}, shapes ${JSON.stringify(inProcShapes)}, plain ${JSON.stringify(inProcPlain.stdout)}, stderr ${JSON.stringify(tail(inProc.stderr))}`,
)

const off = run(cacheDir, ['--no-cache'], ['std::nvm'])
check(
    'cache off: the program prints the same answer',
    off.status === 0 && off.stdout === '1\n',
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const entry of checks) {
    if (!entry.holds) failed += 1
    process.stdout.write(`${entry.holds ? 'ok  ' : 'FAIL'}  ${entry.name}${entry.holds ? '' : `\n      ${entry.detail}`}\n`)
}
process.stdout.write(`module-cache-match-shape: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
