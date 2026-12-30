#!/usr/bin/env node
/**
 * A division by zero in round 501 of a tail-recursive loop is still that fault when the round
 * after it runs: the loop's last round is a tail call and the chain the fault landed on is joined
 * before it. This runs `fault_through_join.cml` twenty times at eight workers with
 * `std::prl fanout_all=true`, so the chain is always taken and the owner always joins it; every run
 * must print `DivisionByZero at fault_through_join.cml:2:61` and `end`, exit 0 and write no stderr.
 *
 * A run that let the tail call replace the faulted activation printed `0` and `end` with exit 0.
 * The program is the same in every run; what the repetitions read is that the owner of the chain
 * sees the fault the chain recorded in its frame before its next node runs. `fanout_all` is the
 * scheduler's existing setting that keeps every offered chain with a worker instead of letting the
 * owner take it back at the join; with the default policy the owner often runs the short chain
 * itself, and a single run can be clean on the old build.
 *
 * Usage: node fault_through_join_twenty.mjs [--camel <path>]
 */

import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
function usage(message) {
    process.stderr.write(`fault_through_join_twenty.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const program = path.join(HERE, 'fault_through_join.cml')
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }
const RUNS = 20
const EXPECTED = 'DivisionByZero at fault_through_join.cml:2:61\nend\n'
let failed = false

for (let run = 1; run <= RUNS; run++) {
    const proc = spawnSync(CAMEL, ['-t', '8', program, 'std::prl', 'fanout_all=true'], {
        env,
        encoding: 'utf8',
        timeout: 60000,
    })
    const stdout = (proc.stdout ?? '').replace(/\r\n/g, '\n')
    const stderr = (proc.stderr ?? '').replace(/\r\n/g, '\n')
    const ok = proc.status === 0 && stdout === EXPECTED && stderr === ''
    if (ok) {
        console.log(`run ${String(run).padStart(2, '0')}: DivisionByZero at fault_through_join.cml:2:61`)
    } else {
        failed = true
        console.log(
            `FAIL run ${String(run).padStart(2, '0')}: exit ${proc.status}; stdout ${JSON.stringify(stdout)}; stderr ${JSON.stringify(stderr)}${proc.error ? `; ${proc.error.message}` : ''}`
        )
    }
}

const same = !failed
console.log(
    same
        ? `same fault in ${RUNS}/${RUNS} runs at 8 threads: DivisionByZero at fault_through_join.cml:2:61`
        : `FAIL the fault was not the same in ${RUNS} runs at 8 threads`
)
console.log(same ? 'PASS' : 'FAIL')
process.exitCode = same ? 0 : 1
