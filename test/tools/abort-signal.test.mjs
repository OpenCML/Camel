// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A plan that expects SIGABRT reads the abort the host reports. On Windows the CRT's abort exits 3
// and a fast-fail stack-buffer-overrun abort exits 0xC0000409, with no signal in the result; the
// same exit status on a POSIX host is an ordinary exit and must not be read as an abort. The
// mapping belongs only to the `expect_signal` assertion, so these readings pass a Windows flag
// explicitly and also ask the default, which follows the host running this file.
import { signalForExpectation } from './run-tests.mjs'

let checks = 0
let failed = 0

function check(name, ok, detail) {
    checks++
    if (ok) {
        console.log(`ok    ${name}`)
    } else {
        failed++
        console.log(`FAIL  ${name}${detail ? `: ${detail}` : ''}`)
    }
}

const exitStatus = (status) => ({ exitCode: status, signal: null })

check('a reported signal is returned unchanged', signalForExpectation({ exitCode: null, signal: 'SIGSEGV' }, true) === 'SIGSEGV')
check('Windows abort exit 3 reads as SIGABRT', signalForExpectation(exitStatus(3), true) === 'SIGABRT')
check('Windows fast-fail abort exit 0xC0000409 reads as SIGABRT', signalForExpectation(exitStatus(0xC0000409), true) === 'SIGABRT')
check('the same status in decimal reads as SIGABRT', signalForExpectation(exitStatus(3221226505), true) === 'SIGABRT')
check('a Windows ordinary exit is not an abort', signalForExpectation(exitStatus(1), true) === null)
check('a timeout has no abort signal even with a status', signalForExpectation({ exitCode: 3, signal: null, timedOut: true }, true) === null)
check('a process that never started has no abort signal', signalForExpectation({ exitCode: 3, signal: null, errorMessage: 'spawn failed' }, true) === null)
check('a reported signal wins over the exit status', signalForExpectation({ exitCode: 3, signal: 'SIGTERM' }, true) === 'SIGTERM')
check('POSIX exit 3 is not read as an abort', signalForExpectation(exitStatus(3), false) === null)
check('POSIX fast-fail status is not read as an abort', signalForExpectation(exitStatus(0xC0000409), false) === null)
check(
    'the default follows this host',
    signalForExpectation(exitStatus(3)) === (process.platform === 'win32' ? 'SIGABRT' : null)
)

console.log(`abort-signal: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
