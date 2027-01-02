#!/usr/bin/env node
/**
 * Two `--timeit` iterations compile the program in two fresh contexts of one process: the first
 * context builds the library from source and writes its container, the second context takes that
 * container from the cache instead of refusing its key and writing one of its own, both iterations
 * complete, and a process that reads the container afterwards prints the library's answer.
 *
 * Usage: node timeit_match_cache.mjs --camel <camel>
 */

import fs from 'fs'
import os from 'os'
import path from 'path'
import url from 'url'
import { spawnSync } from 'child_process'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`timeit_match_cache.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'match-cache-two-contexts-'))
for (const name of ['match_lib.cml', 'main.cml']) {
    fs.copyFileSync(path.join(HERE, name), path.join(work, name))
}
const program = path.join(work, 'main.cml')
const cacheDir = path.join(work, '__cache__')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** The end of a stream, for a failure line: a diagnostic is short, a phase report is not. */
function tail(text, limit = 400) {
    const trimmed = String(text).trim()
    return trimmed.length > limit ? `...${trimmed.slice(-limit)}` : trimmed
}

/** One run of the fixture entry under the given options, the passes after the entry path. */
function run(options, passes) {
    const proc = spawnSync(CAMEL, [...options, program, ...passes], {
        env,
        encoding: 'utf8',
        timeout: 180000,
    })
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

/** The cache rows a run recorded for the library unit (`match_lib` or `match_lib <why>`). */
function libRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            CACHE_OUTCOMES.has(row.name) &&
            (row.detail === 'match_lib' || row.detail.startsWith('match_lib ')),
    )
}

/** The container the library unit wrote, by the name its unit stem gives it. */
function libContainers() {
    if (!fs.existsSync(cacheDir)) return {}
    const entries = {}
    for (const name of fs.readdirSync(cacheDir).sort()) {
        if (name.startsWith('match_lib-') && name.endsWith('.cmc')) {
            entries[name] = fs.readFileSync(path.join(cacheDir, name))
        }
    }
    return entries
}

// One iteration of its own in a fresh cache root: the context builds the library from source and
// writes its container. Its bytes are the bytes the record's type identity decides.
const cold = run(
    ['-vv', '--diag-format', 'json', '--cache-root-only', '--cache-dir', cacheDir, '--timeit', 'std::nvm/1'],
    [],
)
const coldReport = timeitReport(cold.stdout)
const coldContainers = libContainers()
check(
    'the first process compiles the library and writes its container',
    cold.status === 0 && coldReport !== null && Array.isArray(coldReport.samples_ms) &&
        coldReport.samples_ms.length === 1 && !coldReport.failed &&
        Object.keys(coldContainers).length === 1,
    `exit ${cold.status}, report ${JSON.stringify(coldReport)}, containers ${JSON.stringify(Object.keys(coldContainers))}, stderr ${JSON.stringify(tail(cold.stderr))}`,
)

// Two iterations in fresh contexts of one process over that warm container: the first context's
// container is the second context's hit, and reading it leaves the container as it was.
const warm = run(
    ['-vv', '--diag-format', 'json', '--cache-root-only', '--cache-dir', cacheDir, '--timeit', 'std::nvm/2', '--time-phases'],
    [],
)
const warmReport = timeitReport(warm.stdout)
const warmRows = libRows(warm.stderr)
const warmContainers = libContainers()
const coldBytes = Object.values(coldContainers)[0] ?? null
const warmBytes = Object.values(warmContainers)[0] ?? null
check(
    'both contexts of the second process compile and run',
    warm.status === 0 && warmReport !== null && Array.isArray(warmReport.samples_ms) &&
        warmReport.samples_ms.length === 2 && !warmReport.failed,
    `exit ${warm.status}, report ${JSON.stringify(warmReport)}, stderr ${JSON.stringify(tail(warm.stderr))}`,
)
check(
    'the second context takes the library from the cache the first process wrote',
    warmRows.some((row) => row.name === 'cache.hit') &&
        warmRows.every((row) => row.name === 'cache.hit'),
    `library rows ${JSON.stringify(warmRows)}`,
)
check(
    'the container the second process leaves is the bytes the first process wrote',
    coldBytes !== null && warmBytes !== null && coldBytes.equals(warmBytes) &&
        Object.keys(warmContainers).length === 1,
    `cold ${coldBytes?.length} bytes, after ${warmBytes?.length} bytes, names ${JSON.stringify(Object.keys(warmContainers))}`,
)

// The program's own output, from a process that reads the container the second process left.
const plain = run(['--cache-root-only', '--cache-dir', cacheDir], ['std::nvm'])
check(
    'the program prints its result from the container the timeit left',
    plain.status === 0 && plain.stdout === '6\n',
    `exit ${plain.status}, stdout ${JSON.stringify(plain.stdout)}, stderr ${JSON.stringify(tail(plain.stderr))}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = false
for (const entry of checks) {
    failed ||= !entry.holds
    console.log(`${entry.holds ? 'ok  ' : 'FAIL'} ${entry.name}${entry.detail ? `: ${entry.detail}` : ''}`)
}
console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)
