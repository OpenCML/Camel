// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the runner records about a `camel` case its own bound ended.
 *
 * The timeout verdict is judged on a case's own CPU time, and that line is written from `exit`, which
 * does not run when a signal ends a process: a case ended at its bound with a signal has no figure
 * unless the program holds that signal and writes the line on its way out. So the runner ends the one
 * child that reports its own time with SIGTERM first, waits a named grace, and kills the tree after
 * it -- every other child is killed outright -- and the handler writes the same line with `signal`
 * naming the signal. The record also says how many bytes the child had put on each pipe when the bound
 * took it, and the verdict reads "no progress" or "in flight" from them.
 *
 * This module is the reading half of the two cases that pin that: it writes a one-entry plan whose
 * case is a `camel` program, runs it, and hands back the row the run wrote for it. The plan and the
 * program live in a scratch directory, so the checkout keeps no fixture of either.
 */
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..')
const RUNNER = path.join(REPO_ROOT, 'test', 'tools', 'run-tests.mjs')
const RESULTS_ROOT = path.join(REPO_ROOT, 'test', 'results', 'log')

/** The scratch directory one reading writes into: the run's own, when the runner named one. */
function scratchUnder(label) {
    const root = process.env.CAMEL_TEST_TMPDIR || path.join(REPO_ROOT, 'tmp')
    return fs.mkdtempSync(path.join(root, `${label}-`))
}

/**
 * Runs one `camel` program under its own bound and returns the row the run recorded for it.
 *
 * `label` names the plan, the entry and the run directory, so a reading of a previous attempt is not
 * read back as this one's. The run is one entry wide: the figure is the case's own, and a neighbour
 * on the same host would be a second thing in the window.
 */
export function runTimedCase({ label, program, timeoutMs }) {
    const scratch = scratchUnder(label)
    const casePath = path.join(scratch, 'program.cml')
    fs.writeFileSync(casePath, program)
    const planPath = path.join(scratch, `${label}.plan.toml`)
    fs.writeFileSync(
        planPath,
        [
            `id = "probe.${label}"`,
            'tier = "fast"',
            '',
            '[[tests]]',
            `name = "probe.${label}.entry"`,
            `desc = "the reading ${label} exists for: what the runner records about a camel case its own bound ended"`,
            'kind = "behavior"',
            'tool = "camel"',
            `case = "${casePath.replace(/\\/g, '/')}"`,
            'args = ["${case}"]',
            `timeout_ms = ${timeoutMs}`,
            '',
        ].join('\n'),
    )
    const runName = `cpu-report-${label}-${process.pid}`
    const started = Date.now()
    const spawned = spawnSync(process.execPath, [RUNNER, planPath, '--jobs', '1', '--tier', 'fast'], {
        cwd: REPO_ROOT,
        encoding: 'utf8',
        timeout: 180000,
        env: {
            ...process.env,
            CAMEL_TEST_RUN_NAME: runName,
            CAMEL_TEST_TMPDIR: scratch,
            // The scratch run imports nothing, and the outer run has already preflighted the same
            // libraries; running the forty-odd probes again here would be the wait this reading is for.
            CAMEL_TEST_SKIP_LIBRARY_PREFLIGHT: '1',
        },
    })
    const output = `${spawned.stdout || ''}${spawned.stderr || ''}`.replace(/\x1b\[[0-9;]*m/g, '')
    const summaryPath = path.join(RESULTS_ROOT, runName, 'summary.json')
    const summary = fs.existsSync(summaryPath) ? JSON.parse(fs.readFileSync(summaryPath, 'utf8')) : null
    const rows = summary && Array.isArray(summary.test_timings) ? summary.test_timings : []
    const row = rows.find((one) => one.plan === `probe.${label}` && one.test === `probe.${label}.entry`) || null
    // The run's own counts, not its exit code: a timeout whose kill the load made incomparable is
    // recorded as such and does not make the run red, while the row it wrote is the reading this
    // module is about. The count is what says the bound, and not something else, ended the case.
    const counts = summary && summary.summary ? summary.summary : null
    return { label, runName, status: spawned.status, wallMs: Date.now() - started, output, row, counts, summaryPath }
}

/**
 * The line the orderly end writes: `camel --version` under `CAMEL_CPU_REPORT_FD`, which is the
 * `atexit` path and not the SIGTERM one. Both write through the same "one line a run" gate, so this
 * reading exists to show the gate did not leak the signal handler's state into the old path.
 */
export function runOrderlyReport() {
    const home = process.env.CAMEL_HOME || ''
    const camel = path.join(home, 'bin', 'camel')
    const spawned = spawnSync(camel, ['--version'], {
        encoding: 'utf8',
        timeout: 60000,
        env: { ...process.env, CAMEL_CPU_REPORT_FD: '3' },
        stdio: ['ignore', 'pipe', 'pipe', 'pipe'],
    })
    const reportText = (spawned.output && spawned.output[3]) || ''
    const lines = String(reportText)
        .split('\n')
        .filter((line) => line.trim().length > 0)
    return { status: spawned.status, stdout: String(spawned.stdout || ''), lines }
}