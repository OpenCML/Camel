#!/usr/bin/env node
/**
 * A round that a lower fault abandons stops at its next node, and the report is the fault of the
 * lowest round, over thirty consecutive runs at eight workers. This runs
 * `fault_stops_rounds_above.cml` thirty times: every run must print `reported: round 0 faults`,
 * `round 32 call completed` and `the node after the call did not run`.
 *
 * The program is the same in every run; what is read across the runs is that the report and the
 * stop do not depend on which round started first. A run whose round 0 began after round 32's
 * start signal was already set must still wait nothing, fault with its own message and leave the
 * node after the call unrun.
 *
 * Usage: node fault_stops_rounds_above_thirty.mjs [--camel <path>]
 */

import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
function usage(message) {
    process.stderr.write(`fault_stops_rounds_above_thirty.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const program = path.join(HERE, 'fault_stops_rounds_above.cml')
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }
const RUNS = 30
const reports = []
let failed = 0

for (let run = 1; run <= RUNS; run++) {
    const proc = spawnSync(CAMEL, ['--threads', '8', program, 'std::prl'], {
        env,
        encoding: 'utf8',
        timeout: 60000,
    })
    const output = `${proc.stdout ?? ''}${proc.stderr ?? ''}${proc.error ? String(proc.error.message) : ''}`
    const lines = output.split(/\r?\n/).map((line) => line.replace(/\s+$/, ''))
    const reported = lines.find((line) => line.startsWith('reported: ')) ?? '(no report)'
    const ok =
        proc.status === 0 &&
        lines.includes('reported: round 0 faults') &&
        lines.includes('round 32 call completed') &&
        lines.includes('the node after the call did not run') &&
        !/Segmentation fault|dumped core|unexpected|a round above the fault ran on|round 32 call did not complete|Index -1 is out of range/.test(
            output
        )
    reports.push(reported)
    if (ok) {
        console.log(`run ${String(run).padStart(2, '0')}: ${reported}`)
    } else {
        failed += 1
        console.log(
            `FAIL run ${String(run).padStart(2, '0')}: exit ${proc.status}; ${lines
                .filter((line) => line.length > 0)
                .slice(0, 5)
                .join(' | ')}`
        )
    }
}

const same = failed === 0 && reports.length === RUNS && reports.every((r) => r === reports[0])
console.log(
    same
        ? `same report in ${RUNS}/${RUNS} runs: ${reports[0]}`
        : `FAIL not the same report in ${RUNS} runs: ${JSON.stringify(reports)}`
)
console.log(same ? 'PASS' : 'FAIL')
process.exitCode = same ? 0 : 1
