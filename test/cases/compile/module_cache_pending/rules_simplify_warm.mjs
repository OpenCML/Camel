// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A warm cache and a pass library compiled from source, on each of the four back ends.
 *
 * `accuracy_licence_target.cml` imports `log` from `math`; the run applies
 * `accuracy_counts::report`, `rules::simplify`, `accuracy_counts::report` and `std::<backend>`.
 * The cache root starts empty and only that root is read, so the first run compiles `math` from
 * its source and leaves its record in the root. A later run declares `math` from that record,
 * which carries its fact rows and leaves the rest of its declaration rows pending; `rules` is a
 * pass library, declared from its source in the pass program. The condition of the `float_double` rule is `exact_doubling`,
 * whose body calls `abs` and `trunc`, two names `math` declares in its pending rows and the run
 * has not looked up before: building the pass instance asks for them, and the lookup must read
 * their pending group. A lookup answered from what the record states alone leaves an
 * `UnresolvedReference` at the `exact_doubling` condition and the pass reports its library as not
 * compiling.
 *
 * The cold run is checked for the report it prints and the cache it writes; each back end then
 * runs the same warm pipeline and must print the same report and answer, with the pending read of
 * `abs` and `trunc` in the run's own log and no `UnresolvedReference`.
 *
 * A record whose pending declaration row no longer reads back at its source (the `text` hash of
 * `log`'s row changed) is not taken at all: math is compiled from its source, the run prints the
 * same report and answer, the miss names the row, and the record is written again clean.
 *
 * Run with `node test/cases/compile/module_cache_pending/rules_simplify_warm.mjs`. It needs an
 * install (this tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because
 * a machine that never built the tree has measured nothing and a check that answers nothing must
 * not read as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '../../../..')
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `rules-simplify-warm: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const target = path.join(repoRoot, 'test', 'cases', 'modules', 'rules', 'accuracy_licence_target.cml')
const caseDir = path.join(repoRoot, 'test', 'cases', 'modules', 'rules')
const env = {
    ...process.env,
    CAMEL_HOME: home,
    // The pass `accuracy_counts::report` is written beside the target, in a module root the plans
    // put on CAMEL_PACKAGES: name the same directory here, so the case runs the same command on a
    // machine that runs it by hand.
    CAMEL_PACKAGES: [process.env.CAMEL_PACKAGES, caseDir].filter(Boolean).join(path.delimiter),
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'rules-simplify-warm-'))
const cache = path.join(work, 'cache')
fs.mkdirSync(cache, { recursive: true })

// The report before the pass (three lines), the report after it (three lines) and the program's
// own answer: `plain` keeps `log` and returns 0 at 1e-30, `licensed` gets `log1p` and returns
// 1e-30, `guarded` is `#strict` and keeps `log`.
const linesBefore = ['plain 1 0', 'licensed 1 0', 'guarded 1 0']
const linesAfter = ['plain 1 0', 'licensed 0 1', 'guarded 1 0']
const answer = '0.0 1e-30 0.0'
const expected = [...linesBefore, ...linesAfter, answer]

/** The stdout lines of a run, with CRLF and trailing blanks dropped: the report is text. */
function linesOf(stdout) {
    return String(stdout)
        .replace(/\r\n/g, '\n')
        .split('\n')
        .map((line) => line.replace(/[ \t]+$/, ''))
        .filter((line) => line.length > 0)
}

function run(extraArgs, backend) {
    return spawnSync(
        camel,
        [
            ...extraArgs,
            '--cache-root-only',
            '--cache-dir',
            cache,
            target,
            'accuracy_counts::report',
            'rules::simplify',
            'accuracy_counts::report',
            `std::${backend}`,
        ],
        {
            cwd: repoRoot,
            encoding: 'utf-8',
            env,
            timeout: 120000,
            maxBuffer: 64 * 1024 * 1024,
        }
    )
}

/** The `--time-phases` report of a run's stderr, or null when it wrote none. */
function reportOf(stderr) {
    const at = String(stderr).indexOf('{"schema":')
    if (at < 0) return null
    try {
        return JSON.parse(String(stderr).slice(at))
    } catch {
        return null
    }
}

const cold = run([], 'nvm')
check(
    'a cold run of the accuracy report pipeline prints both reports and the answer and writes math to the cache',
    cold.status === 0 &&
        JSON.stringify(linesOf(cold.stdout)) === JSON.stringify(expected) &&
        fs.readdirSync(cache).some((name) => /^math-[0-9a-f]{8}\.cmc$/.test(name)),
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, records ${JSON.stringify(
        fs.readdirSync(cache)
    )}, stderr ${JSON.stringify(String(cold.stderr)).slice(-600)}`
)

const backends = ['nvm', 'fvm', 'jit', 'prl']
for (const backend of backends) {
    const warm = run(['-vv'], backend)
    const stdout = linesOf(warm.stdout)
    const stderr = String(warm.stderr)
    const recordHit = new RegExp(
        "Module 'math' is declared from the \\d+ fact row\\(s\\) of its record"
    ).test(stderr)
    const absRead = /on the first lookup of 'abs'/.test(stderr)
    const truncRead = /on the first lookup of 'trunc'/.test(stderr)
    check(
        `a warm run on std::${backend} reports the same lines and the same answer`,
        warm.status === 0 && JSON.stringify(stdout) === JSON.stringify(expected),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(stderr).slice(-800)}`
    )
    check(
        `a warm run on std::${backend} declares math from its record, reads abs and trunc from its pending rows, and leaves no unresolved name`,
        warm.status === 0 &&
            recordHit &&
            absRead &&
            truncRead &&
            !stderr.includes('UnresolvedReference') &&
            !stderr.includes('PassNotApplicable'),
        `exit ${warm.status}, record ${recordHit}, abs ${absRead}, trunc ${truncRead}, unresolved ${stderr.includes(
            'UnresolvedReference'
        )}, records ${JSON.stringify(fs.readdirSync(cache))}, stderr ${JSON.stringify(stderr).slice(
            -600
        )}`
    )
}

