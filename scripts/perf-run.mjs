#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The entry of the performance measurement line: a round of the performance plans, gated by ratio.
//
// A time on a shared or unevenly clocked machine says how busy the machine was. So each performance
// case is judged by its time divided by the time of a fixed native program (the anchor,
// test/tools/perf-ratio/anchor.c) measured in the same window, and the gate is how many times larger
// that ratio is than the ratio recorded in the baseline table (test/selection/perf-ratios.json). The
// anchor runs before the cases and again after them; when the two readings differ by more than the
// table's `anchorDrift` the load changed during the round, and the round is "incomparable": printed,
// never red. The arithmetic is scripts/lib/perf-ratio.mjs; the design is
// docs/design/testing/README.cn.md, "How performance is judged", and the experiment that sets the two
// limits is docs/design/testing/ratio-gate-experiment.cn.md.
//
//   node scripts/perf-run.mjs --camel <install>/bin/camel [--plans test/plans/perf] [--metric cpu|wall]
//        [--anchor <binary>] [--anchor-runs 5] [--baseline <table>] [--update-baseline]
//        [--out <report.json>] [--jobs 1] [-- <more runner arguments>]
//
// Without `--anchor` the anchor is built from its source with `${CC:-cc} -O2` into a scratch
// directory, once per round. `--plans` defaults to the whole performance directory (the runner's
// "whole tree" leaves perf/ out, so it is named here). `--update-baseline` writes the table from a
// comparable round instead of judging it; the limits already in the table are kept, and a new table
// takes the defaults below until the experiment sets them. The cases run one at a time (`--jobs 1`)
// because a performance reading is only meaningful when nothing else is running.
//
// Exit codes: 0 every case within its limit; 1 a case is red; 3 the round is incomparable; 2 a usage
// error or a run that produced no reading.

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { anchorDrift, anchorOf, anchorReading, judge, ratiosOf, tableFrom, windowOf } from './lib/perf-ratio.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const ANCHOR_SOURCE = path.join(ROOT, 'test', 'tools', 'perf-ratio', 'anchor.c')
const CHILD_CPU = path.join(ROOT, 'test', 'tools', 'child-cpu.mjs')
const DEFAULT_TABLE = path.join(ROOT, 'test', 'selection', 'perf-ratios.json')
// Placeholders until the experiment has measured the spread of the ratios on the workstation; a
// new table is written with them, and the limits are edited in the table itself.
const DEFAULT_LIMITS = { ratio: 1.5, anchorDrift: 0.2 }

function usage(message) {
    console.error(`perf-run: ${message}`)
    process.exit(2)
}

function parseArgs(argv) {
    const options = { camel: null, plans: [], metric: 'cpu', anchor: null, anchorRuns: 5, baseline: DEFAULT_TABLE, update: false, out: null, jobs: 1, rest: [] }
    for (let i = 0; i < argv.length; i += 1) {
        const flag = argv[i]
        const value = () => argv[++i] ?? usage(`${flag} needs a value`)
        if (flag === '--camel') options.camel = path.resolve(value())
        else if (flag === '--plans') options.plans.push(value())
        else if (flag === '--metric') options.metric = value()
        else if (flag === '--anchor') options.anchor = path.resolve(value())
        else if (flag === '--anchor-runs') options.anchorRuns = Number(value())
        else if (flag === '--baseline') options.baseline = path.resolve(value())
        else if (flag === '--update-baseline') options.update = true
        else if (flag === '--out') options.out = path.resolve(value())
        else if (flag === '--jobs') options.jobs = Number(value())
        else if (flag === '--') {
            options.rest = argv.slice(i + 1)
            break
        } else usage(`unknown argument '${flag}'`)
    }
    if (!['cpu', 'wall'].includes(options.metric)) usage(`--metric is cpu or wall, got '${options.metric}'`)
    if (options.plans.length === 0) options.plans = ['test/plans/perf']
    return options
}

/** The tree's own commit, for a table's header when the run's summary does not carry one. */
function treeRevision() {
    const head = spawnSync('git', ['-C', ROOT, 'rev-parse', 'HEAD'], { encoding: 'utf8' })
    return head.status === 0 ? head.stdout.trim() : null
}
function buildAnchor(scratch) {
    const out = path.join(scratch, process.platform === 'win32' ? 'anchor.exe' : 'anchor')
    const compiler = process.env.CC || 'cc'
    const built = spawnSync(compiler, ['-O2', '-o', out, ANCHOR_SOURCE], { encoding: 'utf8' })
    if (built.error || built.status !== 0) usage(`cannot build the anchor with '${compiler} -O2 -o anchor ${path.relative(ROOT, ANCHOR_SOURCE)}': ${built.error?.message ?? built.stderr}`)
    return out
}

/** One reading of the anchor: its CPU time or wall time in ms, by the round's metric. */
function runAnchorOnce(anchor, metric) {
    const started = process.hrtime.bigint()
    const run = spawnSync(process.execPath, [CHILD_CPU, '--', anchor], { encoding: 'utf8' })
    const wall = Number(process.hrtime.bigint() - started) / 1e6
    if (metric === 'wall') return wall
    const reading = (run.stderr.match(/child-cpu: (\{.*\})/) || [])[1]
    try {
        return JSON.parse(reading).cpu_ms
    } catch {
        return null
    }
}

