#!/usr/bin/env node
/**
 * A library module whose `Match` record names a rule with a `const` parameter is compiled cold by
 * one process and read from the cache by the next: both print the same answer, the warm run hits
 * the library's container -- it is not refused for a rule its record lists -- and the container
 * is the bytes the cold run wrote. Two iterations of one process over a cache root of its own do
 * the same.
 *
 * Usage: node const_rule.mjs --camel <camel>
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`const_rule.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-const-rule-'))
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
function libContainer(cacheDir) {
    if (!fs.existsSync(cacheDir)) return null
    const names = fs.readdirSync(cacheDir).filter((name) => name.startsWith('match_lib-') && name.endsWith('.cmc'))
    return names.length === 1 ? fs.readFileSync(path.join(cacheDir, names[0])) : null
}
function refused(stderr) {
    return (
        stderr.includes('does not declare as the record describes it') ||
        stderr.includes('cache entry cannot be loaded')
    )
}

const cacheDir = path.join(work, '__cache__')
const cold = run(cacheDir, ['--time-phases'], ['std::nvm'])
const coldRows = libRows(cold.stderr)
const coldBytes = libContainer(cacheDir)
check(
    'cold: the rule with a const parameter is compiled from source and the library is cached',
    cold.status === 0 && cold.stdout === '6\n' && coldRows.some((row) => row.name === 'cache.miss') &&
        !refused(cold.stderr) && coldBytes !== null,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${JSON.stringify(coldRows)}, stderr ${JSON.stringify(tail(cold.stderr))}`,
)

const warm = run(cacheDir, ['--time-phases', '-v'], ['std::nvm'])
const warmRows = libRows(warm.stderr)
const warmBytes = libContainer(cacheDir)
check(
    'warm: the record of the const-parameter rule reads back and the library is hit',
    warm.status === 0 && warm.stdout === '6\n' && warmRows.some((row) => row.name === 'cache.hit') &&
        warmRows.every((row) => row.name === 'cache.hit'),
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${JSON.stringify(warmRows)}, stderr ${JSON.stringify(tail(warm.stderr))}`,
)
check(
    'warm: the record is not refused for its rule',
    !refused(warm.stderr),
    `stderr ${JSON.stringify(tail(warm.stderr))}`,
)
check(
    'warm: the container is the bytes the cold run wrote',
    coldBytes !== null && warmBytes !== null && coldBytes.equals(warmBytes),
    `cold ${coldBytes?.length} bytes, warm ${warmBytes?.length} bytes`,
)

const off = run(cacheDir, ['--no-cache'], ['std::nvm'])
check(
    'cache off: the program prints the same answer',
    off.status === 0 && off.stdout === '6\n',
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`,
)

const cacheInProc = path.join(work, '__cache_timeit__')
const inProc = timeitRun(cacheInProc, 2)
const inProcRows = libRows(inProc.stderr)
check(
    'two iterations of one process: both complete and the second hits the library',
    inProc.status === 0 && inProc.report !== null &&
        Array.isArray(inProc.report.samples_ms) && inProc.report.samples_ms.length === 2 &&
        !inProc.report.failed && inProcRows.some((row) => row.name === 'cache.miss') &&
        inProcRows.some((row) => row.name === 'cache.hit') && !refused(inProc.stderr),
    `exit ${inProc.status}, report ${JSON.stringify(inProc.report)}, rows ${JSON.stringify(inProcRows)}, stderr ${JSON.stringify(tail(inProc.stderr))}`,
)
const inProcPlain = run(cacheInProc, ['--time-phases'], ['std::nvm'])
check(
    'two iterations of one process: the container they leave prints the answer',
    inProcPlain.status === 0 && inProcPlain.stdout === '6\n',
    `exit ${inProcPlain.status}, stdout ${JSON.stringify(inProcPlain.stdout)}, stderr ${JSON.stringify(tail(inProcPlain.stderr))}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const entry of checks) {
    if (!entry.holds) failed += 1
    process.stdout.write(`${entry.holds ? 'ok  ' : 'FAIL'}  ${entry.name}${entry.holds ? '' : `\n      ${entry.detail}`}\n`)
}
process.stdout.write(`module-cache-const-rule: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