// math's declaration rows that state no facts (`log`, a generic function with a condition) are
// pending rows: the record states the row's place in the source and a text hash that must read
// back from it. A record whose row no longer reads back at its source is not taken at all: the run
// compiles math from its source as a cold run does, prints the same lines, names the row, and
// writes the record again; the run after it takes math from the record with no bad record.
const mathRecord = fs.readdirSync(cache).find((name) => /^math-[0-9a-f]{8}\.cmc$/.test(name))
let patched = false
let patchProblem = ''
let originalRows = null
if (mathRecord !== undefined) {
    try {
        const file = path.join(cache, mathRecord)
        const bytes = fs.readFileSync(file)
        const container = readContainer(bytes)
        const rowsText = parseRecord(container.record).declaredInterface
        originalRows = rowsText
        const before = rowsText.toString('latin1')
        const rowAt = before.indexOf('decl names=log ')
        if (rowAt < 0) throw new Error("math's record has no row for log")
        const at = before.indexOf(' text=', rowAt)
        if (at < 0) throw new Error("the row for log has no text field")
        const start = at + ' text='.length
        const space = before.indexOf(' ', start)
        const end = space < 0 ? before.length : space
        const value = before.slice(start, end)
        if (!/^[0-9a-f]+$/.test(value)) throw new Error(`the text field of log is not a hash: ${value}`)
        const after =
            before.slice(0, start) +
            value.slice(0, -1) +
            (value.endsWith('0') ? '1' : '0') +
            before.slice(end)
        if (after.length !== before.length) throw new Error('the patch changed the rows text length')
        const atBytes = bytes.indexOf(rowsText, container.recordStart)
        if (atBytes < 0) throw new Error('the record does not hold the declared interface bytes')
        bytes.write(after, atBytes, 'latin1')
        fs.writeFileSync(file, bytes)
        patched = true
    } catch (error) {
        patchProblem = String(error)
    }
}
const corrupted = patched ? run(['-vv', '--time-phases'], 'nvm') : null
const corruptedStderr = String(corrupted?.stderr ?? '')
const corruptedReport = reportOf(corruptedStderr)
const corruptedCounters = corruptedReport?.counters ?? {}
const rewrittenRows =
    patched && mathRecord !== undefined
        ? parseRecord(readContainer(fs.readFileSync(path.join(cache, mathRecord))).record)
              .declaredInterface
        : null
check(
    'a record whose pending declaration row no longer reads back at its source is not taken: math is compiled from its source and the run prints the report and the answer',
    patched &&
        corrupted !== null &&
        corrupted.status === 0 &&
        JSON.stringify(linesOf(corrupted.stdout)) === JSON.stringify(expected),
    `patch ${patchProblem}, exit ${corrupted?.status}, stdout ${JSON.stringify(corrupted?.stdout)}, stderr ${JSON.stringify(corruptedStderr).slice(-900)}`
)
check(
    'the bad record names the pending declaration row, is counted as a bad record, and the container is written again as the clean record',
    patched &&
        corrupted !== null &&
        corruptedStderr.includes(
            "Module 'math' is not declared from its record: the record does not read back: a pending declaration row does not read back: hash:"
        ) &&
        (corruptedCounters['cache.miss.read.badrecord'] ?? 0) >= 1 &&
        (corruptedCounters['cache.source.badrecord'] ?? 0) >= 1 &&
        rewrittenRows !== null &&
        originalRows !== null &&
        Buffer.compare(rewrittenRows, originalRows) === 0,
    `patch ${patchProblem}, exit ${corrupted?.status}, counters ${JSON.stringify(
        Object.fromEntries(Object.entries(corruptedCounters).filter(([key]) => key.startsWith('cache.')))
    )}, rows rewritten clean ${rewrittenRows !== null && originalRows !== null && Buffer.compare(rewrittenRows, originalRows) === 0}, stderr ${JSON.stringify(corruptedStderr).slice(-900)}`
)
const healed = patched ? run(['-vv', '--time-phases'], 'nvm') : null
const healedCounters = reportOf(healed?.stderr ?? '')?.counters ?? {}
check(
    'the run after the bad record takes math from its record again with the report and the answer',
    patched &&
        healed !== null &&
        healed.status === 0 &&
        JSON.stringify(linesOf(healed.stdout)) === JSON.stringify(expected) &&
        (healedCounters['cache.miss.read.badrecord'] ?? 0) === 0 &&
        (healedCounters['cache.source.badrecord'] ?? 0) === 0,
    `exit ${healed?.status}, stdout ${JSON.stringify(healed?.stdout)}, counters ${JSON.stringify(
        Object.fromEntries(Object.entries(healedCounters).filter(([key]) => key.startsWith('cache.')))
    )}, stderr ${JSON.stringify(String(healed?.stderr ?? '')).slice(-700)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`rules-simplify-warm: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