function readAnchor(anchor, metric, runs) {
    const times = []
    for (let i = 0; i < runs; i += 1) times.push(runAnchorOnce(anchor, metric))
    return anchorReading(times)
}

function main() {
    const options = parseArgs(process.argv.slice(2))
    if (!options.camel) usage('--camel <install>/bin/camel is required')
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'perf-run-'))
    const anchor = options.anchor || buildAnchor(scratch)

    const startMs = readAnchor(anchor, options.metric, options.anchorRuns)
    if (startMs === null) usage(`the anchor gave no ${options.metric} reading at the start of the round`)
    console.log(`[perf-run] anchor at start: ${startMs.toFixed(1)} ms (${options.metric}, median of ${options.anchorRuns})`)

    const runName = `perf-run-${Date.now()}`
    const results = path.join(scratch, 'results')
    const runner = spawnSync(
        process.execPath,
        [path.join(ROOT, 'scripts', 'test.js'), ...options.plans, '--tier', 'all', '--jobs', String(options.jobs), '--camel', options.camel, ...options.rest],
        { stdio: 'inherit', cwd: ROOT, env: { ...process.env, CAMEL_TEST_RESULTS_ROOT: results, CAMEL_TEST_RUN_NAME: runName } },
    )

    const endMs = readAnchor(anchor, options.metric, options.anchorRuns)
    if (endMs === null) usage(`the anchor gave no ${options.metric} reading at the end of the round`)
    console.log(`[perf-run] anchor at end:   ${endMs.toFixed(1)} ms`)

    const summaryPath = path.join(results, 'log', runName, 'summary.json')
    if (!fs.existsSync(summaryPath)) usage(`the runner left no summary at ${summaryPath} (exit ${runner.status}); nothing was measured`)
    const summary = JSON.parse(fs.readFileSync(summaryPath, 'utf8'))
    // The window this round was measured in, as the one judgement the runner, the release gate and
    // this line share: `loadClassOf` with the anchor half and the table's host attached. That covers
    // the three ways a round cannot be read -- a host carrying more work than it has cores, a reading
    // taken on another machine than the table's, and an anchor that moved past the drift limit -- and
    // says which one (`window.reason`, in that order).
    const drift = anchorDrift(startMs, endMs)
    const anchorMs = anchorOf(startMs, endMs)
    const recorded = fs.existsSync(options.baseline) ? JSON.parse(fs.readFileSync(options.baseline, 'utf8')) : null
    const limits = (recorded && recorded.limits) || DEFAULT_LIMITS
    // Which machine the table was recorded on, when there is a table. The first generation has none:
    // a table is being written, not compared, so there is no other machine to be incomparable with.
    const tableHost = recorded
        ? recorded.hostname || String((recorded.anchor && recorded.anchor.host) || '').split(' ')[0] || null
        : null
    const window = windowOf(summary.load || {}, {
        drift,
        limit: limits.anchorDrift,
        host: options.update ? null : { now: os.hostname(), table: tableHost },
    })
    console.log(`[perf-run] window: ${window.sentence}`)
    if (!window.comparable) {
        // A ratio taken in a window that cannot be read is a ratio of the scheduling each case got,
        // and a table written from it would be a number the next quiet round has to unlearn. Nothing
        // is judged and nothing is written: the round is retaken.
        console.log(
            `[perf-run] NOT COMPARABLE (${window.reason}): ${window.sentence}; ` +
                `${options.update ? 'the table was not written' : 'no case is judged'}`
        )
        return 3
    }
    const { ratios, unread } = ratiosOf(summary.test_timings || [], anchorMs, options.metric)
    if (ratios.size === 0) usage('no case produced a ratio; nothing to judge')

    if (options.update) {
        const table = tableFrom(ratios, {
            metric: options.metric,
            anchorMs,
            host: `${os.hostname()} ${os.cpus().length} cpus ${os.release()}`,
            hostname: os.hostname(),
            nproc: os.cpus().length,
            limits,
            load: summary.load || null,
            revision: summary.revision || summary.commit || treeRevision(),
        })
        fs.mkdirSync(path.dirname(options.baseline), { recursive: true })
        fs.writeFileSync(options.baseline, JSON.stringify(table, null, 2) + '\n')
        console.log(`[perf-run] table written: ${ratios.size} cases to ${path.relative(ROOT, options.baseline)}`)
        return 0
    }

    if (!recorded) usage(`no ratio table at ${options.baseline}; record one with --update`)
    const table = recorded
    if (table.metric !== options.metric) usage(`the table was recorded with --metric ${table.metric}, this round uses ${options.metric}`)
    const verdict = judge(ratios, table, window)
    for (const v of verdict.verdicts) {
        const factor = v.factor === null ? '       -' : `${v.factor.toFixed(2).padStart(7)}x`
        console.log(`[perf-run] ${v.verdict.padEnd(12)} ${factor}  ${v.name}`)
    }
    for (const u of unread) console.log(`[perf-run] unread       ${u.name}: ${u.why}`)
    console.log(`[perf-run] ${verdict.regressions.length} case(s) more than ${verdict.limit}x their baseline ratio`)
    if (options.out) {
        fs.writeFileSync(options.out, JSON.stringify({ metric: options.metric, startMs, endMs, window, verdict, unread }, null, 2) + '\n')
    }
    fs.rmSync(scratch, { recursive: true, force: true })
    return verdict.regressions.length > 0 ? 1 : 0
}

process.exit(main())
