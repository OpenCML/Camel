// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The thread that runs the compiler for one unit and reads its JSON dump.
 *
 * `scripts/check-node-kind-switch.mjs` starts one of these per lane. A task is `{ id, driver, args,
 * storedKind }`; the answer is `{ id, outcome }` where the outcome is one of
 *
 *   `{ rejectedFlag }`            the compiler refused a flag and exited non-zero: drop it and retry
 *   `{ failure, diagnostics }`    the unit is unreadable (not whole, non-zero exit, an `error:` line)
 *   `{ records }`                 a whole dump from a compiler that exited zero with no `error:` line
 *
 * The compiler is started here, not on the main thread, so the pipe is drained and scanned on the
 * thread that is working on that unit and the main thread is left to hand out units. The three tests
 * of whether a unit counts are the ones the check has always applied, in the same order: a dump that
 * is not whole is unreadable whatever the exit code was, then the exit code and the `error:` lines.
 */

import { parentPort } from 'node:worker_threads'
import { spawn } from './child-process.mjs'
import { DumpScanner, parseErrorsIn } from './kind-dump-scan.mjs'

function readOnce({ driver, args, storedKind }) {
    return new Promise((resolve) => {
        const scanner = new DumpScanner(new RegExp(storedKind))
        let complaint = ''
        let settled = false
        const settle = (outcome) => {
            if (settled) return
            settled = true
            resolve(outcome)
        }
        const run = spawn(driver, args, { stdio: ['ignore', 'pipe', 'pipe'] })
        run.stdout.on('data', (chunk) => scanner.write(chunk))
        run.stderr.setEncoding('utf8')
        run.stderr.on('data', (chunk) => {
            complaint += String(chunk)
        })
        run.on('error', (error) => {
            settle({ failure: `the compiler could not be started (${error.message})`, diagnostics: [] })
        })
        run.on('close', (code) => {
            const errors = parseErrorsIn(complaint)
            const rejected = complaint.match(/(?:unknown argument|unsupported option)[: ]+'([^']+)'/)
            const dump = scanner.finish()
            if (dump.unopened) {
                settle({
                    failure: 'the reader did not hand back a whole document',
                    diagnostics: ['the JSON closes an object that never opened'],
                })
                return
            }
            // A flag this compiler refuses is dropped and the unit retried: the flags come from a
            // database another compiler wrote.
            if (rejected !== null && code !== 0) {
                settle({ rejectedFlag: rejected[1] })
                return
            }
            if (!dump.whole) {
                settle({ failure: 'the reader did not hand back a whole document', diagnostics: errors })
                return
            }
            if (code !== 0 || errors.length > 0) {
                settle({
                    failure:
                        `the reader exited ${code}; the document it printed describes the part of the ` +
                        'AST it built, not the unit',
                    diagnostics: errors,
                })
                return
            }
            settle({ records: dump.records })
        })
    })
}

if (parentPort !== null) {
    parentPort.on('message', (task) => {
        readOnce(task).then(
            (outcome) => parentPort.postMessage({ id: task.id, outcome }),
            (error) =>
                parentPort.postMessage({
                    id: task.id,
                    outcome: { failure: `the reader thread failed (${error?.message ?? error})`, diagnostics: [] },
                }),
        )
    })
}
