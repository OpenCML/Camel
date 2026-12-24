#!/usr/bin/env node
/**
 * The fault of a map is the fault of its smallest index, also when an earlier map's elements faulted
 * and the program caught that fault. This runs `fault_after_caught.cml` twenty times at four workers:
 * every run must end with `Index 105 is out of range` and `RuntimeDiag::IndexOutOfRange`.
 *
 * The program is the same in every run; what is read across the runs is that the reported index does
 * not depend on which worker finished first. A run that reported the caught division by zero of the
 * earlier map, or a later element's index, would print a different message and is red.
 *
 * Usage: node fault_after_caught_twenty.mjs [--camel <path>]
 */

import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
function usage(message) {
    process.stderr.write(`fault_after_caught_twenty.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const program = path.join(HERE, 'fault_after_caught.cml')
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }
const RUNS = 20
const indices = []
let failed = false

for (let run = 1; run <= RUNS; run++) {
    const proc = spawnSync(CAMEL, ['-t', '4', program, 'std::prl'], {
        env,
        encoding: 'utf8',
        timeout: 60000,
    })
    const output = `${proc.stdout ?? ''}${proc.stderr ?? ''}${proc.error ? String(proc.error.message) : ''}`
    const found = [...output.matchAll(/Index ([0-9]+) is out of range/g)].map((m) => Number(m[1]))
    const ok =
        proc.status === 1 &&
        /RuntimeDiag::IndexOutOfRange/.test(output) &&
        found.length > 0 &&
        found.every((index) => index === 105)
    if (ok) {
        indices.push(105)
        console.log(`run ${String(run).padStart(2, '0')}: Index 105`)
    } else {
        failed = true
        console.log(
            `FAIL run ${String(run).padStart(2, '0')}: exit ${proc.status}; indices ${JSON.stringify(found)}; ${output.trim().split(/\r?\n/).slice(0, 4).join(' | ')}`
        )
    }
}

const same = !failed && indices.length === RUNS && indices.every((index) => index === indices[0])
console.log(
    same
        ? `same minimal index in ${RUNS}/${RUNS} runs: Index ${indices[0]}`
        : `FAIL not the same minimal index in ${RUNS} runs: ${JSON.stringify(indices)}`
)
console.log(same ? 'PASS' : 'FAIL')
process.exitCode = same ? 0 : 1
